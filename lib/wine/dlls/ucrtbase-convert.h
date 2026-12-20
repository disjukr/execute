/* Restartable conversions for UCRT's C and UTF-8 locales.
 * SPDX-License-Identifier: LGPL-2.1-or-later */

/* The UCRT stores the accumulated scalar, total byte count and remaining
 * bytes in mbstate_t. A continuation returns only bytes from this call. */
static size_t crt_decode_utf8(const char *src,size_t count,mbstate_t *s,ULONG *scalar)
{
    size_t used=0;
    if (!count) return 0;
    if (!s->state) {
        BYTE ch=src[used++];
        if (ch<0x80) {
            *scalar=ch;
            return ch!=0;
        }
        if (ch<0xc2 || ch>0xf4) goto invalid;
        s->byte=ch<0xe0 ? 2 : ch<0xf0 ? 3 : 4;
        s->state=s->byte-1;
        s->character=ch&(0x7f>>s->byte);
    } else if (s->byte<2 || s->byte>4 || s->state>=s->byte) goto invalid;
    while (s->state) {
        if (used==count) return (size_t)-2;
        BYTE ch=src[used++];
        if ((ch&0xc0)!=0x80) goto invalid;
        s->character=(s->character<<6)|(ch&63);
        --s->state;
    }
    ULONG cp=s->character;
    if ((s->byte==3 && cp<0x800) || (s->byte==4 && cp<0x10000) ||
        (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff) goto invalid;
    *s=(mbstate_t){0};
    *scalar=cp;
    return used;
invalid:
    *s=(mbstate_t){0};
    *_errno()=EILSEQ;
    return (size_t)-1;
}

static size_t crt_mbrtowc(WCHAR *dst,const char *src,size_t count,mbstate_t *state,BOOL utf8)
{
    if (dst) *dst=0;
    if (!src) { *state=(mbstate_t){0}; return 0; }
    if (!count) return 0;
    if (!utf8) {
        if (dst) *dst=(BYTE)*src;
        return *src!=0;
    }
    ULONG cp=0;
    size_t n=crt_decode_utf8(src,count,state,&cp);
    /* A single wchar_t cannot represent a surrogate pair. */
    if (dst) *dst=cp>0xffff ? 0xfffd : cp;
    return n;
}

size_t CDECL mbrtowc(WCHAR *dst,const char *src,size_t n,mbstate_t *state)
{
    if (!state) state=&msvcrt_get_thread_data()->mbrtowc_state;
    return crt_mbrtowc(dst,src,n,state,get_locinfo()->lc_codepage==CP_UTF8);
}

size_t CDECL mbrlen(const char *src,size_t n,mbstate_t *state)
{
    if (!state) state=&msvcrt_get_thread_data()->mbrlen_state;
    return mbrtowc(NULL,src,n,state);
}

static int crt_mbtowc_utf8(WCHAR *dst,const char *src,size_t count)
{
    mbstate_t state={0};
    WCHAR ch;
    size_t n=crt_mbrtowc(&ch,src,count,&state,TRUE);
    if (n==(size_t)-2) {
        if (count>1) *_errno()=EILSEQ;
        return -1;
    }
    if (n==(size_t)-1) return -1;
    if (dst) *dst=ch;
    return (int)n;
}

static size_t crt_mbsrtowcs(WCHAR *dst,const char **source,size_t count,mbstate_t *state,BOOL utf8)
{
    const char *p=*source;
    size_t written=0;
    mbstate_t pending=*state;
    while (!dst || written<count) {
        ULONG cp=(BYTE)*p;
        size_t n=1;
        if (utf8 && (cp>=128 || pending.state)) {
            n=crt_decode_utf8(p,4,&pending,&cp);
            if (n==(size_t)-1) {
                if (dst) { *source=p; *state=pending; }
                return n;
            }
        }
        if (!cp) {
            if (dst) { dst[written]=0; *source=NULL; *state=pending; }
            return written;
        }
        if (cp>0xffff) {
            if (dst && count-written<2) break;
            cp-=0x10000;
            if (dst) dst[written]=0xd800+(cp>>10);
            ++written;
            cp=0xdc00+(cp&1023);
        }
        if (dst) dst[written]=cp;
        ++written;
        p+=n;
        if (dst) *state=pending;
    }
    *source=p;
    return written;
}

size_t CDECL mbsrtowcs(WCHAR *dst,const char **src,size_t n,mbstate_t *state)
{
    if (!MSVCRT_CHECK_PMT(src && *src)) return (size_t)-1;
    if (!state) state=&msvcrt_get_thread_data()->mbsrtowcs_state;
    return crt_mbsrtowcs(dst,src,n,state,get_locinfo()->lc_codepage==CP_UTF8);
}

size_t CDECL _mbstowcs_l(WCHAR *dst,const char *src,size_t n,_locale_t locale)
{
    if (!MSVCRT_CHECK_PMT(src)) return (size_t)-1;
    mbstate_t state={0};
    return crt_mbsrtowcs(dst,&src,n,&state,
        (locale ? locale->locinfo : get_locinfo())->lc_codepage==CP_UTF8);
}

/* A conversion may write a complete UTF-8 sequence or nothing. Measure
 * requests must validate the input but leave the caller's cursor alone. */
static size_t wcsrtombs_l(char *dst,const WCHAR **src,size_t count,_locale_t locale)
{
    if (!MSVCRT_CHECK_PMT(src && *src)) return (size_t)-1;
    BOOL utf8=(locale ? locale->locinfo : get_locinfo())->lc_codepage==CP_UTF8;
    const WCHAR *p=*src;
    size_t written=0;
    while (!dst || written<count) {
        if (!*p) {
            if (dst) { dst[written]=0; *src=NULL; }
            return written;
        }
        if (*p<128 || (!utf8 && *p<=255)) {
            if (dst) dst[written]=(char)*p;
            ++p;
            ++written;
            continue;
        }
        char bytes[4];
        int chars=IS_HIGH_SURROGATE(*p) && IS_LOW_SURROGATE(p[1]) ? 2 : 1;
        BOOL valid=chars==2 || *p<0xd800 || *p>0xdfff;
        int n=utf8 && valid ? WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,p,chars,bytes,4,NULL,NULL) : 0;
        if (!n) {
            if (dst) *src=p;
            *_errno()=EILSEQ;
            return (size_t)-1;
        }
        if (dst) {
            if (count-written<(size_t)n) break;
            memcpy(dst+written,bytes,n);
        }
        written+=n;
        p+=chars;
    }
    *src=p;
    return written;
}

size_t CDECL wcsrtombs(char *dst,const WCHAR **src,size_t n,mbstate_t *state)
{
    if (state) *state=(mbstate_t){0};
    return wcsrtombs_l(dst,src,n,NULL);
}

static int crt_wctomb_utf8(int *len,char *dst,size_t size,WCHAR ch)
{
    char bytes[4];
    int n=(ch>=0xd800 && ch<=0xdfff) ? 0 : WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,
        &ch,1,bytes,sizeof(bytes),NULL,NULL);
    if (!n) { *_errno()=EILSEQ; return EILSEQ; }
    if (!MSVCRT_CHECK_PMT_ERR(size>=(size_t)n,ERANGE)) return ERANGE;
    memcpy(dst,bytes,n);
    if (len) *len=n;
    return 0;
}
