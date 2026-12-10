#include "../../process/cwd-layout.h"

struct guest_current_directory {
    USHORT length, capacity;
    WCHAR *path;
    HANDLE handle;
};
__declspec(dllimport) void *WINAPI RtlGetCurrentPeb(void);
__declspec(dllimport) LONG WINAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION *);
__declspec(dllimport) LONG WINAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *);

static struct guest_current_directory *lock_current_directory(RTL_CRITICAL_SECTION **lock)
{
    BYTE *peb=RtlGetCurrentPeb();
    BYTE *params=*(BYTE **)(peb+GUEST_PEB_PROCESS_PARAMETERS);
    RTL_CRITICAL_SECTION *section=*(RTL_CRITICAL_SECTION **)(peb+GUEST_PEB_FAST_LOCK);
    if (!params || !section || RtlEnterCriticalSection(section)) return NULL;
    struct guest_current_directory *dir=(void *)(params+GUEST_PARAMETERS_CURRENT_DIRECTORY);
    if (!dir->path || (dir->length & 1) || dir->length>=dir->capacity ||
        dir->capacity>GUEST_CWD_CAPACITY*sizeof(WCHAR)) {
        RtlLeaveCriticalSection(section);
        return NULL;
    }
    *lock=section;
    return dir;
}

static DWORD get_current_directory(DWORD capacity,WCHAR *output)
{
    RTL_CRITICAL_SECTION *lock;
    struct guest_current_directory *dir=lock_current_directory(&lock);
    if (!dir) return 0;
    DWORD length=dir->length/sizeof(WCHAR);
    /* Windows exposes a drive root with the slash and otherwise omits it. */
    if (length>3 && dir->path[length-1]==L'\\') --length;
    if (capacity>length && output) {
        for (DWORD i=0;i<length;++i) output[i]=dir->path[i];
        output[length]=0;
    } else ++length;
    RtlLeaveCriticalSection(lock);
    return length;
}

static inline DWORD store_guest_directory(WCHAR path[GUEST_CWD_CAPACITY],UINT length)
{
    if (path[length-1]!=L'\\') {
        if (length+1>=GUEST_CWD_CAPACITY) return ERROR_FILENAME_EXCED_RANGE;
        path[length++]=L'\\';
    }
    path[length]=0;
    RTL_CRITICAL_SECTION *lock;
    struct guest_current_directory *dir=lock_current_directory(&lock);
    if (!dir) return ERROR_ACCESS_DENIED;
    /* The workspace's directory metadata capability supplies no native handle. */
    if (dir->handle || (length+1)*sizeof(WCHAR)>dir->capacity) {
        RtlLeaveCriticalSection(lock);
        return ERROR_ACCESS_DENIED;
    }
    for (UINT i=0;i<=length;++i) dir->path[i]=path[i];
    dir->length=length*sizeof(WCHAR);
    RtlLeaveCriticalSection(lock);
    return ERROR_SUCCESS;
}
