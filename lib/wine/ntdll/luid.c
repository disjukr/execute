#define __fastfail luid_header_fastfail
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "../../process/process-services.h"

unsigned NtdllGuestRequest(HWND, unsigned, unsigned, void *);

/* Use the same Wine server counter as KernelBase's AllocateLocallyUniqueId. */
NTSTATUS WINAPI NtAllocateLocallyUniqueId(LUID *luid)
{
    return NtdllGuestRequest(NULL, GUI_ALLOCATE_LUID, 0, luid);
}

NTSTATUS WINAPI ZwAllocateLocallyUniqueId(LUID *) __attribute__((alias("NtAllocateLocallyUniqueId")));
