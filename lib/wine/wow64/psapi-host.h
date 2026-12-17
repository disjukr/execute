/* SPDX-License-Identifier: MIT
 * The native module list belongs to wow64host. Use the PE32 loader's
 * registry for local module handles, names, image spans and entry points. */
#define PSAPI_VERSION 2
#include <psapi.h>

static BOOL psapi_local(HANDLE process)
{
    if (process==GetCurrentProcess()) return TRUE;
    DWORD id=GetProcessId(process);
    if (!id) return FALSE;
    if (id==GetCurrentProcessId()) return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
static BOOL psapi_modules(UINT *a,DWORD filter)
{
    if (filter&~LIST_MODULES_ALL) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!a[3] || (!a[1] && a[2])) { SetLastError(ERROR_NOACCESS); return FALSE; }
    if (!psapi_local(LongToHandle(a[0]))) return FALSE;
    /* EnumProcessModulesEx ignores the module-width filter under WOW64. */
    *(DWORD *)P(3)=Wow64Module(WOW_MODULE_ENUM,0,a[1],a[2]);
    return TRUE;
}
S(K32EnumProcessModules) { return psapi_modules(a,0); }
S(K32EnumProcessModulesEx) { return psapi_modules(a,a[4]); }
S(K32EnumProcesses) { return K32EnumProcesses(P(0),a[1],P(2)); }
S(K32GetModuleInformation) {
    if (!a[2] || a[3]<3*sizeof(DWORD)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    if (!psapi_local(LongToHandle(a[0]))) return FALSE;
    if (Wow64Module(WOW_MODULE_INFO,a[1],a[2],a[3])) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
static DWORD psapi_name(UINT *a,BOOL base,BOOL ansi)
{
    if (!a[2] || !a[3]) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (!psapi_local(LongToHandle(a[0]))) return 0;
    DWORD op=base ? WOW_MODULE_BASENAME : WOW_MODULE_PATH;
    if (!ansi) {
        DWORD length=Wow64Module(op,a[1],a[2],a[3]);
        if (!length) SetLastError(ERROR_INVALID_HANDLE);
        return length;
    }
    DWORD capacity=32768;
    WCHAR *wide=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*wide));
    if (!wide) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    DWORD n=Wow64Module(op,a[1],ptr32(wide),capacity),result=0;
    if (!n) SetLastError(ERROR_INVALID_HANDLE);
    else if (n>=capacity) SetLastError(ERROR_INSUFFICIENT_BUFFER);
    else {
        int len=WideCharToMultiByte(CP_ACP,0,wide,n,NULL,0,NULL,NULL);
        if (len>0 && (DWORD)len<a[3])
            result=WideCharToMultiByte(CP_ACP,0,wide,n+1,P(2),len+1,NULL,NULL) ? len : 0;
        else if (len>0) {
            char *tmp=HeapAlloc(GetProcessHeap(),0,len);
            if (!tmp) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            else {
                if (WideCharToMultiByte(CP_ACP,0,wide,n,tmp,len,NULL,NULL)) {
                    result=a[3];
                    for (DWORD i=0;i<result;i++) ((char *)P(2))[i]=tmp[i];
                    if (!base) ((char *)P(2))[result-1]=0;
                }
                HeapFree(GetProcessHeap(),0,tmp);
            }
        }
    }
    DWORD error=GetLastError();
    HeapFree(GetProcessHeap(),0,wide);
    SetLastError(error);
    return result;
}
S(K32GetModuleBaseNameA) { return psapi_name(a,TRUE,TRUE); }
S(K32GetModuleBaseNameW) { return psapi_name(a,TRUE,FALSE); }
S(K32GetModuleFileNameExA) { return psapi_name(a,FALSE,TRUE); }
S(K32GetModuleFileNameExW) { return psapi_name(a,FALSE,FALSE); }
S(K32GetProcessMemoryInfo) {
    PROCESS_MEMORY_COUNTERS_EX native;
    DWORD size=a[2]>=44 ? 44 : 40;
    DWORD *out=P(1);
    if (!out || a[2]<size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    if (!K32GetProcessMemoryInfo(LongToHandle(a[0]),(void *)&native,sizeof(native))) return FALSE;
    out[0]=size;
    out[1]=native.PageFaultCount;
    out[2]=native.PeakWorkingSetSize;
    out[3]=native.WorkingSetSize;
    out[4]=native.QuotaPeakPagedPoolUsage;
    out[5]=native.QuotaPagedPoolUsage;
    out[6]=native.QuotaPeakNonPagedPoolUsage;
    out[7]=native.QuotaNonPagedPoolUsage;
    out[8]=native.PagefileUsage;
    out[9]=native.PeakPagefileUsage;
    if (size==44) out[10]=native.PrivateUsage;
    return TRUE;
}
