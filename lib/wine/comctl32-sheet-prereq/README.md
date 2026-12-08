# PropertySheetW: genuine USER dialog prerequisite

This isolated AMD64 fixture deliberately **does not implement or export**
`PropertySheetW` or report a PSN callback as working. It measures a blocker to
the compact COMCTL path on the exact public e14 source base and the separately
opted-in, e14-based GUI91 USER runtime. The window test is an ordinary child
surface, not a fabricated `DLGPROC` or dialog-manager fallback.
Run from this directory against the matching probe-capable runtime:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME --expect-no-create-dialog
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME --expect-no-class-ex
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME
```

The first two real AMD64 imports fail precisely at `CreateDialogIndirectParamW`
and `RegisterClassExW`; no synthetic import table or return value is substituted.
The main control opens a real owner HWND, enters the actual GUI91 modal state,
and creates a visible child surface attached to that modal frame. Chromium
reads its actual BeginPaint/GDI pixel. That same live child can report
`GWL_STYLE`, but rejects `SetWindowLongPtrW(DWLP_MSGRESULT,PSNRET_INVALID)`,
`SetWindowLongW` at the same index, and `GetWindowLongPtrW(DWLP_MSGRESULT)` with
`ERROR_INVALID_INDEX`. The public `RegisterClassW` path also rejects
`cbWndExtra=DLGWINDOWEXTRA` rather than creating a dialog-capable class.
Destroying the actual modal tears down the child and restores the owner,
which distinguishes working modality and pixels from missing dialog ABI.
The painted control explicitly invokes its own ordinary WndProc's paint
handler to verify real pixels; no synthetic notification or dialog handler
is called or claimed.

## Scope and first honest implementation after USER support

- The captured AMD64 COMDLG call was a 96-byte modal
  `PROPSHEETHEADERW` (`phpage` at 0x38, `pfnCallback` at 0x40): an array of
  actual `HPROPSHEETPAGE` handles, not an array of page descriptors; one
  locally created handle followed by caller handles, `nStartPage=0`, no
  sheet callback, COMDLG instance and icon resource 0x21c, and flags
  `PSH_NOCONTEXTHELP|PSH_USEICONID` with optional `PSH_NOAPPLYNOW`.
  Header fields/layout are assertions in the AMD64 compile; native dialogs
  have not been opened, and this does not enable that call.
- The existing `comctl32-page` capsule owns descriptor, ADDREF, RELEASE and
  opaque handle semantics only. Pinned Wine's
  [property-sheet source](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/comctl32/propsheet.c)
  has `PROPSHEET_CreatePage` adapt the real template and call
  `HPSP_create_page`/`CreateDialogIndirectParamW`, and `PROPSHEET_Apply`
  then sends `PSN_KILLACTIVE` and `PSN_APPLY` to real child dialog HWNDs.
  Source inspection also shows the compact profile provides no
  `DefDlgProcW` or `DialogBoxIndirectParamW`. The current
  `WindowStyleLong` core path accepts only its existing negative style/ID
  indices, not dialog-window extra storage.
- [Microsoft's PSN_APPLY contract](https://learn.microsoft.com/en-us/windows/win32/controls/psn-apply)
  distinguishes returning TRUE to mark handling from publishing
  `PSNRET_INVALID`/`PSNRET_NOERROR` via the dialog message result. The first
  useful next fixture is one bounded authored standard child dialog
  template, actual `WM_INITDIALOG`, typed window-extra state isolated per
  HWND and lifetime, and a synchronous normal `WM_NOTIFY(PSHNOTIFY)` path.
  A page returning TRUE both times first writes `PSNRET_INVALID` (leave
  sheet open, owner stays disabled, no page release), then writes
  `PSNRET_NOERROR` (succeed, destroy the real dialog, release the typed
  page once, and restore focus). Results must reset between notifications.
  A private slab detached from SetWindowLong or a return-value shortcut
  cannot substitute for the page's actual dialog state. Multi-page
  navigation, native resources/icons, controls and complete constructor
  failure ownership contract remain separate requirements.
