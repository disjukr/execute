# KernelBase guest heap allocation bindings

Six normal KernelBase AMD64 export names route to existing guest heap
functions. HeapAlloc, HeapFree, HeapReAlloc, and HeapSize match the pinned
Wine KernelBase NTDLL forwarders. HeapValidate and GetProcessHeap select
the existing checked Kernel32 guest entries; validation is the real Wine
allocator check, and the process handle comes from the guest PEB. No heap
implementation is duplicated and no native host allocator is called.

The direct and API-set PE probes share allocations with Kernel32, compare
the live process and private heaps, check exact logical allocation size,
grow a block with preservation and zero initialization, and reject
wrong-heap validation. The invalid HeapSize sentinel and status are pinned
Wine behavior, not a promise about every native Windows error-reporting
version or unsupported allocation option. This does not add HeapCompact.

Build with `node lib/build.js --with-tests <runtime>` and run
`node lib/tests/check.mjs <runtime>` or the standard desktop suite.
