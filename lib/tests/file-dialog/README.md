# Guest file-dialog fixtures

Build the opt-in capsule and use a runtime built from the same checkout (the
private guest call gates are not a stable ABI):

```sh
node lib/build.js build/lib
node lib/wine/file-dialog/build.js build/file-dialog
node lib/tests/file-dialog/check.mjs build/lib build/file-dialog
node lib/tests/file-dialog/check-activation.mjs build/lib build/file-dialog
node lib/tests/file-dialog/check-events.mjs build/lib build/file-dialog
CHROME=/path/to/chromium node lib/tests/file-dialog/check-browser.mjs build/lib build/file-dialog
```

The activation fixture adds an explicit resource #2; resource #1 still supplies
the fixture's original process activation context. It checks which in-process
class redirects are visible both inside and outside the explicit context.
Only the two file-dialog classes point to the uniquely named guest capsule;
the ordinary `comdlg32.dll` mapping isn't replaced. It instantiates real guest
objects using the manifest-derived module and original CLSIDs and checks that
the original process registration, image handle, and fixture package-data
binding remain intact. It does not exercise `CoCreateInstance` in combase or
any native host COM service.

A production COM integration must opt in per invocation: match the original
Open or Save CLSID, caller apartment, local in-process activation, and a
configured provider. Activate only around the lookup on the guest thread and
deactivate on every return; don't leave a process-wide initialization context
or add registry entries. Pinned Wine consults `TreatAs` before class lookup
when called through `CoCreateInstanceEx`; the original CLSID gate must precede
it. Auto-generated activation-context alias GUIDs are not routing keys;
separate contexts can generate the same aliases.


The capsule currently delivers only `OnFileOk`. It exposes the candidate
through `GetResult` during the callback; a veto discards it and reopens the
guest picker, requiring a separate user selection or cancel. A callback can
also close the dialog. Folder, selection, type, share, and overwrite events
are not delivered; the picker itself obtains overwrite confirmation. This
fixture does not claim complete `IFileDialogEvents` compatibility.

## Legacy W ABI, explicit fixture only

`build-legacy-fixture.js` builds a separate, explicitly supplied AMD64
`comdlg32.dll` test capsule. It maps `GetOpenFileNameW` and
`GetSaveFileNameW` to the existing guest Open/Save classes and scoped
workspace picker, and reuses the Wine-adapted `GetFileTitleW` and guest TLS
`CommDlgExtendedError`. It does not activate either class in a real app or
change built-in/host DLL precedence, and no default renderer imports it.

The narrow caller supplies modern `OPENFILENAMEW`, one filesystem selection
and an existing-file Open or a Save without speculative file creation. The
caller suppresses native cwd/MRU/checkbox changes. Initial guest path,
filter pairs/index, caption and Save extension/overwrite checks are supported;
the picker does not switch filters interactively. ANSI, multi-select, hooks,
custom templates and custom filters are rejected rather than approximated.
Cancellation leaves fields untouched and reports zero extended error. On a
short filename buffer, the first WORD reports the required UTF-16 count,
including the terminator, without committing offsets or title. Short titles
truncate and terminate, following pinned Wine's wide implementation.

```sh
node lib/wine/file-dialog/build-legacy-fixture.js build/legacy-file-dialog
node lib/tests/file-dialog/check-legacy.mjs build/lib build/legacy-file-dialog
CHROME=/path/to/chromium node lib/tests/file-dialog/check-browser.mjs build/lib build/legacy-file-dialog --legacy
```

This is narrower than substituting stock Wine COMDLG32 (Wine 11.23,
`6a4bd25`): the stock AMD64 binary eagerly imports 19 Shell32 symbols
(including the currently missing `SHGetDesktopFolder` and
`SHGetItemFromObject`), 117 USER32 and 33 GDI32 symbols, besides native UI
libraries. Against the 2babe5d-era snapshot, 73 USER32 and 17 GDI32 imports
were absent; this is only export presence, not behavior. The opt-in adapter
instead invokes the already scoped file-selection implementation, with no
native picker or Shell32 import added. The existing modern COM picker route
and caller opt-in still apply independently.

Windows Notepad 11.2609.11.0 x64 imports `GetFileTitleW`,
`CommDlgExtendedError`, `PageSetupDlgW` and `PrintDlgExW` directly, not these
legacy Open/Save functions. Its binary contains the Open/Save COM CLSIDs and
interfaces, and imports `CoCreateInstance` through ole32. The matching
WinAppRuntime.2 package had no static COMDLG32 import in the inspected PE
inventory; dynamic activation is not proven by this check. This capsule
deliberately has no PageSetup or Print exports and is not presented as a
Notepad loader fix.
