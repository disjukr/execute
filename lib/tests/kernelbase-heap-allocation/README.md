# KernelBase guest heap allocation bindings

Six normal KernelBase AMD64 export names route to existing guest heap
functions. HeapAlloc, HeapFree, HeapReAlloc, and HeapSize match the pinned
Wine KernelBase NTDLL forwarders. HeapValidate and GetProcessHeap select
the existing checked Kernel32 guest entries. Validation uses the Wine
allocator check, and the process handle comes from the guest PEB. No heap
implementation is duplicated and no native host allocator is called.

The PE probe imports these functions directly from KernelBase. It shares
allocations with Kernel32, compares the live process and private heaps,
checks exact logical allocation sizes, grows a block while preserving its
contents and zeroing new bytes, and rejects wrong-heap validation. The
invalid HeapSize sentinel and status reflect the pinned Wine version.
Other Windows versions and unsupported allocation options can report
different errors. This probe does not exercise HeapCompact.

Build with `node lib/build.js --with-tests <runtime>` and run
`node lib/tests/check.mjs <runtime>` or the standard desktop suite.
