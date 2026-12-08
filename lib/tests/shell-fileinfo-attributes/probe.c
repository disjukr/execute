/* SPDX-License-Identifier: GPL-2.0-or-later */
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

int start(void)
{
    const UINT attrs=SHGFI_ATTRIBUTES, mask=attrs|SHGFI_ATTR_SPECIFIED;
    const WCHAR mode=*GetCommandLineW();
    if (mode==L'O') return failure(file,attrs,ERROR_NOT_SUPPORTED,FALSE) ? 42 : 1;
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
        !failure(file,attrs|SHGFI_DISPLAYNAME,ERROR_NOT_SUPPORTED,FALSE) ||
        !failure(file,SHGFI_ATTR_SPECIFIED,ERROR_NOT_SUPPORTED,FALSE)) return 17;
    struct buffer b;
    initialize(&b,sentinel_attributes);
    if (SHGetFileInfoW(file,0,&b.info,sizeof(b.info)-1,attrs) ||
        GetLastError()!=ERROR_INVALID_PARAMETER || !outputs(&b,sentinel_attributes,FALSE)) return 18;
    WORD desktop=0;
    if (!failure((LPCWSTR)&desktop,attrs|SHGFI_PIDL,ERROR_NOT_SUPPORTED,TRUE)) return 19;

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
