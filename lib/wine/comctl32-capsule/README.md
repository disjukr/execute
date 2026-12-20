# Opt-in same-module COMCTL diagnostics

The default AMD64 COMCTL32 includes SysTabControl32, SysListView32, SysHeader32,
SysTreeView32, msctls_progress32, ToolbarWindow32, ReBarWindow32, a docked Unicode status control,
resource-backed 32-bit icon replacement for 16/32-pixel image lists, and
TaskDialogIndirect by name and ordinal 345. Task dialogs support common and
custom buttons, string-table resources, stock error/warning/information icons,
a default action, verification checkboxes, owner positioning, mnemonics and
cancellation. Configurations that need a task-dialog HWND, radio buttons
or callbacks report unsupported. The status control
supports Unicode text and parts. Its GDI labels use the available guest font.
Icon alpha drawing targets the compact window DC at its native scale.
Classic toolbars and rebars use the pinned Wine controls for button state,
layout, notifications, and input. Applications can supply their own image
lists, including strips with both XRGB and alpha icons. Built-in toolbar
bitmap resources, the customization dialog, registry persistence and themed
painting are unavailable.
Tab item management, layout, hit testing, selection, notifications and input
come from Wine's tab.c. The compact GDI paint path supports classic tabs
and owner drawing. Theme rendering and TCM_REMOVEIMAGE are unavailable.

Progress bars use Wine's classic GDI renderer, including range, step,
colors, state and marquee timers.
Report lists support stored rows and owner-data callbacks, column headers,
selection and keyboard navigation. Trees support item hierarchies, expansion,
selection and display callbacks. These controls use classic GDI rendering.
Icon-view layout, grouping, label editing and themed rendering remain incomplete.

Run the browser regression against a current test-enabled runtime with
`CHROME=chromium node lib/wine/comctl32-capsule/verify-controls.mjs BUILD`.

The capsule links the existing image-list, DPA/DSA, Str_SetPtrW, window
subclass, and property-page descriptor objects into **one AMD64 COMCTL32 PE**.
It uses ordinary named and ordinal imports backed by those implementations;
there are no functional stubs. New names are assigned ordinals >=1000 so a
fixture export cannot accidentally satisfy an unrelated native ordinal.

```sh
ZIG=zig node lib/wine/comctl32-capsule/build.mjs /tmp/comctl-compact.dll
node lib/wine/comctl32-capsule/coverage.mjs /tmp/comctl-compact.dll
ZIG=zig CHROME=chromium node lib/wine/comctl32-capsule/check.mjs \
  /path/to/current/subclass-runtime /tmp/comctl-compact.dll /path/to/opted-shell32.dll
```

The first guest omits the test COMCTL32 DLL and checks that the embedded
fallback lacks `InitCommonControlsEx`. A second guest loads the test COMCTL32
and Shell ordinal 71. The same COMCTL32 provides the borrowed 16/32 image
lists, typed array operations, UTF-16 strings, property-page callbacks
and window subclasses via ordinals 410, 412 and 413. The test also checks
image-list retirement. The basic COMCTL32 fixture leaves alpha drawing
disabled and checks that an attempted draw preserves the original pixels.

The optional `build.mjs ... --alpha-draw` enables image-list alpha drawing.
The memory tests use pinned Wine GDI. The browser tests below use compact
GDI with the private Display* functions required by USER32. Each test
creates and draws with handles from a single provider.

The static PE oracle lists true bindings, not application compatibility.
It covers both direct native Notepad COMCTL ordinals and 26 of 30 regular
native COMDLG COMCTL imports. The remaining four are #16, PropertySheetW,
#341 and CreateToolbarEx. Wine's InitCommonControlsEx validates the
input structure. Individual control implementations register their classes. Property-page allocation
does not imply that the PropertySheetW UI is supported. This work does not
install anything or claim Notepad activation.

A separate `--notify` variant adds the independently verified #341
`SendNotify` and requires the explicitly configured
`assets/user32-notify-fixture.dll` in the test runtime. The runner first
checks the composed DLL with ordinary USER32, then runs the same checks
with the separate USER32 in the guest only. The
AMD64 guest calls #341 through its real ordinal and verifies that the
genuine `WM_NOTIFY` arrives through the existing subclass in the same
process/thread, that both callback layers see and change the original
extended payload, and that the full-width result returns to the caller.
The notify variant covers 27 of 30 eager COMDLG32 imports and both direct
Notepad imports. The remaining three are #16, PropertySheetW and
CreateToolbarEx. There is no alpha Draw or
cross-thread/general SendMessageW claim in this compact notify variant.

```sh
ZIG=zig node lib/wine/comctl32-capsule/build.mjs /tmp/comctl-notify.dll --notify
node lib/wine/comctl32-capsule/coverage.mjs /tmp/comctl-notify.dll --notify
ZIG=zig CHROME=chromium node lib/wine/comctl32-capsule/check.mjs \
  /path/to/notify-runtime /tmp/comctl-notify.dll /path/to/opted-shell32.dll --notify
```

Run the composed full-alpha image test independently:

```sh
ZIG=zig node lib/wine/comctl32-capsule/build.mjs /tmp/comctl-alpha.dll --alpha-draw
ZIG=zig CHROME=chromium node lib/wine/comctl32-image-list/check-raster.mjs \
  /path/to/full-wine-memory-runtime /path/to/pinned-wine-build/dlls \
  --alpha-capsule /tmp/comctl-alpha.dll
```

Only this explicit alpha-only diagnostic admits a supplied composed PE. It
checks the full combined export layout before calling actual standard
AlphaBlend on known owned premultiplied pixels in Node and Chromium. Unused
USER/kernel imports belonging to the other composed leaves are tripwires
in this particular fixture: invoking one fails. This mode cannot write
handoff DLLs and never runs an installed app. The compact cohabitation
fixture separately uses real dependencies and no tripwire DLLs.


## Why the pinned full-GDI window fixture is not an alternative compact runtime

With the genuine pinned GDI32/Win32u/NTDLL plus the opt-in same-plane
full-Wine window USER32, the no-tripwire Chromium preflight fails before
the AMD64 program is entered. Using ordinary compact Kernel32/KernelBase,
the exact loader error progresses from missing Advapi32 to missing
Sechost once supplying pristine Advapi32 and UCRTBase, then to missing
`kernel32!DelayLoadFailureHook` required by Advapi32 when supplying pristine
Sechost. The separate full-Wine window paint proof uses explicitly
trapping companions for otherwise unused eager imports, so this failure
does not contradict its scoped pixel result.

Comparing the pristine AMD64 named import tables with this runtime's
builtin exports and compact PE export tables, the differences are 25/48
GDI32→Kernel32, 99/140 UCRTBase→Kernel32, 165/172 Advapi32→KernelBase and
27/28 Advapi32→MSVCRT, 37/41 Sechost→KernelBase. These are static direct
name differences, not resolved ordinal/forwarder coverage. Resolving a
single loader error would not produce a cohabitation proof. A compatible
real compact alpha implementation is independent of those missing peers.


## Actual Shell icon drawing on the compact HWND plane

The explicit `--compact-alpha` test uses the same
`build.mjs ... --alpha-draw` COMCTL PE with the restricted image list
provider. The regular GDI32 also exports `GdiAlphaBlend` and has its own
window and bitmap tests. No pinned full-Wine handle or
trap-only dependency is loaded. The earlier Shell, typed operations,
callback and window-subclass checks execute in this same guest.
This particular mode does not select the WM_NOTIFY provider.

```sh
ZIG=zig CHROME=chromium node lib/wine/comctl32-capsule/check.mjs \
  /path/to/compact-runtime /tmp/comctl-alpha.dll /path/to/opted-shell32.dll \
  --compact-alpha /path/to/gdi32-compact-alpha-fixture.dll
```

The real borrowed Shell #71 16/32px image lists are drawn into the
ordinary compact `BeginPaint` DC and published by `EndPaint`. The
Chromium checker reads exact actual canvas pixels for two translucent
premultiplied samples and nearby guards on black and white. Both original
draw rectangles fit the window; an actual two-part region restricts
writes to one pixel of each icon. Out-of-device geometry and alpha into
a selected memory DIB are not implemented in this provider, and the probe
checks these fail rather than changing the destination.


The separate `--notify-alpha` build and checker explicitly require
both diagnostic compact providers. The browser guest runs #341 and dispatches
both icon paint requests through the same real HWND subclass. The
eager-import coverage does not change from the WM_NOTIFY-only variant
(27/30 COMDLG, both direct Notepad ordinals).

```sh
ZIG=zig node lib/wine/comctl32-capsule/build.mjs /tmp/comctl-notify-alpha.dll --notify-alpha
ZIG=zig CHROME=chromium node lib/wine/comctl32-capsule/check.mjs \
  /path/to/notify-runtime /tmp/comctl-notify-alpha.dll /path/to/opted-shell32.dll \
  --notify-alpha /path/to/gdi32-compact-alpha-fixture.dll
```
