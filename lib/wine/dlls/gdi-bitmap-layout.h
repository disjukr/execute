/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include <limits.h>

/* DIB rows are DWORD aligned. bmWidthBytes is signed, biSizeImage is a
 * DWORD, and an inverted bitmap must have a representable absolute height.
 * Check the encoded sizes before narrowing or adding a storage header. */
static BOOL bitmap_layout(INT width,INT height,UINT bpp,UINT *stride)
{
    if (width<=0 || !height || height==INT_MIN || !bpp || bpp>32) return FALSE;
    UINT64 pitch=(((UINT64)width*bpp+31)/32)*4;
    if (pitch>INT_MAX || pitch*(height<0 ? -height : height)>MAXDWORD) return FALSE;
    *stride=(UINT)pitch;
    return TRUE;
}
