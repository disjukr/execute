# Full Wine GDI catalog transaction fixture

Build with `node lib/build.js OUTPUT --with-tests --with-wine-gdi-catalog-fixture`.
Run `CHROME=... EXECUTE_PINNED_GDI_DLL_DIRS=... node lib/tests/full-wine-gdi-memory.mjs OUTPUT --require-catalog`
with the same pinned Wine AMD64 DLLs used by the normal focused GDI fixture.
The dedicated build flag requires `--with-tests`; normal builds do not export
the private Wasm host hooks. The focused test serves temporary, instrumented
Worker script copies; no published script or PE exposes those hooks.

The Worker reads two explicitly authorized fixture faces from the test origin
before running a PE. The manifest pins their SHA-256 digests, including a
separate deliberately malformed input. The source-authored TTFs are reproducible
with `generate-catalog-ttf.py` and fontTools. The provider checks both faces and
publishes both or neither to the actual private GDI font selector. A separately
registered public font uses ordinary guest Add/Remove; it is not evidence of a
provider catalog commit. Guest checks observe real metrics, family and live
selections. The fixed host-side schedule checks the authoritative state after
process attach and may retire the catalog before app entry; it does not wait
for a guest marker. New selections then fail while the two already selected
DCs keep their real faces until released.

This proves one explicitly scoped, at most two-face generation per initial
opted-in process, not installed Windows font completeness, cross-process
readiness, font-session discovery, or a `GdiWaitForTextReady` implementation.
