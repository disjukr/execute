# Private windowed D3D9 X8 renderer probe

From the repository root, use Node 22+ and an installed Chromium:

```sh
CHROME=/path/to/chromium node lib/tests/fixtures/d3d9-windowed-x8-probe/check.mjs
```

This dedicated Worker runs the same WebGL2 RGBA8 backbuffer allocation,
opaque D3D9 color clear, framebuffer blit and fenced ImageBitmap snapshot
used by the private graphics fixture. It checks an actual pixel on the
bitmap in a **test-only** 2D canvas before supplying a measurement to the
windowed X8 descriptor. Neither the WebGL renderer nor the optional probe
reads back the GL framebuffer. The miniature virtual display mode and
budget are fixture inputs, not negotiated browser or hardware capabilities.

Two independent WebGL2 backends make separate positive measurements. The
first proof does not admit a request from the second generation. Stock
startup, non-opted legacy, missing legacy capability, and a canvas without
WebGL2 establish negative controls. Existing allocations or a concurrent
probe are rejected. A real context loss rejects an in-flight proof and a
subsequent caller even before it waits for a loss notification.

No guest DLL, process server, renderer transport, application compositor or
ordinary startup code calls this probe. It neither admits public
`d3d9.dll` nor measures physical GPU acceleration; the harness intentionally
uses SwiftShader.

On Windows PowerShell, set `$env:CHROME` to the installed `chrome.exe` path
and run the same Node script. It opens its own disposable profile and serves
only fixture files on loopback. The static capability and allocation guards
can be tested without Chromium (these tests cannot pass a presentation):

```sh
node --test lib/tests/fixtures/d3d9-windowed-x8-probe/check-gates.mjs
```
