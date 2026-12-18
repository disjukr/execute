/* Wine's NetApiBuffer ownership and resizing conventions also apply to
 * buffers returned by workstation functions. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <lm.h>
#define TRACE(...)
#include "wine-netutils.inc"

NET_API_STATUS WINAPI NetapipBufferAllocate(DWORD size, LPVOID *buffer)
{
    return NetApiBufferAllocate(size, buffer);
}
