/* SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

static const WCHAR file[]=L"c:\\Attrs\\테스트.ExE";
static const WCHAR folder[]=L"C:\\Attrs\\Docs";
static const WCHAR moving[]=L"C:\\Attrs\\Moving";
static const HICON sentinel_icon=(HICON)(ULONG_PTR)0x1234432155ull;
enum { sentinel_error=0x7f010203u, sentinel_attributes=0xabcdef12u, sentinel_index=781 };
static const SFGAOF directory_bits=SFGAO_FILESYSTEM|SFGAO_FILESYSANCESTOR|SFGAO_FOLDER;
struct buffer {
    UINT64 before;
    SHFILEINFOW info;
    UINT64 after;
};

static void initialize(struct buffer *b, DWORD attrs)
{
    b->before=0xbabe001122334455ull;
    b->after=0xbeef998877665544ull;
    b->info.hIcon=sentinel_icon;
    b->info.iIcon=sentinel_index;
    b->info.dwAttributes=attrs;
    b->info.szDisplayName[0]=L'a';
    b->info.szDisplayName[1]=L'b';
    b->info.szTypeName[0]=L'c';
    b->info.szTypeName[1]=L'd';
    SetLastError(sentinel_error);
}
static BOOL outputs(const struct buffer *b,DWORD attrs,BOOL reset)
{
    return b->before==0xbabe001122334455ull && b->after==0xbeef998877665544ull &&
        b->info.hIcon==sentinel_icon && b->info.dwAttributes==attrs &&
        b->info.iIcon==(reset ? 0 : sentinel_index) &&
        b->info.szDisplayName[0]==(reset ? 0 : L'a') && b->info.szDisplayName[1]==L'b' &&
        b->info.szTypeName[0]==(reset ? 0 : L'c') && b->info.szTypeName[1]==L'd';
}
static BOOL success(LPCWSTR input,UINT flags,DWORD want,DWORD result)
{
    struct buffer b;
    initialize(&b,want);
    const DWORD_PTR ok=SHGetFileInfoW(input,FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_HIDDEN,
                                      &b.info,sizeof(b.info),flags);
    return ok==1 && GetLastError()==sentinel_error && outputs(&b,result,TRUE);
}
static BOOL failure(LPCWSTR input,UINT flags,DWORD error,BOOL reset)
{
    struct buffer b;
    initialize(&b,sentinel_attributes);
    const DWORD_PTR ok=SHGetFileInfoW(input,FILE_ATTRIBUTE_DIRECTORY,
                                      &b.info,sizeof(b.info),flags);
    return !ok && GetLastError()==error && outputs(&b,sentinel_attributes,reset);
}

static BOOL equal_wide(LPCWSTR a,LPCWSTR b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static BOOL shown(LPCWSTR input,UINT flags,DWORD want,DWORD result,LPCWSTR label)
{
    struct buffer b;
    initialize(&b,want);
    UINT end=0;
    while (label[end]) ++end;
    b.info.szDisplayName[end+1]=L'!';
    const DWORD_PTR got=SHGetFileInfoW(input,FILE_ATTRIBUTE_DIRECTORY,
                                       &b.info,sizeof(b.info),flags);
    return got==1 && GetLastError()==sentinel_error && equal_wide(b.info.szDisplayName,label) &&
        b.info.szDisplayName[end+1]==L'!' && b.info.dwAttributes==result &&
        b.before==0xbabe001122334455ull && b.after==0xbeef998877665544ull &&
        b.info.hIcon==sentinel_icon && !b.info.iIcon &&
        !b.info.szTypeName[0] && b.info.szTypeName[1]==L'd';
}

static int display_checks(void)
{
    const UINT display=SHGFI_DISPLAYNAME;
    const UINT combined=display|SHGFI_ATTRIBUTES|SHGFI_ATTR_SPECIFIED;
    static const WCHAR extensionless[]=L"c:\\Attrs\\리을";
    static const WCHAR dotted_folder[]=L"C:\\Attrs\\문서.v2";
    if (!shown(extensionless,display,sentinel_attributes,sentinel_attributes,L"리을")) return 30;
    if (!shown(dotted_folder,combined,SFGAO_FOLDER|SFGAO_VALIDATE,SFGAO_FOLDER,L"문서.v2")) return 31;

    static const IID iid_item={0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
    IShellItem *item=NULL;
    if (SHCreateItemFromParsingName(extensionless,NULL,&iid_item,(void **)&item)!=S_OK || !item) return 32;
    PWSTR value=NULL;
    HRESULT hr=IShellItem_GetDisplayName(item,SIGDN_NORMALDISPLAY,&value);
    const BOOL same=hr==S_OK && value && equal_wide(value,L"리을");
    /* This fixture supplies no COM task allocator DLL, so these Shell
     * items use their existing guest process-heap allocator. */
    if (value) HeapFree(GetProcessHeap(),0,value);
    if (IShellItem_Release(item) || !same) return 33;

    PIDLIST_ABSOLUTE pidl=NULL;
    if (SHParseDisplayName(dotted_folder,NULL,&pidl,0,NULL)!=S_OK || !pidl) return 34;
    const BOOL physical=shown((LPCWSTR)pidl,display|SHGFI_PIDL,
                              sentinel_attributes,sentinel_attributes,L"문서.v2");
    ILFree(pidl);
    if (!physical) return 35;
    if (!shown(file,combined,SFGAO_FILESYSTEM,SFGAO_FILESYSTEM,L"테스트.ExE") ||
        !shown(L"C:\\Attrs\\.hidden",display,sentinel_attributes,sentinel_attributes,L".hidden") ||
        !shown(L"C:\\",display,sentinel_attributes,sentinel_attributes,L"C:\\")) return 36;
    if (!failure(L"C:\\Attrs\\Missing",combined,ERROR_FILE_NOT_FOUND,TRUE) ||
        !failure(L"C:\\Attrs\\Denied",display,ERROR_ACCESS_DENIED,TRUE)) return 37;
    WORD desktop=0;
    SHFILEINFOW virtual_info;
    if (!SHGetFileInfoW((LPCWSTR)&desktop,0,&virtual_info,sizeof(virtual_info),display|SHGFI_PIDL) ||
        !virtual_info.szDisplayName[0] ||
        !failure(L"C:\\Attrs\\NUL",display,ERROR_INVALID_NAME,TRUE) ||
        !failure(extensionless,display|SHGFI_ATTR_SPECIFIED,ERROR_NOT_SUPPORTED,FALSE) ||
        !failure(extensionless,display|SHGFI_USEFILEATTRIBUTES,ERROR_NOT_SUPPORTED,FALSE)) return 38;
    struct buffer b;
    initialize(&b,sentinel_attributes);
    if (SHGetFileInfoW(extensionless,0,&b.info,sizeof(b.info)-1,display) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || !outputs(&b,sentinel_attributes,FALSE)) return 39;
    return 42;
}

int start(void)
{
    const UINT attrs=SHGFI_ATTRIBUTES, mask=attrs|SHGFI_ATTR_SPECIFIED;
    const WCHAR mode=*GetCommandLineW();
    if (mode==L'H') return shown(file,SHGFI_DISPLAYNAME,sentinel_attributes,sentinel_attributes,L"테스트") ? 42 : 1;
    if (mode==L'Q') return failure(file,SHGFI_DISPLAYNAME,ERROR_NOT_SUPPORTED,TRUE) ? 42 : 4;
    if (mode==L'D') return display_checks();
    if (mode==L'A') return failure(file,attrs,ERROR_NOT_SUPPORTED,TRUE) ? 42 : 2;
    if (!success(file,attrs,sentinel_attributes,SFGAO_FILESYSTEM)) return 10;
    if (!success(folder,attrs,sentinel_attributes,directory_bits)) return 11;
    if (!success(folder,mask,SFGAO_FOLDER|SFGAO_HASPROPSHEET|SFGAO_VALIDATE,SFGAO_FOLDER)) return 12;
    if (!success(file,mask,SFGAO_FOLDER|SFGAO_HIDDEN|SFGAO_READONLY|SFGAO_CANDELETE,0)) return 13;
    if (!success(file,mask,0,0)) return 14;

    if (!failure(L"C:\\Attrs\\Missing",attrs,ERROR_FILE_NOT_FOUND,TRUE) ||
        !failure(L"C:\\Attrs\\Denied",mask,ERROR_ACCESS_DENIED,TRUE)) return 15;
    if (!failure(L"\\\\server\\share\\file",attrs,ERROR_INVALID_NAME,TRUE) ||
        !failure(L"C:\\Attrs\\NUL",attrs,ERROR_INVALID_NAME,TRUE) ||
        !failure(L"relative.txt",attrs,ERROR_INVALID_NAME,TRUE)) return 16;
    if (!failure(file,attrs|SHGFI_USEFILEATTRIBUTES,ERROR_NOT_SUPPORTED,FALSE) ||
        !failure(file,attrs|SHGFI_TYPENAME,ERROR_NOT_SUPPORTED,FALSE) ||
        !failure(file,SHGFI_ATTR_SPECIFIED,ERROR_NOT_SUPPORTED,FALSE)) return 17;
    struct buffer b;
    initialize(&b,sentinel_attributes);
    if (SHGetFileInfoW(file,0,&b.info,sizeof(b.info)-1,attrs) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || !outputs(&b,sentinel_attributes,FALSE)) return 18;
    WORD desktop=0;
    if (!success((LPCWSTR)&desktop,mask|SHGFI_PIDL,SFGAO_FOLDER|SFGAO_FILESYSTEM,SFGAO_FOLDER)) return 19;

    PIDLIST_ABSOLUTE pidl=NULL;
    if (SHParseDisplayName(folder,NULL,&pidl,0,NULL)!=S_OK || !pidl) return 20;
    const BOOL physical=success((LPCWSTR)pidl,mask|SHGFI_PIDL,SFGAO_FOLDER|SFGAO_FILESYSTEM,
                                SFGAO_FOLDER|SFGAO_FILESYSTEM);
    ILFree(pidl);
    if (!physical) return 21;
    pidl=NULL;
    if (SHParseDisplayName(moving,NULL,&pidl,0,NULL)!=S_OK || !pidl) return 22;
    const BOOL stale=failure((LPCWSTR)pidl,attrs|SHGFI_PIDL,ERROR_FILE_NOT_FOUND,TRUE);
    ILFree(pidl);
    return stale ? 42 : 23;
}
