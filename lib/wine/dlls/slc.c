/* Software Licensing Client, Wine dlls/slc/slc.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_NO_STATUS
#include <windows.h>
#include <winternl.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <slerror.h>
#ifndef SL_E_VALUE_NOT_FOUND
#define SL_E_VALUE_NOT_FOUND ((HRESULT)0xc004f012)
#endif

/* Ask only the guest's ntdll. Without a product-policy provider, report
 * the same unsupported status as the native system service in core.c. */
static NTSTATUS query_license(const UNICODE_STRING *name,ULONG *type,void *data,ULONG size,ULONG *length)
{
    typedef NTSTATUS (WINAPI *query_t)(const UNICODE_STRING *,ULONG *,void *,ULONG,ULONG *);
    HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
    query_t query=ntdll ? (query_t)GetProcAddress(ntdll,"NtQueryLicenseValue") : NULL;
    return query ? query(name,type,data,size,length) : STATUS_NOT_SUPPORTED;
}

#define TRACE(...) ((void)0)
#define NtQueryLicenseValue query_license
#include "wine-functions.inc"
