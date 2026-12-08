# AMD64 kernel32 FLS

The compact guest kernel32 PE exports Wine's `FlsAlloc`, `FlsFree`,
`FlsGetValue`, and `FlsSetValue` wrappers, built from the pinned Wine
kernelbase sources. These export implementations use private thunks to
the existing guest `RtlFls*` services, with no additional NTDLL PE
dependency, separate slot table, or call to the host. A successful `FlsGetValue` clears the caller's last error,
including when the slot contains NULL; the other successful calls
leave the caller's last error unchanged.

The fixture covers 64-bit payloads, distinct values on separate guest
threads, callbacks both on guest thread exit and on free, and Windows
error conversion. Fiber scheduling APIs and x86 FLS are outside this
slice.
