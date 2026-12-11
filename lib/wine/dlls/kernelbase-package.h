/* Package full-name parsing uses Wine kernelbase/version.c. */
#include <appmodel.h>

static const WCHAR *package_find(const WCHAR *text,WCHAR separator)
{
    while (*text && *text!=separator) ++text;
    return *text==separator ? text : NULL;
}

static int package_compare_insensitive(const WCHAR *left,const WCHAR *right,SIZE_T count)
{
    for (SIZE_T i=0;i<count;++i) {
        int result=full_path_ascii_lower(left[i])-full_path_ascii_lower(right[i]);
        if (result || !left[i]) return result;
    }
    return 0;
}

static USHORT package_parse_version_part(const WCHAR *text,void *end,int base)
{
    unsigned value=0;
    while (*text>=L'0' && *text<=L'9') {
        value=value*10+(*text++-L'0');
        if (value>65535) return 0;
    }
    return value;
}

static void package_copy(void *dst,const void *src,SIZE_T length)
{
    for (SIZE_T i=0;i<length;++i) ((BYTE *)dst)[i]=((const BYTE *)src)[i];
}

static void package_fill(void *dst,int value,SIZE_T length)
{
    for (SIZE_T i=0;i<length;++i) ((BYTE *)dst)[i]=value;
}

static BOOL valid_package_component(const WCHAR *text,SIZE_T length,BOOL name)
{
    if (name ? (length<3 || length>50) : length>30) return FALSE;
    if (!length) return TRUE;
    if (text[length-1]==L'.' || full_path_legacy_device(text,length)) return FALSE;
    for (SIZE_T i=0;i<length;++i)
        if (!package_ascii_alphanumeric(text[i]) && text[i]!=L'.' && text[i]!=L'-') return FALSE;
    return TRUE;
}

static BOOL valid_package_version(const WCHAR *start,const WCHAR *end)
{
    for (unsigned part=0;part<4;++part) {
        const WCHAR *number=start;
        unsigned value=0;
        while (start<end && *start>=L'0' && *start<=L'9') {
            value=value*10+(*start++-L'0');
            if (value>65535 || start-number>5) return FALSE;
        }
        if (start==number) return FALSE;
        if (part==3) return start==end;
        if (start==end || *start++!=L'.') return FALSE;
    }
    return FALSE;
}

static BOOL valid_full_package_name(const WCHAR *full_name)
{
    if (!full_name) return FALSE;
    const WCHAR *version=package_find(full_name,L'_');
    if (!version || !valid_package_component(full_name,version-full_name,TRUE)) return FALSE;
    const WCHAR *arch=package_find(version+1,L'_');
    if (!arch || !valid_package_version(version+1,arch)) return FALSE;
    const WCHAR *resource=package_find(arch+1,L'_');
    if (!resource || resource==arch+1) return FALSE;
    const WCHAR *publisher=package_find(resource+1,L'_');
    if (!publisher || !valid_package_component(resource+1,publisher-resource-1,FALSE)) return FALSE;
    ++publisher;
    for (unsigned i=0;i<13;++i) {
        WCHAR ch=full_path_ascii_lower(publisher[i]);
        if (!package_ascii_alphanumeric(ch) || ch==L'i' || ch==L'l' || ch==L'o' || ch==L'u') return FALSE;
    }
    return publisher[13]==0;
}

#define lstrlenW wide_length
#define wcsnicmp package_compare_insensitive
#define wcschr package_find
#define wcstol package_parse_version_part
#define memcpy package_copy
#define memset package_fill
#define FIXME(...) ((void)0)
#include "wine-package-full-name.inc"
#undef FIXME
#undef memset
#undef memcpy
#undef wcstol
#undef wcschr
#undef wcsnicmp
#undef lstrlenW

LONG WINAPI PackageFamilyNameFromFullName(const WCHAR *full_name,UINT32 *length,WCHAR *output)
{
    if (!length || (*length && !output)) return ERROR_INVALID_PARAMETER;
    union {
        PACKAGE_ID id;
        BYTE bytes[sizeof(PACKAGE_ID)+(50+1+30+1+13+1)*sizeof(WCHAR)];
    } parsed;
    UINT32 size=sizeof(parsed.bytes);
    LONG error=PackageIdFromFullName(full_name,PACKAGE_INFORMATION_BASIC,&size,parsed.bytes);
    if (error) return error;
    WCHAR family[50+1+13+1];
    SIZE_T name=wide_length(parsed.id.name);
    package_copy(family,parsed.id.name,name*sizeof(WCHAR));
    family[name++]=L'_';
    package_copy(family+name,parsed.id.publisherId,14*sizeof(WCHAR));
    return copy_package_string(family,length,output);
}

LONG WINAPI GetCurrentPackageFamilyName(UINT32 *length,WCHAR *output)
{
    return current_package_name(6,length,output);
}
