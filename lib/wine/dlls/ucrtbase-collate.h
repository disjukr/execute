/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The narrow UTF-8 locale uses the same sort as its wide counterpart.
 * Passing UTF-8 through LCMapStringA would decode it using the guest ACP. */
static WCHAR *crt_collate_wide(const char *s)
{
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,NULL,0);
    if (!count) { *_errno()=EILSEQ; return NULL; }
    WCHAR *out=malloc((size_t)count*sizeof(*out));
    if (!out) return NULL;
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,out,count)) {
        free(out);
        *_errno()=EILSEQ;
        return NULL;
    }
    return out;
}

int CDECL _strcoll_l(const char *left,const char *right,_locale_t locale)
{
    if (!MSVCRT_CHECK_PMT(left && right)) return INT_MAX;
    pthreadlocinfo info=locale ? locale->locinfo : get_locinfo();
    if (!info->lc_collate_cp) return strcmp(left,right);
    WCHAR *a=crt_collate_wide(left), *b=crt_collate_wide(right);
    int result=a && b ? _wcscoll_l(a,b,locale) : INT_MAX;
    free(a);
    free(b);
    return result;
}

size_t CDECL _strxfrm_l(char *dest,const char *src,size_t size,_locale_t locale)
{
    if (!MSVCRT_CHECK_PMT(src && (!size || dest))) return INT_MAX;
    pthreadlocinfo info=locale ? locale->locinfo : get_locinfo();
    if (!info->lc_collate_cp) {
        if (size) strncpy(dest,src,size);
        return strlen(src);
    }
    WCHAR *text=crt_collate_wide(src);
    if (!text) { if (size) *dest=0; return INT_MAX; }
    LCID lcid=info->lc_handle[LC_COLLATE];
    int len=LCMapStringW(lcid,LCMAP_SORTKEY,text,-1,NULL,0);
    if (size) {
        if (len && (size_t)len<=size)
            len=LCMapStringW(lcid,LCMAP_SORTKEY,text,-1,(WCHAR *)dest,len);
        else {
            *dest=0;
            if (len) *_errno()=ERANGE;
        }
    }
    free(text);
    if (!len) { *_errno()=EILSEQ; return INT_MAX; }
    return len-1;
}
