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
CHROME=/path/to/chromium node lib/tests/file-dialog/check-browser.mjs build/lib build/file-dialog --browse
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

The runtime separately supports Open and Save via `CoCreateInstance` when
the embedding page supplies a `filePicker` provider. It checks for an
initialized COM apartment, an in-process request and an original Open or
Save CLSID before `TreatAs` lookup. The provider is scoped to that launch.
No registry key, host dialog or persistent activation context is installed.
The Windows Chrome check (`node dev/windows-chrome.mjs --print --save-page`)
exercises the real COM route, including a helper process with an owner HWND
belonging to the browser process.


The capsule delivers `OnTypeChange` for a changed file type on acceptance,
then `OnFileOk`. It exposes the candidate through `GetResult` during
`OnFileOk`. A veto discards it and reopens the guest picker for another
selection or cancel. A callback can also close the dialog. The provider
obtains overwrite confirmation. Folder, selection, share, live type changes
before acceptance and overwrite event callbacks remain unsupported.

## Legacy W ABI

`build-legacy-fixture.js` builds the combined AMD64 `comdlg32.dll`. The
fixture invocation adds the test executables. It maps `GetOpenFileNameW` and
`GetSaveFileNameW` to the existing guest Open/Save classes and scoped
workspace picker, and reuses the Wine-adapted `GetFileTitleW` and guest TLS
`CommDlgExtendedError`. The browser fixtures use the runtime's regular
worker path without replacing the dispatch logic.

The caller supplies modern `OPENFILENAMEW` for an existing-file Open or a
Save without speculative file creation. Explorer Open supports Ctrl and
Shift selection of files from one guest folder. The result holds a full
path for one file or a folder followed by file names for several files.
Both formats end with two NULs when `OFN_ALLOWMULTISELECT` is set.
Explorer Open and Save can update the guest current directory and the
desktop's recent documents unless the caller suppresses those updates.
Older Open dialogs still require both flags to suppress updates. By default,
Save checks write access through the workspace provider without creating a
temporary file. The caller must hide the read-only checkbox. Initial guest
path, interactive filter selection, caption and Save extension/overwrite
checks are supported. ANSI, old-style multi-select, hooks, custom templates
and custom filters are rejected.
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
inventory. The combined DLL also exports `PageSetupDlgW` and `PrintDlgExW`.
Run the browser check with `--print` instead of `--legacy` for the print
metadata fixture. This check leaves the host printer untouched.
