# Windows 11 shell and guest controls

Use a native reference window, a guest HWND and a Solid control for each
shared interaction. Compare each surface to its native counterpart. Explorer
and the common file dialog can use different styles for the same action.

## First slice

1. Run a small native fixture with a themed push button, an unthemed one
   and an owner-drawn one. Capture a matching Open dialog. Record OS build,
   locale, activation context, theme, DPI, font and client bounds. Use a
   disposable directory with known file names. Keep machine-specific
   captures and symbols under the ignored build directory.
2. Record normal, hover, pressed, keyboard focus, default and disabled
   states. Capture mouse and keyboard transitions, focus order, hit bounds
   and click notifications. Measure scaled boundaries at 96 and 144 DPI.
3. Store measured metrics and colors by theme class, part, state and
   variant in one versioned data source. Generate typed Solid values and
   native tables from it. Keep logical dimensions separate from observed
   pixel rounding. Document the measurement source and ambiguous values.
4. Implement theme handle lifetime, part availability, metric queries and
   clipped background and text drawing together. Check actual device
   context pixels and return values. Preserve the classic paint route for
   unthemed controls and application drawing for owner-drawn controls.
5. Render the same states in Solid. Compare geometry and pixel differences
   against both native references, with separate reporting for text edges.
   Repeat with keyboard navigation, resizing and high contrast.
6. Use the button in a Solid Open dialog backed by the guest file system.
   Keep explicit picker providers and cancellation on owner destruction.
   Handle selection, folder changes and acceptance vetoes through a live
   dialog session. Verify with a guest application.

## Runtime boundaries

| Layer | Responsibility |
| --- | --- |
| Solid shell | Folder views, address and navigation controls, modal focus, menus and desktop integration |
| uxtheme | Theme activation, class and part state, colors, metrics, text and background drawing |
| user32 | Standard HWND controls, system metrics, focus, input and application drawing contracts |
| comctl32 | Versioned common controls, list and tree views, headers, custom draw and notifications |
| shell32 | Item identity, PIDLs, folder binding, icons, associations and commands |

Check direct drawing paths as well as theme calls. The current
[user32 button](../lib/wine/dlls/user32-button.h) draws its own edges.
The [theme entry points](../lib/wine/dlls/uxtheme.c) currently report
inactive styles and reject background drawing. Changing activation alone
can cause applications to choose an incomplete rendering path.

Preserve shell item identity for virtual folders without file paths.
Run registered extensions inside the guest with the appropriate bitness,
COM apartment, message pump and object lifetime. Send menu descriptions
and scoped command IDs to Solid. Keep callbacks, owner drawing and custom
HWND views in the guest. Test extension activation, cancellation and
cleanup separately from ordinary file operations.

For every newly measured behavior, identify affected guest APIs and Solid
components, record any intentional differences, and add regression cases
for the affected paths. Keep implementation code independent of native
binaries and resource files.
