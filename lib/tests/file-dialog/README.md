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
