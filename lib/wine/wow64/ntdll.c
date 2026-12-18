/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _NTSYSTEM_
#include <windows.h>
#include <intrin.h>
typedef LONG NTSTATUS;
#include "../ntdll/service-session.h"

DWORD64 WINAPI RtlGetEnabledExtendedFeatures(DWORD64 mask)
{
    return mask & GetEnabledXStateFeatures();
}

NTSTATUS WINAPI RtlInitializeCriticalSection(RTL_CRITICAL_SECTION *cs)
{
    InitializeCriticalSection(cs);
    return 0;
}
NTSTATUS WINAPI RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION *cs,ULONG count)
{
    return InitializeCriticalSectionAndSpinCount(cs,count) ? 0 : (NTSTATUS)0xc0000017;
}
NTSTATUS WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *cs) { EnterCriticalSection(cs); return 0; }
NTSTATUS WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *cs) { LeaveCriticalSection(cs); return 0; }
NTSTATUS WINAPI RtlDeleteCriticalSection(RTL_CRITICAL_SECTION *cs) { DeleteCriticalSection(cs); return 0; }
BOOLEAN WINAPI RtlTryEnterCriticalSection(RTL_CRITICAL_SECTION *cs) { return TryEnterCriticalSection(cs); }

typedef struct { ULONG SizeOfBitMap; ULONG *Buffer; } RTL_BITMAP, *PRTL_BITMAP;
typedef const RTL_BITMAP *PCRTL_BITMAP;
#define TRACE(...) ((void)0)
#define __popcnt(x) __builtin_popcount(x)
#define memset(p,value,len) __stosb((BYTE *)(p),value,len)
#undef RtlMoveMemory
#undef RtlFillMemory
#undef RtlZeroMemory
typedef struct { USHORT Length,MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
#define STATUS_SUCCESS ((NTSTATUS)0)
#include "wine-rtl-string32.inc"
#include "wine-rtl-memory32.inc"
#include "wine-bitmap32.inc"
#include "wine-frames32.inc"

// Compile the feature watches in the caller's ABI. The thread pool runs
// callbacks directly and its handles, work items and context are PE32 values.
#include "../../process/layout.h"
#define STATUS_NOT_FOUND ((NTSTATUS)0xc0000225)
#define RtlAcquireSRWLockExclusive AcquireSRWLockExclusive
#define RtlReleaseSRWLockExclusive ReleaseSRWLockExclusive
#define ExecuteRtlQueryFeatureConfigurationChangeStamp RtlQueryFeatureConfigurationChangeStamp
#define ExecuteRtlQueryFeatureConfiguration RtlQueryFeatureConfiguration
#define ExecuteRtlQueryAllFeatureConfigurations RtlQueryAllFeatureConfigurations
#define ExecuteRtlRegisterFeatureConfigurationChangeNotification RtlRegisterFeatureConfigurationChangeNotification
#define ExecuteRtlUnregisterFeatureConfigurationChangeNotification RtlUnregisterFeatureConfigurationChangeNotification
#include "../dlls/kernelbase-features.h"
