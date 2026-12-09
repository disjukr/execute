# Private X8 renderer-owner proof

Serve the exact source checkout on an approved loopback test server with
JavaScript module MIME types. Open only
`/lib/tests/fixtures/d3d9-windowed-x8-owner/index.html` in a disposable
Chromium profile with WebGL2. SwiftShader is fine: this is graphics
correctness, not hardware acceleration. No Execute build, native DLLs,
guest application, default renderer changes, or local machine resources are
needed.

The Worker creates a private tiny OffscreenCanvas for each renderer.
It runs the real bundled WebGL2 probe, which clears an X8-compatible opaque
target and produces a fenced ImageBitmap. On a second private 2D canvas, the
adapter samples the real bitmap before stamping the result with its current
renderer identity and generation. The bitmap is closed before returning.
Only this one-time test samples pixels and no WebGL readbacks are allowed.
A closed or replaced renderer cannot supply a proof to the next one.

The `#result` JSON must contain `samples` with generations 1 and 2, each
`rgba:[92,57,162,255]`, plus `retiredProofRejected:true`,
`replacementAdmitted:true` and `webglReadbacks:0`. An error, timeout or
absent WebGL2 context is not a pass. The pure Node tests simulate ownership
and sample outcomes only; they do not verify this browser result.
