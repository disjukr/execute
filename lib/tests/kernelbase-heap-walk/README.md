# KernelBase HeapWalk

The normal compact AMD64 KernelBase compiles the pinned Wine adapter and its
RTL heap-entry layout. It calls the existing real guest NTDLL heap walker and
converts flags and region data between the distinct Win32 and RTL structures.
Success preserves the TEB error slots; errors translate through the existing
Wine NTSTATUS and Win32 mapping. The adapter makes no heap allocations or
host calls and does not add a compaction policy.

Build with `node lib/build.js --with-tests <runtime>` and run
`node lib/tests/check.mjs <runtime>` or the standard desktop suite. Direct
and API-set AMD64 probes walk a real locked heap with small and large live
allocations, check region data and flag mapping, preserve caller data at
end-of-enumeration, and check null inputs and results after free.
