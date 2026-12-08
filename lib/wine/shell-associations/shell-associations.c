/* Opt-in, AMD64 Shell32 #778 interoperability slice.  The installed Windows
 * Shell32 forwards to Windows.Storage!AssocGetPropListForExt, which opens
 * association context with ASSOCF_INIT_DEFAULTTOSTAR and reads PreviewDetails
 * (then Details) for PKEY_PropList_PreviewDetails before calling guest Propsys
 * with the original IID.  This capsule implements only the explicitly supplied
 * guest-class subset below, not Windows' internal COM association provider. */
#include <windows.h>
#include <stddef.h>
#include <propsys.h>
#ifdef EXECUTE_SHELL_RECENT_ICON
struct IExtractIconW;
typedef struct IExtractIconW IExtractIconW;
HRESULT execute_pe_icon_extractor(PCWSTR path,INT index,IExtractIconW **out);
#endif

LSTATUS WINAPI ShellGuestRegistryOpen(HKEY,LPCWSTR,DWORD,REGSAM,PHKEY);
LSTATUS WINAPI ShellGuestRegistryQuery(HKEY,LPCWSTR,LPDWORD,LPDWORD,LPBYTE,LPDWORD);
LSTATUS WINAPI ShellGuestRegistryClose(HKEY);

static const PROPERTYKEY preview_details={ {0xc9944a21,0xa406,0x48fe,{0x82,0x25,0xae,0xc7,0xe2,0x4c,0x21,0x1b}},8 };
static const WCHAR host_class_prefix[]=L"SystemFileAssociations\\";
enum { max_atom=255, max_value_bytes=65536 };
_Static_assert(sizeof(PROPERTYKEY)==20 && sizeof(WCHAR)==2, "AMD64 property ABI");

static BOOL preview_selector(REFPROPERTYKEY key)
{
    if (!key || key->pid!=preview_details.pid ||
        key->fmtid.Data1!=preview_details.fmtid.Data1 ||
        key->fmtid.Data2!=preview_details.fmtid.Data2 ||
        key->fmtid.Data3!=preview_details.fmtid.Data3) return FALSE;
    for (UINT i=0;i<8;++i)
        if (key->fmtid.Data4[i]!=preview_details.fmtid.Data4[i]) return FALSE;
    return TRUE;
}

static BOOL association_atom(LPCWSTR text,BOOL extension)
{
    if (!text || !*text) return FALSE;
    if (extension) {
        if (*text!=L'.' || !text[1] || text[1]==L'.') return FALSE;
    } else if (*text==L'.') return FALSE;
    for (UINT i=0;i<=max_atom;++i) {
        WCHAR ch=text[i];
        if (!ch) return TRUE;
        if ((ch<L'A' || ch>L'Z') && (ch<L'a' || ch>L'z') &&
            (ch<L'0' || ch>L'9') && ch!=L'.' && ch!=L'-' && ch!=L'_') return FALSE;
    }
    return FALSE;
}

static BOOL absent(LSTATUS status)
{
    return status==ERROR_FILE_NOT_FOUND || status==ERROR_PATH_NOT_FOUND;
}

/* A single value, scoped by the existing guest HKCR provider. Missing is
 * S_FALSE internally; malformed or denied higher-priority data does not turn
 * into a lower-priority success. Reject an interior NUL instead of silently
 * parsing a prefix, and validate type/length again on the actual read. */
static HRESULT read_guest_class_string(LPCWSTR path,LPCWSTR name,WCHAR **out)
{
    HKEY key;
    DWORD bytes=0,type=REG_NONE;
    *out=NULL;
    LSTATUS status=ShellGuestRegistryOpen(HKEY_CLASSES_ROOT,path,0,KEY_QUERY_VALUE,&key);
    if (status!=ERROR_SUCCESS) return absent(status) ? S_FALSE : HRESULT_FROM_WIN32(status);
    status=ShellGuestRegistryQuery(key,name,NULL,&type,NULL,&bytes);
    HRESULT hr=absent(status) ? S_FALSE : HRESULT_FROM_WIN32(status);
    if (status==ERROR_SUCCESS) {
        if (type!=REG_SZ || bytes<sizeof(WCHAR) || bytes%sizeof(WCHAR) || bytes>max_value_bytes)
            hr=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        else {
            WCHAR *text=HeapAlloc(GetProcessHeap(),0,bytes);
            if (!text) hr=E_OUTOFMEMORY;
            else {
                DWORD read_bytes=bytes;
                status=ShellGuestRegistryQuery(key,name,NULL,&type,(BYTE *)text,&read_bytes);
                if (status!=ERROR_SUCCESS)
                    hr=absent(status) ? S_FALSE : HRESULT_FROM_WIN32(status);
                else if (type!=REG_SZ || read_bytes<sizeof(WCHAR) || read_bytes>bytes ||
                         read_bytes%sizeof(WCHAR))
                    hr=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                else {
                    DWORD chars=read_bytes/sizeof(WCHAR), i=0;
                    while (i<chars && text[i]) ++i;
                    if (i==chars-1) { *out=text; hr=S_OK; }
                    else hr=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                }
                if (!*out) HeapFree(GetProcessHeap(),0,text);
            }
        }
    }
    ShellGuestRegistryClose(key);
    return hr;
}

#ifdef EXECUTE_SHELL_RECENT_ICON
/* Only the standard guest Folder fallback is represented in this fixture,
 * after the physical Recent object's higher-priority desktop.ini check.
 * No expansion, CLSID/handler activation or synthetic default resource. */
HRESULT execute_recent_folder_default_icon(IExtractIconW **out)
{
    *out=NULL;
    WCHAR *configured=NULL;
    HRESULT hr=read_guest_class_string(L"Folder\\DefaultIcon",L"",&configured);
    if (hr!=S_OK) return hr==S_FALSE ? HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) : hr;
    WCHAR *comma=configured;
    while (*comma && *comma!=L',') ++comma;
    hr=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    if (comma!=configured && *comma) {
        *comma++=0;
        BOOL negative=*comma==L'-';
        if (negative) ++comma;
        const WCHAR *digits=comma;
        UINT value=0;
        while (*comma>=L'0' && *comma<=L'9' && value<=65535)
            value=value*10+(UINT)(*comma++-L'0');
        if (comma!=digits && !*comma && value<=65535)
            hr=execute_pe_icon_extractor(configured,negative?-(INT)value:(INT)value,out);
    }
    HeapFree(GetProcessHeap(),0,configured);
    return hr;
}
#endif


/* Explicitly retain one successful loader reference for the guest process:
 * COM return values may outlive the call and their vtables live in Propsys.
 * Publication is atomic. Concurrent first calls can acquire additional
 * references, retained until process exit just as the initial one is.
 * Never load the module for a missing or invalid association. */
static PVOID volatile property_module;
static BOOL property_list_prefix(LPCWSTR text)
{
    return (text[0]==L'p' || text[0]==L'P') && (text[1]==L'r' || text[1]==L'R') &&
        (text[2]==L'o' || text[2]==L'O') && (text[3]==L'p' || text[3]==L'P') &&
        text[4]==L':' && text[5];
}

static HRESULT parse_qualified_list(LPCWSTR text,REFIID iid,void **out)
{
    typedef HRESULT (WINAPI *parse_list)(LPCWSTR,REFIID,void **);
    if (!property_list_prefix(text)) return E_INVALIDARG;
    HMODULE module=InterlockedCompareExchangePointer(&property_module,NULL,NULL);
    if (!module) {
        module=LoadLibraryW(L"propsys.dll");
        if (!module) {
            DWORD error=GetLastError();
            return HRESULT_FROM_WIN32(error ? error : ERROR_MOD_NOT_FOUND);
        }
        HMODULE existing=InterlockedCompareExchangePointer(&property_module,module,NULL);
        if (existing) module=existing;
    }
    parse_list parser=(parse_list)GetProcAddress(module,"PSGetPropertyDescriptionListFromString");
    if (!parser) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    return parser(text,iid,out);
}

HRESULT WINAPI AssocGetPropListForExt(LPCWSTR association,REFPROPERTYKEY key,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!key || !iid || !association) return E_INVALIDARG;
    if (!preview_selector(key)) return E_FAIL;

    BOOL extension=*association==L'.', star=association[0]==L'*' && !association[1];
    if (!star && !association_atom(association,extension)) return E_INVALIDARG;

    WCHAR extension_class[ARRAYSIZE(host_class_prefix)+max_atom];
    WCHAR *prog_id=NULL;
    const WCHAR *keys[3];
    UINT count=0;
    if (extension) {
        HRESULT hr=read_guest_class_string(association,NULL,&prog_id);
        if (FAILED(hr)) return hr;
        if (prog_id && *prog_id) {
            if (!association_atom(prog_id,FALSE)) {
                HeapFree(GetProcessHeap(),0,prog_id);
                return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
            }
            keys[count++]=prog_id;
        }
        UINT i=0,j=0;
        for (;host_class_prefix[i];++i) extension_class[i]=host_class_prefix[i];
        do { extension_class[i++]=association[j]; } while (association[j++]);
        keys[count++]=extension_class;
    } else if (!star) keys[count++]=association;
    keys[count++]=L"*";

    /* Native retries the secondary selector only after the primary lookup.
     * This guest subset falls through on absence only, never a provider
     * denial, malformed data, or failure of the already-selected parser. */
    static const WCHAR *const fields[]={L"PreviewDetails",L"Details"};
    HRESULT hr=HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION);
    for (UINT field=0;field<ARRAYSIZE(fields);++field) {
        for (UINT i=0;i<count;++i) {
            WCHAR *text;
            HRESULT found=read_guest_class_string(keys[i],fields[field],&text);
            if (found==S_FALSE) continue;
            hr=found;
            if (found==S_OK) {
                hr=parse_qualified_list(text,iid,out);
                HeapFree(GetProcessHeap(),0,text);
            }
            goto done;
        }
    }
done:
    if (prog_id) HeapFree(GetProcessHeap(),0,prog_id);
    return hr;
}

/* Documented Shell default-property selection on the configured guest HKCR
 * view. In contrast to preview associations, there is no separate extension
 * class lookup here: the value belongs to the selected ProgID, or to *. */
static HRESULT read_default_property_list(LPCWSTR extension,WCHAR **out)
{
    WCHAR *prog_id=NULL;
    *out=NULL;
    HRESULT status=read_guest_class_string(extension,NULL,&prog_id);
    if (FAILED(status)) return status;
    if (prog_id && *prog_id) {
        status=association_atom(prog_id,FALSE)
            ? read_guest_class_string(prog_id,L"SetDefaultsFor",out)
            : HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    } else status=S_FALSE;
    if (prog_id) HeapFree(GetProcessHeap(),0,prog_id);
    if (status==S_FALSE) status=read_guest_class_string(L"*",L"SetDefaultsFor",out);
    return status==S_FALSE ? HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION) : status;
}

static const struct {
    const WCHAR *name;
    PROPERTYKEY key;
} date_defaults[]={
    {L"System.Document.DateCreated",{ {0xf29f85e0,0x4ff9,0x1068,{0xab,0x91,0x08,0x00,0x2b,0x27,0xb3,0xd9}},12 }},
    {L"System.Photo.DateTaken",{ {0x14b81da1,0x0135,0x4d31,{0x96,0xd9,0x6c,0xbf,0xc9,0x67,0x1a,0x99}},36867 }},
};
enum { max_default_properties=64 };
_Static_assert(sizeof(PROPVARIANT)==24 && offsetof(PROPVARIANT,filetime)==8,"AMD64 PROPVARIANT ABI");

static HRESULT parse_date_defaults(LPCWSTR text,BYTE *indices,UINT *count)
{
    *count=0;
    if (!property_list_prefix(text)) return E_INVALIDARG;
    for (text+=5;*text;) {
        UINT len=0;
        while (text[len] && text[len]!=L';') {
            WCHAR ch=text[len++];
            if ((ch<L'A'||ch>L'Z')&&(ch<L'a'||ch>L'z')&&
                (ch<L'0'||ch>L'9')&&ch!=L'.'&&ch!=L'_') return E_INVALIDARG;
        }
        if (!len) return E_INVALIDARG;
        UINT kind;
        for (kind=0;kind<ARRAYSIZE(date_defaults);++kind) {
            LPCWSTR name=date_defaults[kind].name;
            UINT i=0;
            while (i<len && name[i] && name[i]==text[i]) ++i;
            if (i==len && !name[i]) break;
        }
        /* Don't fabricate an account identity or mutate a store for a
         * partially supported configured list. */
        if (kind==ARRAYSIZE(date_defaults)) return E_NOTIMPL;
        if (*count>=max_default_properties) return HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW);
        indices[(*count)++]=kind;
        text+=len;
        if (*text==L';') ++text;
    }
    return S_OK;
}

HRESULT WINAPI SHAddDefaultPropertiesByExt(LPCWSTR extension,IPropertyStore *store)
{
    typedef HRESULT (WINAPI *clear_variant)(PROPVARIANT *);
    typedef LONG (NTAPI *query_time)(LARGE_INTEGER *);
    if (!association_atom(extension,TRUE) || !store) return E_INVALIDARG;
    WCHAR *text=NULL;
    HRESULT hr=read_default_property_list(extension,&text);
    if (FAILED(hr)) return hr;
    BYTE indices[max_default_properties];
    UINT count=0;
    hr=parse_date_defaults(text,indices,&count);
    HeapFree(GetProcessHeap(),0,text);
    if (FAILED(hr)) return hr;

    /* A successful GetValue returns a caller-owned variant of any type,
     * not just FILETIME. Require the real guest COM clear routine before
     * reading anything from the store; no borrowed-memory guesses. */
    HMODULE com=GetModuleHandleW(L"combase.dll");
    clear_variant clear=com ? (clear_variant)GetProcAddress(com,"PropVariantClear") : NULL;
    if (!clear) {
        com=GetModuleHandleW(L"ole32.dll");
        if (com) clear=(clear_variant)GetProcAddress(com,"PropVariantClear");
    }
    /* The loader registers the compact guest thunk image under the exact
     * bare built-in name, filesystem PE sources under an absolute path.
     * Do not dispatch an unmapped native syscall based on a DLL basename. */
    static const WCHAR compact[]=L"ntdll.dll";
    WCHAR source[ARRAYSIZE(compact)+1];
    HMODULE ntdll=GetModuleHandleW(compact);
    if (!clear || !ntdll ||
        GetModuleFileNameW(ntdll,source,ARRAYSIZE(source))!=ARRAYSIZE(compact)-1)
        return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    for (UINT i=0;i<ARRAYSIZE(compact);++i)
        if (source[i]!=compact[i]) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    query_time time=(query_time)GetProcAddress(ntdll,"NtQuerySystemTime");
    if (!time) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

    for (UINT i=0;i<count;++i) {
        const PROPERTYKEY *key=&date_defaults[indices[i]].key;
        PROPVARIANT current={0};
        hr=store->lpVtbl->GetValue(store,key,&current);
        BOOL missing=current.vt==VT_EMPTY;
        HRESULT cleaned=clear(&current);
        if (FAILED(hr)) return hr;
        if (FAILED(cleaned)) return cleaned;
        if (!missing) continue;

        /* The native helper samples UTC SYSTEMTIME, then converts it to
         * VT_FILETIME. The genuine guest UTC query already returns FILETIME
         * at browser clock precision, without a timezone conversion. */
        LARGE_INTEGER utc;
        LONG status=time(&utc);
        if (status<0) return HRESULT_FROM_NT(status);
        PROPVARIANT value={0};
        value.vt=VT_FILETIME;
        value.filetime.dwLowDateTime=utc.LowPart;
        value.filetime.dwHighDateTime=(DWORD)utc.HighPart;
        hr=store->lpVtbl->SetValue(store,key,&value);
        if (FAILED(hr)) return hr;
    }
    /* SetValue changes the caller's in-memory property store. Do not write
     * registry/file data or Commit the store on the caller's behalf. */
    return S_OK;
}
