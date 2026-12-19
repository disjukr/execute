#include "oleaut32-port.h"
#include "variant.h"
#include <stdarg.h>

/* The pinned Wine sources use these IIDs to tag interface SAFEARRAYs. */
const IID IID_IUnknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
const IID IID_IDispatch = {0x00020400, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

const IID GUID_NULL;
HMODULE hProxyDll;
WINE_DEFAULT_DEBUG_CHANNEL(ole);
WINE_DECLARE_DEBUG_CHANNEL(heap);

#include "wine-oleaut-memory.inc"
#include "wine-bstr.inc"
#ifdef _WIN64
#include "oleaut32-bstr-rpc.h"
#endif
#include "wine-variant-lifetime.inc"

#ifdef _WIN64
BOOL automation_ctype(WCHAR ch, WORD mask)
{
    WORD type;
    return GetStringTypeW(CT_CTYPE1, &ch, 1, &type) && (type & mask);
}

LCID automation_convert_locale(LCID lcid)
{
    WCHAR language[9];
    if (GetLocaleInfoW(lcid, LOCALE_ILANGUAGE, language, ARRAY_SIZE(language)))
        return wcstoul(language, NULL, 16);
    return lcid;
}

WCHAR DECLSPEC_IMPORT WINAPI RtlDowncaseUnicodeChar(WCHAR);

int automation_wcsnicmp(const WCHAR *left, const WCHAR *right, SIZE_T count)
{
    while (count--)
    {
        WCHAR a = RtlDowncaseUnicodeChar(*left++);
        WCHAR b = RtlDowncaseUnicodeChar(*right++);
        if (!a || a != b) return a - b;
    }
    return 0;
}

int automation_swprintf(WCHAR *buffer, SIZE_T count, const WCHAR *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = __stdio_common_vswprintf(0, buffer, count, format, NULL, args);
    va_end(args);
    return result;
}

/* The guest registry owns type library registration. Match the requested
 * major and a compatible minor version, preferring an exact match, then
 * search native and Win32 paths in Wine's LCID fallback order. */
HRESULT WINAPI QueryPathOfRegTypeLib(REFGUID id,WORD major,WORD minor,LCID lcid,BSTR *out)
{
    WCHAR key[64],version[16],path[MAX_PATH],subkey[48];
    HKEY root;
    if (!id || !out) return E_INVALIDARG;
    *out=NULL;
    automation_swprintf(key,64,L"TypeLib\\{%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
        id->Data1,id->Data2,id->Data3,id->Data4[0],id->Data4[1],id->Data4[2],id->Data4[3],
        id->Data4[4],id->Data4[5],id->Data4[6],id->Data4[7]);
    LSTATUS error=RegOpenKeyExW(HKEY_CLASSES_ROOT,key,0,KEY_READ,&root);
    if (error) return error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND ?
                     TYPE_E_LIBNOTREGISTERED : TYPE_E_REGISTRYACCESS;
    BOOL any=major==0xffff && minor==0xffff, found=FALSE;
    DWORD best=0;
    for (DWORD i=0;;i++) {
        DWORD length=16;
        error=RegEnumKeyExW(root,i,version,&length,NULL,NULL,NULL,NULL);
        if (error==ERROR_MORE_DATA) continue;
        if (error) break;
        WCHAR *end;
        DWORD a=wcstoul(version,&end,16);
        if (end==version || *end!='.' || a>0xffff) continue;
        WCHAR *start=end+1;
        DWORD b=wcstoul(start,&end,16);
        if (end==start || *end || b>0xffff || (!any && (a!=major || b<minor))) continue;
        DWORD candidate=(a<<16)|b;
        if (!any && b==minor) { best=candidate; found=TRUE; break; }
        if (!found || candidate>best) best=candidate;
        found=TRUE;
    }
    HRESULT result=TYPE_E_LIBNOTREGISTERED;
    if (found) {
        LCID languages[]={lcid,SUBLANGID(lcid),0};
        for (int bits=64;bits>=32;bits-=32) for (unsigned i=0;i<3;i++) {
            if (i && languages[i]==languages[i-1]) continue;
            automation_swprintf(subkey,48,L"%x.%x\\%x\\win%u",best>>16,best&0xffff,languages[i],bits);
            LONG size=sizeof(path);
            if (RegQueryValueW(root,subkey,path,&size)) continue;
            path[MAX_PATH-1]=0;
            *out=SysAllocString(path);
            result=*out ? S_OK : E_OUTOFMEMORY;
            goto done;
        }
    }
done:
    RegCloseKey(root);
    return result;
}

HRESULT WINAPI LoadRegTypeLib(REFGUID id,WORD major,WORD minor,LCID lcid,ITypeLib **out)
{
    if (!out) return E_INVALIDARG;
    *out=NULL;
    BSTR path=NULL;
    HRESULT hr=QueryPathOfRegTypeLib(id,major,minor,lcid,&path);
    if (FAILED(hr)) return hr;
    /* No binary type library reader is installed in this guest yet. */
    SysFreeString(path);
    return TYPE_E_CANTLOADLIBRARY;
}

static void automation_copy_number(WCHAR *out, const WCHAR *text, int length)
{
    SIZE_T size = wcslen(text);
    if (size >= length) size = length - 1;
    memcpy(out, text, size * sizeof(WCHAR));
    out[size] = 0;
}

#include "wine-oleaut-number-format.inc"

/* These are private bindings for the small canonical strings emitted by
 * Wine's VARIANT formatter. The NLS patterns come from the guest locale. */
int WINAPI automation_number_format(LCID lcid, DWORD flags, const WCHAR *value,
                                    const NUMBERFMTW *format, WCHAR *buffer, int length)
{
    WCHAR language[9];
    if (!GetLocaleInfoW(lcid, LOCALE_ILANGUAGE, language, ARRAY_SIZE(language))) return 0;
    return get_number_format(lcid, flags, value, format, buffer, length);
}

int WINAPI automation_currency_format(LCID lcid, DWORD flags, const WCHAR *value,
                                      const CURRENCYFMTW *format, WCHAR *buffer, int length)
{
    WCHAR language[9];
    if (!GetLocaleInfoW(lcid, LOCALE_ILANGUAGE, language, ARRAY_SIZE(language))) return 0;
    return get_currency_format(lcid, flags, value, format, buffer, length);
}

#include "wine-variant-coercion.inc"
#endif

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        hProxyDll = instance;
        bstr_cache_enabled = !GetEnvironmentVariableW(L"oanocache", NULL, 0);
    }
    return TRUE;
}
