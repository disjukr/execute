/* The script classification table comes from pinned Wine dwrite.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "wine-string-scripts.inc"

int WINAPI GetStringScripts(DWORD flags,const WCHAR *text,int length,WCHAR *output,int capacity)
{
    if (flags&~GSS_ALLOW_INHERITED_COMMON) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    if (!text || length < -1 || capacity < 0 || (capacity && !output)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    BOOL present[ARRAY_SIZE(script_tags)]={0};
    for (SIZE_T i=0; length<0 ? text[i]!=0 : i<(SIZE_T)length; ++i) {
        UINT codepoint=text[i];
        if (codepoint>=0xd800 && codepoint<=0xdbff && (length<0 || i+1<(SIZE_T)length)) {
            const UINT low=text[i+1];
            if (low>=0xdc00 && low<=0xdfff) {
                codepoint=0x10000+((codepoint-0xd800)<<10)+(low-0xdc00);
                ++i;
            }
        }
        present[get_table_entry_32(wine_scripts_table,codepoint)]=TRUE;
    }
    if (!(flags&GSS_ALLOW_INHERITED_COMMON)) present[Script_Common]=present[Script_Inherited]=FALSE;

    int written=0;
    for (unsigned i=0;i<ARRAY_SIZE(script_order);++i) {
        const unsigned script=script_order[i];
        if (!present[script]) continue;
        /* Windows uses the historical ISO 15924 tag for Inherited. */
        const char *tag=script==Script_Inherited ? "Qaai" : script_tags[script];
        for (unsigned j=0;j<5;++j) {
            if (written<capacity-1) output[written]=j<4 ? tag[j] : ';';
            ++written;
        }
    }
    if (!capacity) return written+1;
    output[min(written,capacity-1)]=0;
    if (written>=capacity) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    return written+1;
}
