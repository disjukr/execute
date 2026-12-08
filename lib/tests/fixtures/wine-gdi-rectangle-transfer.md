# Owned full-Wine memory transfers

The focused full-Wine GDI harness compiles `wine-gdi-rectangle-transfer.c`
twice as freestanding AMD64 PE, once importing ordinary `BitBlt` and
once importing ordinary `GdiAlphaBlend`. Both use the **unmodified**
pinned Wine gdi32, win32u and ntdll builds; no alternate raster API or
patched GDI32 frontend. Tests exercise Node/Wasm and the browser guest's
initial Worker through separate opt-in memory-plane processes. The harness's
other scenarios guard default and non-Wine module exclusion.

The Win32u named services are independently checked against the pinned
Wine service generator: `NtGdiBitBlt` has eleven arguments (`0x1097`)
and `NtGdiAlphaBlend` has twelve (`0x108c`). Only the specifically
bound Wine syscall instruction identities can enter their new slots.

- BitBlt covers identity SRCCOPY, top-down destination / bottom-up source,
  both source and destination clipping, empty result, literal four-byte
  copy (pinned Wine DIB R2_COPYPEN), and anonymous-to-section transfer
  observed through a distinct alias. Same-DIB and two-section transfers
  are declined so storage aliasing never corrupts a visible row.
- AlphaBlend covers same-size `AC_SRC_ALPHA`, `AC_SRC_OVER`, constant
  alpha 255 on deliberately opaque A255 storage, using Wine's premultiplied
  byte equation. It checks transparent/partial/opaque examples including
  top-origin (4,2) from the pinned 32×32 shell32 document icon, with
  straight gray 150 at alpha 90 premultiplied once to 53 before blending.
  The compositor does not extract, normalize or interpret ICO mask bits.
  Non-premultiplied data anywhere in the requested source, nonopaque
  destination, sections, scaling, mirror, and alternate blend flags are
  not accepted. Valid entirely clipped calls are no-ops.
- Both prove all rows' access before the first write (late source guard
  page or late unwritable destination page), reject stale and wrong-type
  handles, and release the DIBs on success.

No host raster/clipboard/window access, general raster driver, public
Execute integration, or Shell32 icon-cache activation is implied.
