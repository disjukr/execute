#ifndef EXECUTE_HEAP_COMPACT_PROTOCOL_H
#define EXECUTE_HEAP_COMPACT_PROTOCOL_H

/* Internal KernelBase -> guest NTDLL request; not a Windows information class. */
#define EXECUTE_HEAP_COMPACT_CLASS ((HEAP_INFORMATION_CLASS)0x45584331)
struct execute_compact_probe
{
    ULONG flags, reserved;
    SIZE_T largest;
};
_Static_assert(sizeof(struct execute_compact_probe) == 16, "AMD64 compact heap bridge");

#endif
