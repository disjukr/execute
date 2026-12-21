# Windows 11 shell and guest controls

Use a native reference window, a guest HWND and a Solid control for each
shared interaction. Compare each surface to its native counterpart. Explorer
and the common file dialog can use different styles for the same action.

## Checking the implementation

* Use the [Windows reference tools](../dev/windows-shell-reference/README.md)
  to capture themed and classic push buttons, dialog layouts and callback
  sequences. The capture and comparison commands keep binary resources and
  machine-specific images in the local build directory.
* [windows-theme.js](../lib/browser/windows-theme.js) holds the light theme's
  measured push button data. The Solid button reads it directly and
  [windows-theme-build.js](../lib/wine/dlls/windows-theme-build.js) generates
  tables for guest drawing. Compare edges and fills separately from text
  rasterization. A matching button background does not establish parity for
  a different theme class, DPI, font or high contrast setting.
* Run `node --test lib/tests/windows-shell/*.test.mjs` for guest path, filter,
  selection, registration, icon and event rules. After a build with tests,
  run `node lib/tests/desktop.mjs <runtime>` for actual pointer and keyboard
  input, guest HWNDs, Explorer, modal dialogs and extension commands.
* Run `pnpm dev:chrome` for a manual test. Ctrl+O and Ctrl+S in the guest
  use the desktop's file shell. The Explorer taskbar button opens the same
  guest drive. Use a dedicated test folder. A browser page requesting a
  directory still needs a selection and the browser's consent step.

## Runtime boundaries

| Layer | Responsibility |
| --- | --- |
| Solid shell | Folder views, address and navigation controls, modal focus, menus and desktop integration |
| uxtheme | Theme activation, class and part state, colors, metrics, text and background drawing |
| user32 | Standard HWND controls, system metrics, focus, input and application drawing contracts |
| comctl32 | Versioned common controls, list and tree views, headers, custom draw and notifications |
| shell32 | Item identity, PIDLs, folder binding, icons, associations and commands |

[user32](../lib/wine/dlls/user32-theme.h) checks class redirection while
the caller's activation context is active. The [button](../lib/wine/dlls/user32-button.h)
uses the measured themed path when applicable and retains classic and
owner-drawn behavior. Check direct [uxtheme calls](../lib/wine/dlls/uxtheme-button.h)
separately. Property hints and sampled pixels can differ.

[Solid folder views](../lib/browser/shell/folder-pane.tsx) handle Explorer
and the common Open, Save As and Pick Folders dialogs. The caller's guest
COM apartment owns its event subscribers. It can veto navigation or file
acceptance while the same dialog remains open. Cancellation and owner
destruction end the session. The built-in views operate on guest paths.
An embedding application can supply its own picker and icon providers.

For a trusted installation, enable `fileShell.contextMenuHandlers` with
the guest bitness. `IShellExtInit` receives guest data objects and
`IContextMenu` supplies standard items and nested menus. Solid returns a
scoped command ID to the guest that created the menu. Owner drawing, custom
extension windows and dynamic menu messages are outside this interface.

For every newly measured behavior, identify affected guest APIs and Solid
components, record any intentional differences, and add regression cases
for the affected paths. Keep implementation code independent of native
binaries and resource files.
