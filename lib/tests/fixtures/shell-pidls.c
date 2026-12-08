#include <windows.h>
#include <shlobj.h>

#ifdef BUILD_TASK_ALLOCATOR
/* Guest PE allocator with its own storage: passing its result to HeapFree
 * cannot correctly free it, so exercise both forms of allocator dispatch. */
static unsigned char storage[520];
static BOOL allocated;
static unsigned releases;

__declspec(dllexport) void * WINAPI CoTaskMemAlloc(SIZE_T bytes)
{
    if (allocated || bytes > sizeof(storage)) return NULL;
    allocated = TRUE;
    return storage;
}

__declspec(dllexport) void WINAPI CoTaskMemFree(void *ptr)
{
    if (ptr == storage && allocated) {
        allocated = FALSE;
        ++releases;
    }
}

__declspec(dllexport) unsigned WINAPI fixtureReleases(void)
{
    return releases;
}

#else
__declspec(dllimport) void WINAPI SHFree(void *);

typedef void *(WINAPI *alloc_fn)(SIZE_T);
typedef void (WINAPI *free_fn)(void *);
typedef unsigned (WINAPI *releases_fn)(void);

void start(void)
{
    /* Opaque payload and odd cb values prove there is no filesystem/type
     * interpretation, alignment assumption, or accidental overwrite. */
    static BYTE original[] = {3,0,0x91, 5,0,0xf2,0x11,0x22, 0,0,0xde};
    static BYTE empty[] = {0,0,0xad};
    static BYTE malformed[] = {3,0,0xcc,1,0,0xab,0,0};
    PCUIDLIST_RELATIVE src = (PCUIDLIST_RELATIVE)original;
    PIDLIST_RELATIVE clone;

#ifdef USE_TASK_ALLOCATOR
    HMODULE combase = LoadLibraryW(L"combase.dll");
    if (!combase) ExitProcess(1);
    alloc_fn alloc = (alloc_fn)GetProcAddress(combase, "CoTaskMemAlloc");
    free_fn release = (free_fn)GetProcAddress(combase, "CoTaskMemFree");
    releases_fn releases = (releases_fn)GetProcAddress(combase, "fixtureReleases");
    if (!alloc || !release || !releases) ExitProcess(2);
#endif

    /* Static imports are ordinal-only. Check their named aliases
     * separately, so the fixture catches both kinds of binding regression. */
    HMODULE shell = GetModuleHandleW(L"shell32.dll");
    if (!shell || GetProcAddress(shell,"ILFindLastID") != (FARPROC)ILFindLastID ||
        GetProcAddress(shell,"ILRemoveLastID") != (FARPROC)ILRemoveLastID ||
        GetProcAddress(shell,"ILClone") != (FARPROC)ILClone ||
        GetProcAddress(shell,"ILCloneFirst") != (FARPROC)ILCloneFirst ||
        GetProcAddress(shell,"ILCombine") != (FARPROC)ILCombine ||
        GetProcAddress(shell,"ILGetSize") != (FARPROC)ILGetSize ||
        GetProcAddress(shell,"ILGetNext") != (FARPROC)ILGetNext ||
        GetProcAddress(shell,"ILFree") != (FARPROC)ILFree ||
        GetProcAddress(shell,"SHFree") != (FARPROC)SHFree ||
        GetProcAddress(shell,MAKEINTRESOURCEA(195)) != (FARPROC)SHFree) ExitProcess(3);

    if (GetProcAddress(shell, MAKEINTRESOURCEA(156))) ExitProcess(13);

    if (ILFindLastID(NULL) || ILRemoveLastID(NULL) || ILClone(NULL) ||
        ILFindLastID((PCUIDLIST_RELATIVE)empty) != (PUITEMID_CHILD)empty ||
        ILRemoveLastID((PUIDLIST_RELATIVE)empty) || empty[2] != 0xad ||
        ILFindLastID((PCUIDLIST_RELATIVE)malformed) ||
        ILRemoveLastID((PUIDLIST_RELATIVE)malformed) ||
        ILClone((PCUIDLIST_RELATIVE)malformed) ||
        malformed[0] != 3 || malformed[3] != 1 || malformed[5] != 0xab) ExitProcess(4);
    ILFree(NULL);

    clone = ILClone(src);
    if (!clone || clone == src) ExitProcess(5);
    BYTE *copy = (BYTE *)clone;
    for (unsigned i = 0; i < 10; ++i)
        if (copy[i] != original[i]) ExitProcess(6);
    if (ILFindLastID(clone) != (PUITEMID_CHILD)(copy+3) ||
        !ILRemoveLastID(clone) || copy[0] != 3 || copy[3] || copy[4] ||
        copy[5] != 0xf2 || original[3] != 5 ||
        ILFindLastID(clone) != (PUITEMID_CHILD)clone ||
        !ILRemoveLastID(clone) || copy[0] || copy[1] ||
        copy[2] != 0x91 || ILRemoveLastID(clone)) ExitProcess(7);
#ifdef USE_TASK_ALLOCATOR
    release(clone); /* Shell-allocated memory leaves via COM. */
    if (releases() != 1) ExitProcess(8);
    clone = alloc(sizeof(WORD));
    if (!clone) ExitProcess(9);
    ILFree(clone); /* COM-allocated memory leaves via the Shell. */
    if (releases() != 2) ExitProcess(10);
#else
    ILFree(clone);
#endif
    clone = ILClone((PCUIDLIST_RELATIVE)empty);
    if (!clone || clone == (PIDLIST_RELATIVE)empty || ((BYTE *)clone)[0] || ((BYTE *)clone)[1])
        ExitProcess(11);
    ILFree(clone);
#ifdef USE_TASK_ALLOCATOR
    if (releases() != 3) ExitProcess(12);
#endif
    PUIDLIST_RELATIVE second = ILGetNext(src);
    PUIDLIST_RELATIVE tail = ILGetNext(second);
    if ((BYTE *)second != original + 3 || (BYTE *)tail != original + 8 ||
        ILGetNext(tail) || ILGetNext(NULL) || ILGetNext((PCUIDLIST_RELATIVE)(malformed + 3)) ||
        ILGetSize(src) != 10 || ILGetSize(second) != 7 || ILGetSize(tail) != 2 ||
        ILGetSize(NULL) || ILGetSize((PCUIDLIST_RELATIVE)malformed) ||
        ILCloneFirst((PCUIDLIST_RELATIVE)(malformed + 3)) || ILCloneFirst(NULL) ||
        ILCombine(NULL,NULL) || ILCombine((PCIDLIST_ABSOLUTE)original, (PCUIDLIST_RELATIVE)malformed))
        ExitProcess(14);
    clone = (PUIDLIST_RELATIVE)ILCloneFirst(src);
    copy = (BYTE *)clone;
    if (!copy || copy == original || ILGetSize(clone) != 5 || copy[2] != 0x91 ||
        copy[3] || copy[4] || original[3] != 5) ExitProcess(15);
    ILFree(clone);
    clone = (PUIDLIST_RELATIVE)ILCloneFirst((PCUIDLIST_RELATIVE)empty);
    if (!clone || ILGetSize(clone) != 2 || (BYTE *)clone == empty) ExitProcess(16);
    ILFree(clone);
    clone = (PUIDLIST_RELATIVE)ILCombine((PCIDLIST_ABSOLUTE)original, second);
    static const BYTE joined[] = {3,0,0x91, 5,0,0xf2,0x11,0x22, 5,0,0xf2,0x11,0x22, 0,0};
    copy = (BYTE *)clone;
    if (!copy || ILGetSize(clone) != sizeof(joined)) ExitProcess(17);
    for (unsigned i = 0; i < sizeof(joined); ++i)
        if (copy[i] != joined[i]) ExitProcess(18);
    ILFree(clone);
    clone = (PUIDLIST_RELATIVE)ILCombine(NULL, src);
    if (!clone || clone == src || ILGetSize(clone) != 10) ExitProcess(19);
    ILFree(clone);
    clone = (PUIDLIST_RELATIVE)ILCombine((PCIDLIST_ABSOLUTE)empty, second);
    if (!clone || clone == second || ILGetSize(clone) != 7) ExitProcess(20);
    ILFree(clone);
    SetLastError(0x1357);
    SHFree(NULL);
    if (GetLastError()!=0x1357) ExitProcess(21);
#ifdef USE_TASK_ALLOCATOR
    if (releases()!=8) ExitProcess(22);
    BYTE *payload=alloc(37);
    if (!payload || alloc(1)) ExitProcess(23);
    payload[0]=1; payload[1]=0;
    SHFree(payload); /* Ordinary task memory, not a valid PIDL. */
    if (releases()!=9 || alloc(37)!=payload) ExitProcess(24);
    SHFree(payload);
    if (releases()!=10) ExitProcess(25);
#else
    HANDLE heap=GetProcessHeap();
    BYTE *payload=HeapAlloc(heap,0,37),*guard=HeapAlloc(heap,0,27);
    if (!payload || !guard) ExitProcess(23);
    payload[0]=1; payload[1]=0; guard[0]=0x79;
    if (HeapSize(heap,0,payload)<37) ExitProcess(24);
    SHFree(payload); /* The compact guest's real process allocator. */
    if (HeapSize(heap,0,payload)!=(SIZE_T)-1 || guard[0]!=0x79 ||
        HeapSize(heap,0,guard)<27 || !HeapFree(heap,0,guard)) ExitProcess(25);
#endif
    ExitProcess(42);
}
#endif
