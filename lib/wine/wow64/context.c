/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine edits the caller's CONTEXT and CONTEXT_EX in the guest ABI. No
 * native thread state or host processor configuration is used here. */
#ifdef EXECUTE_NTDLL
/* Supply public names from the .def, as Wine does with its .spec. */
#define __WINESRC__
#define _NTSYSTEM_
#else
#define _KERNEL32_
#endif
#include <stddef.h>
#include "ntstatus.h"
#include "windef.h"
#include "winternl.h"
#include "winbase.h"
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#endif

C_ASSERT(sizeof(CONTEXT) == 0x2cc);
C_ASSERT(sizeof(CONTEXT_EX) == 0x18);

#ifdef EXECUTE_NTDLL
#include "ddk/wdm.h"
#include "../../process/layout.h"
#define user_shared_data ((KUSER_SHARED_DATA *)EXECUTE_SHARED_USER_DATA)
#undef RtlMoveMemory
#undef RtlFillMemory
void WINAPI RtlMoveMemory(void *,const void *,SIZE_T);
void WINAPI RtlFillMemory(void *,SIZE_T,BYTE);
#define memcpy(dst,src,count) RtlMoveMemory(dst,src,count)
#define memset(dst,value,count) RtlFillMemory(dst,count,value)
#include "wine-context-data.inc"
#else
static BOOL set_ntstatus(NTSTATUS status)
{
    if (status) SetLastError(RtlNtStatusToDosError(status));
    return !status;
}
#include "wine-context32.inc"
#endif
