/* SPDX-License-Identifier: LGPL-2.1-or-later */
typedef struct { ULONG UniqueProcess, UniqueThread; } CLIENT_ID32;
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0)
#endif
#ifndef STATUS_INFO_LENGTH_MISMATCH
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004)
#endif
#define memset(p,c,n) __stosb((BYTE *)(p),c,n)
#define memcpy(p,s,n) __movsb((BYTE *)(p),(const BYTE *)(s),n)
#include "wine-system-info32.inc"
#undef memset
#undef memcpy

_Static_assert(offsetof(WINE_SYSTEM_PROCESS_INFORMATION,ti)==0x100,"process record");
_Static_assert(offsetof(SYSTEM_PROCESS_INFORMATION32,ti)==0xb8,"32-bit process record");
_Static_assert(sizeof(SYSTEM_THREAD_INFORMATION32)==0x40,"32-bit thread record");
_Static_assert(sizeof(SYSTEM_EXTENDED_THREAD_INFORMATION32)==0x60,"32-bit extended thread record");
_Static_assert(sizeof(SYSTEM_BASIC_INFORMATION32)==44,"32-bit basic system information");

/* The shared guest topology contains at most 64 cores, one NUMA node
 * and one package. A PE32 affinity mask only represents the low 32 cores. */
_Static_assert(sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION32)==24,"32-bit logical processor record");
static NTSTATUS query_topology32(SYSTEM_LOGICAL_PROCESSOR_INFORMATION32 *out,ULONG size,ULONG *needed)
{
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION info[64+2];
    ULONG bytes=0, count=0;
    NTSTATUS status=NtQuerySystemInformation(73,info,sizeof(info),&bytes);
    if (status) return status;
    for (ULONG i=0;i<bytes/sizeof(*info);i++)
        if ((ULONG)info[i].ProcessorMask) count++;
    if (needed) *needed=count*sizeof(*out);
    if (size<count*sizeof(*out)) return STATUS_INFO_LENGTH_MISMATCH;
    if (!out) return (NTSTATUS)0xc0000005;
    for (ULONG i=0;i<bytes/sizeof(*info);i++) {
        if (!(ULONG)info[i].ProcessorMask) continue;
        out->ProcessorMask=(ULONG)info[i].ProcessorMask;
        out->Relationship=info[i].Relationship;
        out->Reserved[0]=info[i].Reserved[0];
        out->Reserved[1]=info[i].Reserved[1];
        out++;
    }
    return 0;
}

S(GetLogicalProcessorInformation)
{
    ULONG *length=P(1);
    if (!length) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    NTSTATUS status=query_topology32(P(0),*length,length);
    if (!status) return TRUE;
    SetLastError(status==STATUS_INFO_LENGTH_MISMATCH ? ERROR_INSUFFICIENT_BUFFER : RtlNtStatusToDosError(status));
    return FALSE;
}

static NTSTATUS query_processes32(ULONG kind,void *result,ULONG size,ULONG *needed)
{
    /* Size the temporary snapshot from the server, independently of the
     * caller's capacity. It can grow when a new thread starts. */
    ULONG bytes=0;
    NTSTATUS status=NtQuerySystemInformation(kind,NULL,0,&bytes);
    for (unsigned retry=0;status==STATUS_INFO_LENGTH_MISMATCH && bytes && retry<8;retry++) {
        void *snapshot=HeapAlloc(GetProcessHeap(),0,bytes);
        if (!snapshot) return (NTSTATUS)0xc0000017;
        ULONG capacity=bytes;
        status=NtQuerySystemInformation(kind,snapshot,capacity,&bytes);
        if (!status) {
            status=put_system_proc_info(result,snapshot,kind==57,size,needed);
            HeapFree(GetProcessHeap(),0,snapshot);
            return status;
        }
        HeapFree(GetProcessHeap(),0,snapshot);
    }
    return status;
}

S(NtQuerySystemInformation)
{
    ULONG kind=a[0], size=a[2], *needed=P(3);
    void *result=P(1);
    if (!result && size) return (NTSTATUS)0xc0000005;
    switch (kind) {
    case SystemBasicInformation: {
        WINE_SYSTEM_BASIC_INFORMATION info;
        if (needed) *needed=sizeof(SYSTEM_BASIC_INFORMATION32);
        if (size!=sizeof(SYSTEM_BASIC_INFORMATION32)) return STATUS_INFO_LENGTH_MISMATCH;
        NTSTATUS status=NtQuerySystemInformation(kind,&info,sizeof(info),NULL);
        if (status) return status;
        info.HighestUserAddress=(void *)(user_limit-65536);
        info.NumberOfProcessors=min(32,info.NumberOfProcessors);
        put_system_basic_information(result,&info);
        return 0;
    }
    case 1: { /* SystemProcessorInformation */
        NTSTATUS status=NtQuerySystemInformation(kind,result,size,needed);
        if (!status) *(USHORT *)result=PROCESSOR_ARCHITECTURE_INTEL;
        return status;
    }
    case 73: /* SystemLogicalProcessorInformation */
        return query_topology32(result,size,needed);
    case SystemProcessInformation:
    case 57: /* SystemExtendedProcessInformation */
        return query_processes32(kind,result,size,needed);
    case 2: /* SystemPerformanceInformation has no pointer-sized fields */
    case 58: /* SystemRecommendedSharedDataAlignment */
        return NtQuerySystemInformation(kind,result,size,needed);
    default:
        return (NTSTATUS)0xc0000003;
    }
}
S(RtlNtStatusToDosError) { return RtlNtStatusToDosError(a[0]); }
