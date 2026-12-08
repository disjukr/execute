/* Included only by compact AMD64 USER32, using pinned Wine case data and
 * Wine's own transformation helpers and CharUpper* wrappers (Wine-LGPL). */
#include "wine-user32-case-data.inc"

#ifndef IS_SURROGATE_PAIR
#define IS_SURROGATE_PAIR(high,low) ((high)>=0xd800 && (high)<=0xdbff && (low)>=0xdc00 && (low)<=0xdfff)
#endif
#include "wine-user32-case-functions.inc"

/* Private adapter for the extracted callers' sole LCMapStringW case:
 * valid user default locale, plain upper case, positive, in-place length.
 * Plain (not LCMAP_LINGUISTIC_CASING) Wine uses the default upper table
 * regardless of the valid guest user's selected locale. */
static int user32_upper_default(LCID locale,DWORD flags,const WCHAR *src,int srclen,WCHAR *dst,int dstlen)
{
    if (locale!=LOCALE_USER_DEFAULT || flags!=LCMAP_UPPERCASE ||
        !src || src!=dst || srclen<=0 || dstlen!=srclen) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return casemap_string(wine_default_upper,src,srclen,dst,dstlen);
}
#define LCMapStringW user32_upper_default
#include "wine-user32-case-wrappers.inc"
#undef LCMapStringW
