/* Wine PDH live queries for guest counters.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <winperf.h>
#include <wine/list.h>
#include <stdlib.h>
#include <wchar.h>

#define TRACE(...)
#define FIXME(...)
#define WARN(...)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define wcsnicmp _wcsnicmp
#define wcsdup _wcsdup
static SRWLOCK pdh_handle_cs=SRWLOCK_INIT;
#define EnterCriticalSection AcquireSRWLockExclusive
#define LeaveCriticalSection ReleaseSRWLockExclusive
#include "wine-pdh-types.inc"

/* Uptime samples are integral milliseconds. Convert before formatting
 * instead of interpreting their bits as a floating-point rate. */
static PDH_STATUS format_value(struct counter *counter,DWORD format,union value *raw1,
                               union value *raw2,PDH_FMT_COUNTERVALUE *value)
{
    double sample=(double)raw2->largevalue;
    if (!(format&PDH_FMT_NOSCALE)) sample/=counter->base;
    if (format&PDH_FMT_1000) sample*=1000;
    switch (format&(PDH_FMT_LONG|PDH_FMT_LARGE|PDH_FMT_DOUBLE))
    {
    case PDH_FMT_LONG: value->longValue=(LONG)sample; break;
    case PDH_FMT_LARGE: value->largeValue=(LONGLONG)sample; break;
    case PDH_FMT_DOUBLE: value->doubleValue=sample; break;
    default: return PDH_INVALID_ARGUMENT;
    }
    return ERROR_SUCCESS;
}
#include "wine-functions.inc"
