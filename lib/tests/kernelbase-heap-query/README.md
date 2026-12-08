# KernelBase HeapQueryInformation

The compact AMD64 Win32 export delegates its exact parameters to the genuine
guest Wine NTDLL heap. Information-class support and memory ownership are
unchanged. A failure updates both guest TEB error slots through the existing
Wine conversion; success preserves both.

Use `node lib/build.js --with-tests <runtime>`, then
`node lib/tests/check.mjs <runtime>`. The parallel browser probe is
`tests/kernelbase-heap-query.html`, also covered by `lib/tests/desktop.mjs`.
Both PE import paths exercise real process/private heaps, a live allocation,
the ordinary compatibility value, full-width required length, output bounds,
unchanged memory on failed queries, and the exact status/error pair for a
short buffer, unknown information class, and null heap. This adds no new
information class and does not implement HeapCompact.
