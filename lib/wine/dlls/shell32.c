#define _SHELL32_
#define COBJMACROS
#include <stddef.h>
#include <limits.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);
/* Wine shell32 forwards this function to shcore. Keep its parser verbatim
 * while binding string primitives and thread-local errors to the guest. */
static int shell_strlen(const WCHAR *s)
{
    const WCHAR *p = s;
    while (*p) ++p;
    return p - s;
}
static WCHAR *shell_strcpy(WCHAR *dst, const WCHAR *src)
{
    WCHAR *p = dst;
    while ((*p++ = *src++)) {}
    return dst;
}
#ifdef _WIN64
__declspec(dllimport) void WINAPI RtlSetLastWin32Error(DWORD);
#define SetLastError RtlSetLastWin32Error
#endif
/* Keep the pinned shellole implementation without making every Shell32
 * caller load USER32/GDI32. These thunks are the same guest backend used
 * by the public USER32 imports (and the full Wine Win32u bridge). */
ULONG_PTR WindowStyleLong(HWND hwnd,INT offset,ULONG_PTR value,BOOL write);
static BOOL shell_is_window(HWND hwnd)
{
    if (!hwnd) return FALSE;
    if (GuiRequest(hwnd, GUI_IS_WINDOW, 0, NULL)) return TRUE;
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return FALSE;
}
static LONG shell_get_window_long(HWND hwnd, INT offset)
{
    return WindowStyleLong(hwnd, offset, 0, FALSE);
}
static LONG shell_set_window_long(HWND hwnd, INT offset, LONG value)
{
    return WindowStyleLong(hwnd, offset, (ULONG_PTR)value, TRUE);
}
#define IsWindow shell_is_window
#define GetWindowLongA shell_get_window_long
#define SetWindowLongA shell_set_window_long
#define lstrlenW shell_strlen
#define lstrcpyW shell_strcpy
#ifdef _WIN64
#include "wine-functions.inc"
#undef SetLastError
#else
#include "wine-shell32.inc"
#endif
#undef SetWindowLongA
#undef GetWindowLongA
#undef IsWindow
#undef lstrcpyW
#undef lstrlenW
#include "shell-file-operation.h"

/* The Execute desktop reserves the strip below rcWork for its taskbar.
 * Use the same live monitor snapshot as USER32, including on WoW64.
 * A standalone display has no shell bar or reserved pixels. */
ULONG_PTR GuestMonitor(ULONG_PTR first,ULONG_PTR second,UINT operation);
UINT_PTR WINAPI SHAppBarMessage(DWORD message,APPBARDATA *data)
{
    switch (message) {
    case ABM_GETSTATE:
    case ABM_GETAUTOHIDEBAR:
#ifdef ABM_GETAUTOHIDEBAREX
    case ABM_GETAUTOHIDEBAREX:
#endif
        /* No auto-hide or legacy always-on-top state on this desktop. */
        return 0;
    case ABM_GETTASKBARPOS: {
        if (!data) return FALSE;
        RECT origin={0};
        MONITORINFO info={.cbSize=sizeof(info)};
        ULONG_PTR primary=GuestMonitor((ULONG_PTR)&origin,MONITOR_DEFAULTTOPRIMARY,GUEST_MONITOR_FROM_RECT);
        if (!primary || !GuestMonitor(primary,(ULONG_PTR)&info,GUEST_MONITOR_GET_INFO) ||
            info.rcWork.bottom>=info.rcMonitor.bottom) return FALSE;
        data->uEdge=ABE_BOTTOM;
        data->rc=info.rcMonitor;
        data->rc.top=info.rcWork.bottom;
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }
    case ABM_QUERYPOS:
        /* Windows leaves the proposed rectangle unchanged for a query
         * without a registered appbar. Never claim to reserve it. */
        if (!data) return FALSE;
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    default:
        return FALSE;
    }
}

struct notification {
    unsigned id, flags, callback, version, iconLow, iconHigh;
    WCHAR tip[128];
};
BOOL WINAPI Shell_NotifyIconW(DWORD action, NOTIFYICONDATAW *data)
{
    if (!data || data->cbSize < offsetof(NOTIFYICONDATAW,szTip)) return FALSE;
    struct notification note;
    note.id=data->uID;
    note.flags=data->uFlags;
    note.callback=data->uCallbackMessage;
    note.iconLow=(unsigned)(UINT_PTR)data->hIcon;
    note.iconHigh=(unsigned)((UINT64)(UINT_PTR)data->hIcon>>32);
    note.version=data->cbSize >= offsetof(NOTIFYICONDATAW,uVersion)+4 ? data->uVersion : 0;
    unsigned count=(data->cbSize - offsetof(NOTIFYICONDATAW,szTip))/sizeof(WCHAR);
    unsigned i=0;
    if (note.flags & NIF_TIP)
        while (i<127 && i<count && data->szTip[i]) {note.tip[i]=data->szTip[i]; ++i;}
    note.tip[i]=0;
    return GuiRequest(data->hWnd,GUI_TRAY_NOTIFY,action,(unsigned *)&note);
}
BOOL WINAPI Shell_NotifyIconA(DWORD action, NOTIFYICONDATAA *data)
{
    if (!data || data->cbSize < offsetof(NOTIFYICONDATAA,szTip)) return FALSE;
    NOTIFYICONDATAW wide;
    wide.cbSize=sizeof(wide);
    wide.hIcon=data->hIcon;
    wide.hWnd=data->hWnd;
    wide.uID=data->uID;
    wide.uFlags=data->uFlags;
    wide.uCallbackMessage=data->uCallbackMessage;
    wide.uVersion=data->cbSize >= offsetof(NOTIFYICONDATAA,uVersion)+4 ? data->uVersion : 0;
    unsigned n=0, limit=data->cbSize - offsetof(NOTIFYICONDATAA,szTip);
    while ((wide.uFlags & NIF_TIP) && n<127 && n<limit && data->szTip[n]) ++n;
    int len=n ? MultiByteToWideChar(CP_ACP,0,data->szTip,n,wide.szTip,127) : 0;
    wide.szTip[len]=0;
    return Shell_NotifyIconW(action,&wide);
}

/* The direct ID-list providers from Wine's SHGetIDListFromObject. Ownership
 * remains with the provider's COM allocator; never reallocate its result on
 * the guest process heap. Data-object and folder-view indirection require
 * more of the Shell namespace. */
HRESULT WINAPI SHGetIDListFromObject(IUnknown *object, PIDLIST_ABSOLUTE *result)
{
    static const GUID persist_id_list = {0x1079acfc, 0x29bd, 0x11d3, {0x8e,0x0d,0x00,0xc0,0x4f,0x68,0x37,0xd5}};
    static const GUID persist_folder2 = {0x1ac3d9f0, 0x175c, 0x11d1, {0x95,0xbe,0x00,0x60,0x97,0x97,0xea,0x4f}};
    IPersistIDList *id_list;
    IPersistFolder2 *folder;
    HRESULT hr, id_list_error = S_OK;

    if (!result) return E_POINTER;
    *result = NULL;
    if (!object) return E_NOINTERFACE;
    hr = IUnknown_QueryInterface(object, &persist_id_list, (void **)&id_list);
    if (SUCCEEDED(hr)) {
        hr = IPersistIDList_GetIDList(id_list, result);
        IPersistIDList_Release(id_list);
        if (SUCCEEDED(hr)) return hr;
        id_list_error = hr;
        *result = NULL;
    }
    hr = IUnknown_QueryInterface(object, &persist_folder2, (void **)&folder);
    if (SUCCEEDED(hr)) {
        hr = IPersistFolder2_GetCurFolder(folder, result);
        IPersistFolder2_Release(folder);
        if (FAILED(hr)) *result = NULL;
        return hr;
    }
    return FAILED(id_list_error) ? id_list_error : hr;
}

static WORD pidl_word(const BYTE *data)
{
    return data[0] | ((WORD)data[1] << 8);
}

/* Wine shell32/pidl.c: these operations depend only on SHITEMID lengths,
 * not on the namespace-specific payload, and the terminator is a WORD.
 * Guest PIDLs can contain unaligned items. Reject invalid short item
 * headers before stepping or mutating; the caller owns the full buffer. */
static const BYTE *scan_pidl(const BYTE *start, SIZE_T *size)
{
    const BYTE *item = start, *last = start;
    if (!start) return NULL;

    WORD count;
    while ((count = pidl_word(item))) {
        if (count < sizeof(WORD) || (UINT_PTR)item > (UINT_PTR)-1 - count - sizeof(WORD))
            return NULL;
        last = item;
        item += count;
    }
    if (size) *size = item - start + sizeof(WORD);
    return last;
}

PUITEMID_CHILD WINAPI ILFindLastID(PCUIDLIST_RELATIVE pidl)
{
    return (PUITEMID_CHILD)scan_pidl((const BYTE *)pidl, NULL);
}

BOOL WINAPI ILRemoveLastID(PUIDLIST_RELATIVE pidl)
{
    BYTE *last = (BYTE *)scan_pidl((const BYTE *)pidl, NULL);
    if (!last || !pidl_word(last)) return FALSE;
    last[0] = last[1] = 0;
    return TRUE;
}

#include "shell-task-memory.h"

static WCHAR *shell_acp_string(LPCSTR text)
{
    if (!text) return NULL;
    int count=MultiByteToWideChar(CP_ACP,0,text,-1,NULL,0);
    if (!count || (SIZE_T)count>(SIZE_T)-1/sizeof(WCHAR)) return NULL;
    WCHAR *wide=shell_item_task_alloc((SIZE_T)count*sizeof(*wide));
    if (wide && !MultiByteToWideChar(CP_ACP,0,text,-1,wide,count)) {
        shell_item_task_free(wide);
        return NULL;
    }
    return wide;
}

/* Wine shellole.c delegates SHGetMalloc to CoGetMalloc(MEMCTX_TASK).
 * Keep COMBASE lazy for programs using only SHFOLDER or icon routines.
 * The allocator's vtable belongs to the calling process and ABI. */
HRESULT WINAPI SHGetMalloc(IMalloc **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    HMODULE com=GetModuleHandleW(L"combase.dll");
    if (!com) com=LoadLibraryW(L"combase.dll");
    if (!com) return HRESULT_FROM_WIN32(GetLastError());
    HRESULT (WINAPI *get)(DWORD,IMalloc **)=(void *)GetProcAddress(com,"CoGetMalloc");
    return get ? get(MEMCTX_TASK,out) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

/* The explicit AppUserModelID belongs to the process. The 128 UTF-16
 * slots include the terminator. An empty ID clears the previous value. */
static SRWLOCK app_id_lock;
static WCHAR explicit_app_id[128];

HRESULT WINAPI SetCurrentProcessExplicitAppUserModelID(PCWSTR name)
{
    if (!name) return E_INVALIDARG;
    unsigned n=0;
    while (n<ARRAYSIZE(explicit_app_id) && name[n]) ++n;
    if (n==ARRAYSIZE(explicit_app_id)) return E_INVALIDARG;
    AcquireSRWLockExclusive(&app_id_lock);
    for (unsigned i=0;i<=n;++i) explicit_app_id[i]=name[i];
    ReleaseSRWLockExclusive(&app_id_lock);
    return S_OK;
}

HRESULT WINAPI GetCurrentProcessExplicitAppUserModelID(PWSTR *out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    WCHAR name[ARRAYSIZE(explicit_app_id)];
    AcquireSRWLockShared(&app_id_lock);
    shell_strcpy(name,explicit_app_id);
    ReleaseSRWLockShared(&app_id_lock);
    if (!name[0]) return E_FAIL;

    IMalloc *allocator;
    HRESULT hr=SHGetMalloc(&allocator);
    if (FAILED(hr)) return hr;
    PWSTR copy=IMalloc_Alloc(allocator,(shell_strlen(name)+1)*sizeof(WCHAR));
    IMalloc_Release(allocator);
    if (!copy) return E_OUTOFMEMORY;
    *out=shell_strcpy(copy,name);
    return S_OK;
}

void *WINAPI SHAlloc(SIZE_T size)
{
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc,&release);
    return alloc && release ? alloc(size) : HeapAlloc(GetProcessHeap(),0,size);
}

PIDLIST_RELATIVE WINAPI ILClone(PCUIDLIST_RELATIVE pidl)
{
    SIZE_T size;
    if (!scan_pidl((const BYTE *)pidl, &size)) return NULL;
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc, &release);
    BYTE *copy = alloc && release ? alloc(size) : HeapAlloc(GetProcessHeap(), 0, size);
    if (copy) {
        const BYTE *data = (const BYTE *)pidl;
        for (SIZE_T i = 0; i < size; ++i) copy[i] = data[i];
    }
    return (PIDLIST_RELATIVE)copy;
}

/* Packed IDs are opaque: their length fields, not their alignment or
 * filesystem interpretation, define these Wine Shell32 operations. */
UINT WINAPI ILGetSize(PCUIDLIST_RELATIVE pidl)
{
    SIZE_T size;
    return scan_pidl((const BYTE *)pidl, &size) && size <= UINT_MAX ? (UINT)size : 0;
}

PUIDLIST_RELATIVE WINAPI ILGetNext(PCUIDLIST_RELATIVE pidl)
{
    const BYTE *data = (const BYTE *)pidl;
    if (!data) return NULL;
    WORD bytes = pidl_word(data);
    if (bytes < sizeof(WORD) || (UINT_PTR)data > (UINT_PTR)-1 - bytes - sizeof(WORD))
        return NULL;
    return (PUIDLIST_RELATIVE)(data + bytes);
}

PITEMID_CHILD WINAPI ILCloneFirst(PCUIDLIST_RELATIVE pidl)
{
    const BYTE *data = (const BYTE *)pidl;
    if (!data) return NULL;
    WORD bytes = pidl_word(data);
    if (bytes && !ILGetNext(pidl)) return NULL;
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc, &release);
    SIZE_T size = (SIZE_T)bytes + sizeof(WORD);
    BYTE *copy = alloc && release ? alloc(size) : HeapAlloc(GetProcessHeap(), 0, size);
    if (copy) {
        for (SIZE_T i = 0; i < bytes; ++i) copy[i] = data[i];
        copy[bytes] = copy[bytes + 1] = 0;
    }
    return (PITEMID_CHILD)copy;
}

PIDLIST_ABSOLUTE WINAPI ILCombine(PCIDLIST_ABSOLUTE parent, PCUIDLIST_RELATIVE child)
{
    if (!parent) return (PIDLIST_ABSOLUTE)ILClone(child);
    if (!child) return (PIDLIST_ABSOLUTE)ILClone((PCUIDLIST_RELATIVE)parent);
    UINT first = ILGetSize((PCUIDLIST_RELATIVE)parent), second = ILGetSize(child);
    if (!first || !second || first - sizeof(WORD) > UINT_MAX - second) return NULL;
    first -= sizeof(WORD);
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc, &release);
    SIZE_T size = (SIZE_T)first + second;
    BYTE *copy = alloc && release ? alloc(size) : HeapAlloc(GetProcessHeap(), 0, size);
    if (copy) {
        for (SIZE_T i = 0; i < first; ++i) copy[i] = ((const BYTE *)parent)[i];
        for (SIZE_T i = 0; i < second; ++i) copy[first + i] = ((const BYTE *)child)[i];
    }
    return (PIDLIST_ABSOLUTE)copy;
}

void WINAPI ILFree(PIDLIST_RELATIVE pidl)
{
    if (!pidl) return;
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc, &release);
    if (alloc && release) release(pidl);
    else HeapFree(GetProcessHeap(), 0, pidl);
}

/* Pinned Wine SHFree delegates to the COM task allocator. Unlike ILFree,
 * its input is not a PIDL and needs no interpretation. The compact standalone
 * guest uses the same process-heap fallback for its own shell/task memory. */
void WINAPI SHFree(void *memory)
{
    if (!memory) return;
    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc,&release);
    if (alloc && release) release(memory);
    else HeapFree(GetProcessHeap(),0,memory);
}

/* Wine shell32/pidl.h filesystem items: prefer the Unicode long-name
 * extension, and never re-interpret virtual namespace data as a path. */
static UINT shell_pidl_file_extension(const BYTE *item,UINT count)
{
    UINT ext=pidl_word(item+count-sizeof(WORD));
    return !(ext&1) && ext>=16 && ext+24<=count && pidl_word(item+ext)==count-ext ? ext : 0;
}

static BOOL shell_pidl_component(const BYTE *item, WCHAR path[MAX_PATH], UINT *length)
{
    WORD count = pidl_word(item);
    if (count < 15 || (item[2] != 0x30 && item[2] != 0x31 && item[2] != 0x32))
        return FALSE;

    UINT start = *length;
    UINT extension = shell_pidl_file_extension(item,count);
    if (extension) {
        UINT i = extension + 20; /* FileStructW.wszName. */
        for (; i + sizeof(WORD) <= count - sizeof(WORD); i += sizeof(WORD)) {
            WCHAR c = pidl_word(item + i);
            if (!c) break;
            if (*length >= MAX_PATH - 1) return FALSE;
            path[(*length)++] = c;
        }
        if (i + sizeof(WORD) > count - sizeof(WORD)) return FALSE;
    } else {
        UINT i = 14; /* FileStruct.szNames in an SHITEMID. */
        while (i < count && item[i]) ++i;
        if (i == count || i == 14) return FALSE;
        int chars = MultiByteToWideChar(CP_ACP, 0, (const char *)item + 14,
                                       i - 14, path + *length, MAX_PATH - 1 - *length);
        if (!chars) return FALSE;
        *length += chars;
    }
    if (*length == start || (path[start] == L'.' &&
        (*length == start + 1 || (*length == start + 2 && path[start+1] == L'.'))))
        return FALSE;
    for (UINT i = start; i < *length; ++i)
        if (path[i] == L'\\' || path[i] == L'/' || path[i] == L':') return FALSE;
    path[*length] = 0;
    return TRUE;
}

/* Wine pidl.c _ILCreateMyComputer: one PT_GUID SHITEMID, not a full
 * terminated PIDL. The filesystem constructor appends the drive items. */
static const BYTE shell_computer_item[]={20,0,0x1f,0,
    0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,0xa2,0xd8,0x08,0x00,0x2b,0x30,0x30,0x9d};

static BOOL shell_pidl_my_computer(const BYTE *item)
{
    if (pidl_word(item)!=sizeof(shell_computer_item) || item[2]!=shell_computer_item[2]) return FALSE;
    for (UINT i=4;i<sizeof(shell_computer_item);++i)
        if (item[i]!=shell_computer_item[i]) return FALSE;
    return TRUE;
}

static BOOL shell_pidl_path(PCIDLIST_ABSOLUTE pidl, WCHAR path[MAX_PATH], BOOL *folder)
{
    const BYTE *item = (const BYTE *)pidl;
    WORD count = pidl_word(item);
    if (count == 20 && item[2] == 0x1f) {
        if (!shell_pidl_my_computer(item)) return FALSE;
        item += count;
        count = pidl_word(item);
    }
    if (count != 25 || (item[2] != 0x23 && item[2] != 0x25 && item[2] != 0x29 && item[2] != 0x2f) ||
        !((item[3] >= 'A' && item[3] <= 'Z') || (item[3] >= 'a' && item[3] <= 'z')) ||
        item[4] != ':' || item[5] != '\\' || item[6])
        return FALSE;
    path[0] = item[3];
    if (path[0] >= L'a' && path[0] <= L'z') path[0] -= L'a' - L'A';
    path[1] = L':';
    path[2] = L'\\';
    path[3] = 0;
    UINT length = 3;
    BOOL directory = TRUE;
    UINT remaining = 65536 - (item - (const BYTE *)pidl) - count;
    item += count;

    while (remaining >= sizeof(WORD) && (count = pidl_word(item))) {
        if (count > remaining - sizeof(WORD) || !shell_pidl_component(item, path, &length))
            return FALSE;

        directory = item[2] != 0x32;
        item += count;
        remaining -= count;
        if (pidl_word(item)) {
            if (!directory || length >= MAX_PATH - 1) return FALSE;
            path[length++] = L'\\';
        }
    }
    if (folder) *folder = directory;
    return TRUE;
}

static BOOL read_shell_bytes(HANDLE file, void *data, DWORD count)
{
    DWORD read;
    return ReadFile(file, data, count, &read, NULL) && read == count;
}

static BOOL shell_pe_executable(LPCWSTR path)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;

    BOOL result = FALSE;
    IMAGE_DOS_HEADER dos;
    DWORD signature;
    IMAGE_FILE_HEADER header;
    WORD magic;
    BYTE scratch[1024];

    /* The file provider does not expose seeking. Restrict how much DOS-stub
     * data the synchronous read bridge may traverse just to validate a PE. */
    if (!read_shell_bytes(file, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < (LONG)sizeof(dos) || dos.e_lfanew > 1024 * 1024)
        goto done;
    for (DWORD skip = dos.e_lfanew - sizeof(dos); skip;) {
        DWORD amount = skip < sizeof(scratch) ? skip : sizeof(scratch);
        if (!read_shell_bytes(file, scratch, amount)) goto done;
        skip -= amount;
    }
    result = read_shell_bytes(file, &signature, sizeof(signature)) && signature == IMAGE_NT_SIGNATURE &&
             read_shell_bytes(file, &header, sizeof(header)) &&
             (header.Characteristics & IMAGE_FILE_EXECUTABLE_IMAGE) && !(header.Characteristics & IMAGE_FILE_DLL) &&
             header.SizeOfOptionalHeader >= sizeof(magic) && read_shell_bytes(file, &magic, sizeof(magic)) &&
             (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC || magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC);
done:
    CloseHandle(file);
    return result;
}

static BOOL shell_file_info_metadata(LPCWSTR, SHFILEINFOW *, UINT);

DWORD_PTR WINAPI SHGetFileInfoW(LPCWSTR path, DWORD attributes, SHFILEINFOW *info, UINT size, UINT flags)
{
    WCHAR filename[MAX_PATH];
    UINT length = 0;

    if (!path || !info || size < sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    const UINT metadata_fields=SHGFI_ATTRIBUTES | SHGFI_DISPLAYNAME;
    if ((flags & metadata_fields) && !(flags & ~(metadata_fields | SHGFI_ATTR_SPECIFIED | SHGFI_PIDL)) &&
        (!(flags & SHGFI_ATTR_SPECIFIED) || (flags & SHGFI_ATTRIBUTES)))
        return shell_file_info_metadata(path,info,flags);
    if (flags != SHGFI_ICONLOCATION && flags != (SHGFI_ICONLOCATION | SHGFI_PIDL)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    info->szDisplayName[0] = 0;
    info->szTypeName[0] = 0;
    info->iIcon = 0;
    if (flags & SHGFI_PIDL) {
        if (!shell_pidl_path((PCIDLIST_ABSOLUTE)path, filename, NULL) || !filename[3]) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return 0;
        }
        path = filename;
    }

    while (length < MAX_PATH && path[length]) ++length;
    /* Wine's exefile default icon is "%1": image index zero of the file
     * itself. Do not manufacture an icon for a missing file, an opaque PIDL,
     * a non-PE executable, or an unimplemented file association. */
    if (length >= MAX_PATH || length < 4 || path[length-4] != L'.' ||
        (path[length-3] | 32) != L'e' || (path[length-2] | 32) != L'x' ||
        (path[length-1] | 32) != L'e' || !shell_pe_executable(path))
        return 0;
    for (UINT i = 0; i <= length; ++i) info->szDisplayName[i] = path[i];
    return 1;
}

#define TRACE(...) ((void)0)
#define ICO_ExtractIconExW(path,icons,index,count,cx,cy,ids,flags) extract(path,index,cx,cy,icons,ids,count,flags)
/* Resolve the first open handler only when the file has no icon of its
 * own. Do not introduce eager links from console Shell32 to USER or SHLWAPI. */
static HINSTANCE shell_find_associated_program(LPCWSTR path, LPCWSTR directory, LPWSTR out)
{
    DWORD length = MAX_PATH;
    const WCHAR *extension = NULL;
    HMODULE dll;
    HRESULT (WINAPI *query)(DWORD, DWORD, LPCWSTR, LPCWSTR, LPWSTR, DWORD *);
    for (; *path; path++) {
        if (*path == L'\\' || *path == L'/') extension = NULL;
        if (*path == L'.') extension = path;
    }
    if (!extension || !extension[1]) return NULL;
    if (!(dll = LoadLibraryW(L"shlwapi.dll"))) return NULL;
    query = (void *)GetProcAddress(dll, "AssocQueryStringW");
    /* ASSOCSTR_EXECUTABLE */
    BOOL found = query && query(0, 2, extension, L"open", out, &length) == S_OK;
    FreeLibrary(dll);
    return found ? (HINSTANCE)33 : NULL;
}

static HICON shell_load_fallback_icon(HINSTANCE instance, LPCWSTR name)
{
    HMODULE user = GetModuleHandleW(L"user32.dll");
    HANDLE (WINAPI *load)(HINSTANCE,LPCWSTR,UINT,int,int,UINT);
    if (!user) return NULL;
    load = (void *)GetProcAddress(user, "LoadImageW");
    if (!load) return NULL;
    HICON icon = load(instance, name, IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
    return icon ? icon : load(NULL, MAKEINTRESOURCEW(32512), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
}
#include "wine-extract-icon.inc"
#undef ICO_ExtractIconExW
#undef TRACE

static UINT shell_path_length(const WCHAR *path)
{
    UINT len = 0;
    while (path[len]) ++len;
    return len;
}

#ifdef _WIN64
struct shell_reveal_request {
    const WCHAR *folder;
    const WCHAR (*items)[MAX_PATH];
    DWORD flags;
};

static BOOL shell_direct_child(const WCHAR *folder, const WCHAR *item)
{
    for (; *folder; ++folder, ++item) {
        WCHAR a = *folder, b = *item;
        if (a >= L'A' && a <= L'Z') a += L'a' - L'A';
        if (b >= L'A' && b <= L'Z') b += L'a' - L'A';
        if (a != b) return FALSE;
    }
    if (folder[-1] != L'\\' && *item++ != L'\\') return FALSE;
    if (!*item) return FALSE;
    for (; *item; ++item) if (*item == L'\\') return FALSE;
    return TRUE;
}

/* Like Wine's SHOpenFolderAndSelectItems, resolve the parent and children
 * without consuming the caller's PIDLs. The browser workspace supplies the
 * Explorer surface instead of a guest CLSID_ShellWindows local server. */
HRESULT WINAPI SHOpenFolderAndSelectItems(PCIDLIST_ABSOLUTE pidl, UINT count,
                                         PCUITEMID_CHILD_ARRAY children, DWORD flags)
{
    WCHAR folder[MAX_PATH], one[MAX_PATH];
    BOOL directory;
    if (!pidl || (count && !children) || flags & ~(OFASI_EDIT | OFASI_OPENDESKTOP))
        return E_INVALIDARG;
    if (flags & OFASI_OPENDESKTOP) return E_NOTIMPL;
    if (!shell_pidl_path(pidl, folder, &directory)) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);

    if (!count) {
        UINT end = shell_path_length(folder);
        if (end == 3) return E_INVALIDARG;
        for (UINT i = 0; i <= end; ++i) one[i] = folder[i];
        while (folder[end - 1] != L'\\') --end;
        folder[end == 3 ? end : end - 1] = 0;
        struct shell_reveal_request request = {folder, &one, flags};
        return (HRESULT)GuiRequest(NULL, GUI_SHELL_REVEAL, 1, (unsigned *)&request);
    }
    if (!directory) return E_INVALIDARG;

    HANDLE heap = GetProcessHeap();
    WCHAR (*items)[MAX_PATH] = HeapAlloc(heap, 0, count * sizeof(*items));
    if (!items) return E_OUTOFMEMORY;
    HRESULT result = E_INVALIDARG;
    UINT prefix = shell_path_length(folder);
    for (UINT i = 0; i < count; ++i) {
        const BYTE *child = (const BYTE *)children[i];
        if (!child) goto done;
        WORD size = pidl_word(child);
        if (size >= 15 && (child[2] == 0x30 || child[2] == 0x31 || child[2] == 0x32)) {
            if (pidl_word(child + size)) goto done;
            UINT length = prefix;
            for (UINT j = 0; j < prefix; ++j) items[i][j] = folder[j];
            if (items[i][length - 1] != L'\\') items[i][length++] = L'\\';
            if (length >= MAX_PATH - 1 || !shell_pidl_component(child, items[i], &length)) goto done;
        } else if (!shell_pidl_path((PCIDLIST_ABSOLUTE)child, items[i], NULL) ||
                   !shell_direct_child(folder, items[i])) goto done;
    }

    if (count > 1) flags &= ~OFASI_EDIT;
    struct shell_reveal_request request = {folder, items, flags};
    result = (HRESULT)GuiRequest(NULL, GUI_SHELL_REVEAL, count, (unsigned *)&request);
done:
    HeapFree(heap, 0, items);
    return result;
}

/* Wine shell32/shpolicy.c maps restriction IDs to policy values. The
 * registry is supplied by the guest's opted-in provider, not native Shell. */
DWORD WINAPI SHRestricted(RESTRICTIONS restriction)
{
    return GuiRequest(NULL,GUI_SHELL_RESTRICTED,(DWORD)restriction,NULL);
}
#endif

#include "shell-known-folders.h"
#include "shell-execute.h"
#ifdef _WIN64
#include "shell-localized-name.h"
#endif

/* Shell32 ordinal 102. Guest shell and external classes share the COM
 * class table. Keep COM demand-loaded for non-COM shell clients. */
HRESULT WINAPI SHCoCreateInstance(LPCWSTR text,const CLSID *clsid,IUnknown *outer,REFIID iid,void **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (!clsid && !text) return REGDB_E_CLASSNOTREG;
    HMODULE module=GetModuleHandleW(L"combase.dll");
    if (!module) module=LoadLibraryW(L"combase.dll");
    if (!module) return HRESULT_FROM_WIN32(GetLastError());
    CLSID parsed;
    if (!clsid) {
        HRESULT (WINAPI *parse)(LPCOLESTR,CLSID *)=(void *)GetProcAddress(module,"CLSIDFromString");
        if (!parse) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        HRESULT hr=parse(text,&parsed);
        if (FAILED(hr)) return hr;
        clsid=&parsed;
    }
    HRESULT (WINAPI *create)(REFCLSID,IUnknown *,DWORD,REFIID,void **) =
        (void *)GetProcAddress(module,"CoCreateInstance");
    if (!create) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    return create(clsid,outer,CLSCTX_INPROC_SERVER,iid,out);
}
#include "shell-items.h"
#ifdef _WIN64
#include "shell-move.h"
#include "shell-storage-folder.h"
#endif
#include "shell-pidl-equal.h"
#include "shell-enumeration.h"
#include "shell-fileinfo-metadata.h"
#include "shell-fs-folder.h"
#include "shell-desktop-folder.h"
#include "shell-item-with-parent.h"
#include "shell-csidl.h"
#define TRACE(...) ((void)0)
#include "wine-shell-folder-path.inc"
#undef TRACE
#ifdef _WIN64
#include "shell-path-relation.h"
#include "shell-explorer-role.h"
#include "shell-current-directory.h"
#include "shell-cabinet-state.h"
#include "shell-settings.h"
#include "shell-change-notify.h"

/* Shell ordinal 64 takes a zero-based drive letter. Installed Windows
 * uses GetDriveTypeW on that root, or the empty root for invalid indices.
 * Consult only the configured guest workspace, not the host's drive table. */
int WINAPI DriveType(int drive)
{
    if ((unsigned)drive>25) return DRIVE_NO_ROOT_DIR;
    WCHAR root[]=L"A:\\";
    root[0]+=drive;
    DWORD saved=GetLastError();
    UINT type=GuiRequest(NULL,GUI_SHELL_STAT,3,(unsigned *)root);
    RtlSetLastWin32Error(saved);
    return type<=DRIVE_RAMDISK ? (int)type : DRIVE_UNKNOWN;
}

/* Wine shell32/shlfileop.c implements this by classifying the drive root. */
int WINAPI IsNetDrive(int drive)
{
    return DriveType(drive) == DRIVE_REMOTE;
}

/* Shell ordinal 714. Native Windows recognizes the per-user LocalAppData
 * Temp subtree even for absent leaves, and existing objects with the
 * temporary attribute outside it. TMP/TEMP environment overrides alone do
 * not grant that classification. Supported drive paths remain guest-only. */
BOOL WINAPI PathIsTemporaryW(const WCHAR *path)
{
    if (!path) return FALSE;
    UINT length = 0;
    while (length < MAX_PATH && path[length]) ++length;
    if (length < 3 || length >= MAX_PATH || !shell_absolute_path(path)) return FALSE;

    PWSTR local = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, NULL, &local))) {
        WCHAR root[MAX_PATH];
        UINT n = shell_path_length(local);
        BOOL matches = FALSE;
        if (n + 5 < MAX_PATH) {
            for (UINT i = 0; i < n; ++i) root[i] = local[i];
            if (root[n - 1] != L'\\') root[n++] = L'\\';
            root[n++] = L'T'; root[n++] = L'e'; root[n++] = L'm'; root[n++] = L'p';
            root[n] = 0;
            if (length >= n && (length == n || path[n] == L'\\')) {
                WCHAR prefix[MAX_PATH];
                for (UINT i = 0; i < n; ++i) prefix[i] = path[i];
                prefix[n] = 0;
                matches = shell_case_equal(root, prefix);
            }
        }
        ILFree((PIDLIST_RELATIVE)local);
        if (matches) return TRUE;
    }
    return GuiRequest(NULL, GUI_SHELL_STAT, 2, (unsigned *)path) == 1;
}
#endif

#include "shell-directory.h"
#include "shell-idlist-data.h"

/* Wine shell32/shellole.c's HDROP APIs operate on movable global memory,
 * not host file names or handles. Bound every walk by GlobalSize so a
 * malformed DROPFILES cannot turn the terminator search into an overread. */
void WINAPI DragFinish(HDROP drop)
{
    GlobalFree((HGLOBAL)drop);
}

BOOL WINAPI DragQueryPoint(HDROP drop, POINT *point)
{
    HGLOBAL block=(HGLOBAL)drop;
    if (!point || GlobalSize(block)<sizeof(DROPFILES)) return FALSE;
    const DROPFILES *header=GlobalLock(block);
    if (!header) return FALSE;
    *point=header->pt;
    BOOL client=!header->fNC;
    GlobalUnlock(block);
    return client;
}

struct shell_drop_view {
    HGLOBAL block;
    const BYTE *data;
    SIZE_T size, width, offset;
};

static BOOL shell_drop_open(HGLOBAL block,struct shell_drop_view *view)
{
    SIZE_T size=GlobalSize(block);
    if (size<sizeof(DROPFILES)) return FALSE;
    const DROPFILES *header=GlobalLock(block);
    if (!header) return FALSE;
    SIZE_T width=header->fWide ? sizeof(WCHAR) : 1, offset=header->pFiles;
    if (offset<sizeof(*header) || offset%width || offset>=size) {
        GlobalUnlock(block);
        return FALSE;
    }
    *view=(struct shell_drop_view){block,(const BYTE *)header,size,width,offset};
    return TRUE;
}

/* 1: item; 0: list terminator; -1: malformed/truncated memory. */
static int shell_drop_next(struct shell_drop_view *view,const BYTE **name,SIZE_T *length)
{
    SIZE_T i=view->offset, width=view->width;
    if (view->size-i<width) return -1;
    if (!(width==1 ? view->data[i] : pidl_word(view->data+i))) return 0;
    do {
        i+=width;
        if (view->size-i<width) return -1;
    } while (width==1 ? view->data[i] : pidl_word(view->data+i));
    *name=view->data+view->offset;
    *length=(i-view->offset)/width;
    view->offset=i+width;
    return 1;
}

static UINT drag_query_file(HDROP drop, UINT index, void *buffer, UINT capacity, BOOL wide)
{
    struct shell_drop_view view;
    if (!shell_drop_open((HGLOBAL)drop,&view)) return 0;
    SIZE_T width=view.width, length=0, current_length;
    const BYTE *name=NULL, *current;
    UINT count=0, result=0;
    int next;
    while ((next=shell_drop_next(&view,&current,&current_length))>0) {
        if (count==index) {
            name=current;
            length=current_length;
        }
        if (count==UINT_MAX) goto done;
        ++count;
    }
    if (next<0) goto done;
    if (index==UINT_MAX) {
        result=count;
        goto done;
    }
    if (!name || length>INT_MAX) goto done;

    void *temporary = NULL;
    if ((width != 1) != wide) {
        int source_len = (int)length;
        int need = wide ? MultiByteToWideChar(CP_ACP, 0, (LPCSTR)name, source_len, NULL, 0)
                        : WideCharToMultiByte(CP_ACP, 0, (LPCWCH)name, source_len, NULL, 0, NULL, NULL);
        if (need <= 0) goto done;
        length = need;
        if (buffer && capacity > 1) {
            temporary = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)need * (wide ? sizeof(WCHAR) : 1));
            if (!temporary) goto done;
            int converted = wide
                ? MultiByteToWideChar(CP_ACP, 0, (LPCSTR)name, source_len, temporary, need)
                : WideCharToMultiByte(CP_ACP, 0, (LPCWCH)name, source_len, temporary, need, NULL, NULL);
            if (converted != need) {
                HeapFree(GetProcessHeap(), 0, temporary);
                goto done;
            }
            name = temporary;
        }
    }

    result = (UINT)length;
    if (buffer && capacity) {
        SIZE_T unit = wide ? sizeof(WCHAR) : 1;
        if (result >= capacity) result = capacity - 1;
        SIZE_T bytes = (SIZE_T)result * unit;
        for (SIZE_T i = 0; i < bytes; ++i) ((BYTE *)buffer)[i] = name[i];
        for (SIZE_T i = 0; i < unit; ++i) ((BYTE *)buffer)[bytes + i] = 0;
    }
    if (temporary) HeapFree(GetProcessHeap(), 0, temporary);

done:
    GlobalUnlock(view.block);
    return result;
}

UINT WINAPI DragQueryFileW(HDROP drop, UINT index, LPWSTR path, UINT capacity)
{
    return drag_query_file(drop, index, path, capacity, TRUE);
}

UINT WINAPI DragQueryFileA(HDROP drop, UINT index, LPSTR path, UINT capacity)
{
    return drag_query_file(drop, index, path, capacity, FALSE);
}
#include "shell-data-object.h"
#ifdef _WIN64
#include "shell-item-array.h"
#include "shell-browse.h"
#include "shell-window-properties.h"
#include "shell-recent.h"
/* Wine shell32/assoc.c reads the guest's UserChoice registry values.
 * Build its two bounded subkey names without pulling in a CRT formatter. */
static const GUID shell_association_registration={0x4e530b0a,0xe611,0x4c77,{0xa3,0xac,0x90,0x31,0xd0,0x22,0x28,0x1b}};
static BOOL shell_association_path(WCHAR *path,ASSOCIATIONTYPE type,LPCWSTR query)
{
    const WCHAR *prefix=type==AT_URLPROTOCOL ? L"UrlAssociations\\" :
                        type==AT_MIMETYPE ? L"MIMEAssociations\\" : NULL;
    const WCHAR suffix[]=L"\\UserChoice";
    if (!prefix || !*query) return FALSE;
    const WCHAR *parts[]={prefix,query,suffix};
    unsigned n=0;
    for (unsigned i=0;i<3;i++) for (const WCHAR *p=parts[i];*p;p++) {
        if (n>=MAX_PATH-1) return FALSE;
        path[n++]=*p;
    }
    path[n]=0;
    return TRUE;
}
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-association-registration.inc"
#undef TRACE
#undef WARN
#undef FIXME
#ifdef EXECUTE_STORAGE_RECENT_DIAGNOSTIC
#include "../shell-associations/storage-recent.h"
#endif
#endif
