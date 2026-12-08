#include "current-directory.h"

static BOOL shell_dir_slash(WCHAR c) { return c==L'\\' || c==L'/'; }
static BOOL shell_dir_drive(WCHAR c)
{
    return (c>=L'A' && c<=L'Z') || (c>=L'a' && c<=L'z');
}

/* Normalize the same supported guest drive paths as the browser resolver.
 * Don't pretend to implement UNC, DOS device paths or drive-relative state. */
static BOOL shell_resolve_directory(LPCWSTR input,WCHAR out[GUEST_CWD_CAPACITY],UINT *length)
{
    UINT n=0;
    while (n<GUEST_CWD_CAPACITY && input[n]) ++n;
    if (!n || n>=GUEST_CWD_CAPACITY) return FALSE;
    BOOL full=n>=3 && shell_dir_drive(input[0]) && input[1]==L':' && shell_dir_slash(input[2]);
    UINT i=0, used=0;
    if (full) {
        out[0]=input[0]>=L'a' ? input[0]-L'a'+L'A' : input[0];
        out[1]=L':';out[2]=L'\\';used=3;i=3;
    } else {
        used=get_current_directory(GUEST_CWD_CAPACITY,out);
        if (used<3 || used>=GUEST_CWD_CAPACITY || !shell_dir_drive(out[0]) ||
            out[1]!=L':' || out[2]!=L'\\') return FALSE;
        if (shell_dir_slash(input[0])) {
            if (n>1 && shell_dir_slash(input[1])) return FALSE;
            used=3;i=1;
        }
    }
    while (i<n) {
        UINT start=i;
        while (i<n && !shell_dir_slash(input[i])) {
            WCHAR c=input[i++];
            if (c<32 || c==L':' || c==L'*' || c==L'?' || c==L'"' ||
                c==L'<' || c==L'>' || c==L'|') return FALSE;
        }
        UINT part=i-start;
        if (part==2 && input[start]==L'.' && input[start+1]==L'.') {
            if (used>3) {
                while (used>3 && out[used-1]!=L'\\') --used;
                if (used>3) --used;
            }
        } else if (part && !(part==1 && input[start]==L'.')) {
            if (input[i-1]==L'.' || input[i-1]==L' ' ||
                used+(used>3)+part+1>=GUEST_CWD_CAPACITY) return FALSE;
            if (used>3) out[used++]=L'\\';
            for (UINT j=start;j<i;++j) out[used++]=input[j];
        }
        while (i<n && shell_dir_slash(input[i])) ++i;
    }
    out[used]=0;
    *length=used;
    return TRUE;
}

/* Native Shell32 returns a Win32 error code, not BOOL or HRESULT. The
 * supported paths change only the guest PEB after workspace verification. */
DWORD WINAPI SheChangeDirExW(LPCWSTR input)
{
    if (!input) return ERROR_ACCESS_DENIED;
    if (!*input) return ERROR_SUCCESS;
    WCHAR path[GUEST_CWD_CAPACITY];
    UINT length;
    if (!shell_resolve_directory(input,path,&length)) return ERROR_ACCESS_DENIED;
    if (GuiRequest(NULL,GUI_SHELL_STAT,0,(unsigned *)path)) return ERROR_ACCESS_DENIED;
    if (path[length-1]!=L'\\') path[length++]=L'\\';
    path[length]=0;
    RTL_CRITICAL_SECTION *lock;
    struct guest_current_directory *dir=lock_current_directory(&lock);
    if (!dir) return ERROR_ACCESS_DENIED;
    /* CurrentDirectory.Handle is zero for our guest, and native directory
     * handles aren't representable by the workspace's metadata capability. */
    if (dir->handle || (length+1)*sizeof(WCHAR)>dir->capacity) {
        RtlLeaveCriticalSection(lock);
        return ERROR_ACCESS_DENIED;
    }
    for (UINT i=0;i<=length;++i) dir->path[i]=path[i];
    dir->length=length*sizeof(WCHAR);
    RtlLeaveCriticalSection(lock);
    return ERROR_SUCCESS;
}
