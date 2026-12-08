#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

/* Use the same IPersistIDList -> PIDL -> icon-location chain as FrameworkUdk.
 * This provider returns borrowed fixture storage; production allocations stay
 * owned by the original COM allocator. */
__declspec(dllimport) HRESULT WINAPI SHGetIDListFromObject(IUnknown *, PIDLIST_ABSOLUTE *);

static BYTE items[128];
static unsigned references, queries, persistent;
static HRESULT provider_result;
static WCHAR target[] = L"C:\\Tools\\테스트.ExE";

static BOOL equal_wide(LPCWSTR a, LPCWSTR b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static ULONG WINAPI addref(IPersistIDList *self) { return ++references; }
static ULONG WINAPI release(IPersistIDList *self) { return --references; }
static HRESULT WINAPI query(IPersistIDList *self, REFIID iid, void **out)
{
    ++queries;
    *out = NULL;
    if (!persistent || iid->Data1 != 0x1079acfc || iid->Data2 != 0x29bd) return E_NOINTERFACE;
    addref(self);
    *out = self;
    return S_OK;
}
static HRESULT WINAPI get_id_list(IPersistIDList *self, PIDLIST_ABSOLUTE *out)
{
    *out = (PIDLIST_ABSOLUTE)items;
    return provider_result;
}

static void make_pidl(void)
{
    BYTE *root = items, *drive = root + 20, *folder = drive + 25, *file = folder + 20;
    const BYTE my_computer[] = {0xe0,0x4f,0xd0,0x20,0xea,0x3a,0x69,0x10,0xa2,0xd8,0x08,0x00,0x2b,0x30,0x30,0x9d};
    root[0] = 20; root[2] = 0x1f;
    for (unsigned i = 0; i < sizeof(my_computer); ++i) root[4+i] = my_computer[i];
    drive[0] = 25; drive[2] = 0x23; drive[3] = 'C'; drive[4] = ':'; drive[5] = '\\';
    folder[0] = 20; folder[2] = 0x31;
    for (unsigned i = 0; i < 5; ++i) folder[14+i] = "Tools"[i];

    /* Deliberately put a different ANSI filename in the cache. */
    const WCHAR leaf[] = L"테스트.ExE";
    const unsigned extension = 16;
    const unsigned count = extension + 20 + sizeof(leaf) + 2;
    file[0] = count; file[2] = 0x32; file[14] = 'x';
    file[extension] = count - extension;
    for (unsigned i = 0; i < ARRAYSIZE(leaf); ++i) {
        file[extension + 20 + 2*i] = leaf[i] & 255;
        file[extension + 21 + 2*i] = leaf[i] >> 8;
    }
    file[count-2] = extension;
}

void start(void)
{
    static IPersistIDListVtbl vtable = {.QueryInterface = query, .AddRef = addref, .Release = release, .GetIDList = get_id_list};
    IPersistIDList provider = {&vtable};
    PIDLIST_ABSOLUTE pidl = NULL;
    SHFILEINFOW info;

    make_pidl();
    persistent = 1;
    references = 1;
    if (SHGetIDListFromObject((IUnknown *)&provider, &pidl) != S_OK ||
        pidl != (PIDLIST_ABSOLUTE)items || references != 1 || queries != 1)
        ExitProcess(1);
    if (!SHGetFileInfoW((LPCWSTR)pidl, 0, &info, sizeof(info), SHGFI_ICONLOCATION | SHGFI_PIDL) ||
        !equal_wide(info.szDisplayName, target) || info.iIcon != 0)
        ExitProcess(2);
    if (SHGetFileInfoW(target, 0, &info, sizeof(info) - 1, SHGFI_ICONLOCATION) ||
        GetLastError() != ERROR_INVALID_PARAMETER)
        ExitProcess(3);
    if (SHGetFileInfoW(target, 0, &info, sizeof(info), SHGFI_ICON) ||
        GetLastError() != ERROR_NOT_SUPPORTED)
        ExitProcess(4);
    if (SHGetFileInfoW(L"C:\\Tools\\missing.exe", 0, &info, sizeof(info), SHGFI_ICONLOCATION))
        ExitProcess(5);
    if (SHGetFileInfoW(L"C:\\Tools\\not-pe.exe", 0, &info, sizeof(info), SHGFI_ICONLOCATION))
        ExitProcess(6);
    items[2] = 0x70; /* Opaque/non-filesystem PIDL, not a pathname. */
    if (SHGetFileInfoW((LPCWSTR)pidl, 0, &info, sizeof(info), SHGFI_ICONLOCATION | SHGFI_PIDL) ||
        GetLastError() != ERROR_NOT_SUPPORTED)
        ExitProcess(7);
    provider_result = E_ACCESSDENIED;
    if (SHGetIDListFromObject((IUnknown *)&provider, &pidl) != E_ACCESSDENIED || pidl || references != 1)
        ExitProcess(9);
    persistent = 0;
    if (SHGetIDListFromObject((IUnknown *)&provider, &pidl) != E_NOINTERFACE || pidl || references != 1)
        ExitProcess(8);
    ExitProcess(42);
}
