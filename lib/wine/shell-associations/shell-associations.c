/* Opt-in, AMD64 Shell32 #778 interoperability slice.  The installed Windows
 * Shell32 forwards to Windows.Storage!AssocGetPropListForExt, which opens
 * association context with ASSOCF_INIT_DEFAULTTOSTAR and reads PreviewDetails
 * (then Details) for PKEY_PropList_PreviewDetails before calling guest Propsys
 * with the original IID.  This capsule implements only the explicitly supplied
 * guest-class subset below, not Windows' internal COM association provider. */
#include <windows.h>
#include <propsys.h>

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

/* Explicitly retain one successful loader reference for the guest process:
 * COM return values may outlive the call and their vtables live in Propsys.
 * Publication is atomic. Concurrent first calls can acquire additional
 * references, retained until process exit just as the initial one is.
 * Never load the module for a missing or invalid association. */
static PVOID volatile property_module;
static HRESULT parse_qualified_list(LPCWSTR text,REFIID iid,void **out)
{
    typedef HRESULT (WINAPI *parse_list)(LPCWSTR,REFIID,void **);
    if ((text[0]!=L'p' && text[0]!=L'P') || (text[1]!=L'r' && text[1]!=L'R') ||
        (text[2]!=L'o' && text[2]!=L'O') || (text[3]!=L'p' && text[3]!=L'P') ||
        text[4]!=L':' || !text[5]) return E_INVALIDARG;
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
