/* SPDX-License-Identifier: LGPL-2.1-or-later
 * ADVAPI objects use a private namespace outside the kernel handle range.
 * The WOW64 client holds the serial number and restores this tag on entry. */
static inline HANDLE advapi_handle(DWORD serial)
{
    return (HANDLE)(ULONG_PTR)(0x100000000ull + serial);
}
