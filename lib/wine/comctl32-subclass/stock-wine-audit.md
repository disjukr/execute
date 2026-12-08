# Pinned stock COMCTL rotation audit (static)

Wine source pin `6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987`; generate actual
AMD64 Wine PE DLLs, not SDK import libraries or Wine ELF objects:

```sh
# Run in a separate build directory with a MinGW AMD64 compiler.
"$WINE_SRC/configure" --enable-archs=x86_64 --disable-tests \
  --without-x --without-wayland --without-freetype
make -j3 dlls/comctl32/x86_64-windows/comctl32.dll \
  dlls/comctl32_v6/x86_64-windows/comctl32_v6.dll
objdump -p dlls/comctl32/x86_64-windows/comctl32.dll
objdump -p dlls/comctl32_v6/x86_64-windows/comctl32_v6.dll
```

Observed PEs (hashes identify this build, not promises of bit-reproducible
timestamps/link toolchains):

- v5 `comctl32.dll`: SHA-256
  `6d778f68063157c0e360f8e33503a64e3cf48cee102ee7901f1738ac48aabc82`.
- v6 build `comctl32_v6.dll`: SHA-256
  `3393aba95aeed4ce74da8f1d39a8544ca7b5456ada1db5fae530316be83be1cd`.

Exact Windows 11 Notepad 11.2609.11.0 static IAT inventory: native
`comdlg32.dll` SHA-256
`9525a6fdcb4c68158ecc9372eb2adfb514e69d504160216cbbb253924f1235ff`
has 30 regular COMCTL imports; 23 are ordinals. Notepad itself imports
#410/#413, both in that same set. Both actual pinned Wine PE export tables
contain all 30 by the required name/ordinal. #236 and #341 export as
ordinal-only on these Wine images (`Str_SetPtrW`, `SendNotify` in the
spec/source). #410/#412/#413 are SetWindowSubclass, RemoveWindowSubclass
and DefSubclassProc. This was verified on the Wine **export** PE, not a
native Windows COMCTL export table. These are not the separate Wine
COMDLG32 consumer's IAT requirements.

| Eager imports | v5 / misses on compact runtime | v6 / misses on compact runtime |
| --- | --- | --- |
| All modules | 312 / not totaled | 387 / not totaled |
| USER32 | 153 / 89 | 182 / 110 |
| GDI32 | 68 / 20 | 90 / 37 |
| KERNELBASE | 42 / 31 | 53 / 42 |

Counts diff imported names against the recovered compact runtime assets
(`process.wasm` SHA-256
`91cfcf15681ab70be1658eeb1dfaf483914216d4edc2d400fcdb31f5b0067820`).
The v6 PE also eagerly imports five IMM32 functions and two OLEAUT32
functions. Both actual delay-import directories are empty, despite the
build's declared delay import libs. Export existence is not behavior:
stock COMCTL's DllMain creates a global atom and pattern brush/bitmap and
queries USER colors; its alpha atlas path uses actual GetDIBits and
StretchDIBits. Replacing GDI by a full pinned PE does not itself implement
those guest backend syscalls. No DLL was installed or used as a stock
runtime override for this audit.

The compact fixture's private HIMAGELIST is not a stock Wine image-list
object (stock code validates its own magic). If a later implementation
adopts stock COMCTL, Shell must allocate actual lists through that same
chosen module and give consumers the exact same identity. The present
compact branch instead keeps independent, testable guest storage and UI
leafs. A next metadata-only candidate is the real versioned
CreatePropertySheetPageW/DestroyPropertySheetPage lifetime; it cannot
claim the separate PropertySheetW window/control engine.
