/* Helpers for Wine kernel32/profile.c on the freestanding guest.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static int profile_bom(const BYTE *data,int length)
{
    if (length<2) return 0;
    if (data[0]==0xff && data[1]==0xfe) return IS_TEXT_UNICODE_SIGNATURE;
    if (data[0]==0xfe && data[1]==0xff) return IS_TEXT_UNICODE_REVERSE_SIGNATURE;
    return 0;
}

static const WCHAR *profile_filename(const WCHAR *name)
{
    if (!name) return L"win.ini";
    const WCHAR *leaf=name;
    for (;*name;name++)
        if (guest_path_separator(*name) || *name==':') leaf=name+1;
    return leaf;
}

static void profile_copy_limit(WCHAR *out,const WCHAR *in,int size)
{
    if (size<=0) return;
    while (--size && *in) *out++=*in++;
    *out=0;
}

static int profile_compare_n(const WCHAR *a,const WCHAR *b,int size)
{
    int i=0;
    while (i<size && a[i] && b[i]) ++i;
    if (i<size && a[i]!=b[i]) return a[i]-b[i];
    return i ? guest_path_case_compare_n(a,b,i) : 0;
}

static int profile_compare_exact_n(const WCHAR *a,const WCHAR *b,int size)
{
    for (int i=0;i<size;++i) {
        if (a[i]!=b[i]) return a[i]-b[i];
        if (!a[i]) break;
    }
    return 0;
}

static int profile_compare_exact(const WCHAR *a,const WCHAR *b)
{
    return profile_compare_exact_n(a,b,INT_MAX);
}

#include "wine-ini-profile.inc"
