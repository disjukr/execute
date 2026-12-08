# Opt-in same-module COMCTL diagnostics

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

The compact test uses its runtime's genuine kernel and USER/GDI DLLs, with
no trap companions. First it proves COMCTL is absent by default. An explicit
second guest loads the opted Shell #71 capsule and the composed COMCTL; the
same loaded COMCTL serves both Shell's borrowed 16/32 image lists and the
guest's other calls. The fixture observes typed array operations, copied
UTF-16 text, property-page callbacks, a genuine browser HWND using
#410/412/413, and borrowed image-list retirement. The compact GDI plane
does not implement alpha Draw, and the fixture checks that it does not
write through a would-be alpha operation.

The optional `build.mjs ... --alpha-draw` produces a different explicitly
scoped fixture PE using full pinned Wine memory GDI. The compact USER32
window renderer still depends on private compact GDI Display* entry points
and does not use that GDI plane; the full variant is not a compact desktop
replacement. A coherent eventual route needs actual alpha operations for
owned compact display/DIB targets or complete USER/GDI integration with
one provider and its typed handles. Never pass HDC/HBITMAP between planes.

The static PE oracle lists true bindings, not application compatibility.
It covers both direct native Notepad COMCTL ordinals and 25 of 30 regular
native COMDLG COMCTL imports. The remaining five are #16, PropertySheetW,
#341, CreateToolbarEx and InitCommonControlsEx. Property-page allocation
does not imply that the PropertySheetW UI is supported. This work does not
install anything, supply the missing imports, or claim Notepad activation.
