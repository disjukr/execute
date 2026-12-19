static void check_process_dep(void)
{
    HMODULE kernel=GetModuleHandleW(L"kernel32.dll");
    DEP_SYSTEM_POLICY_TYPE (WINAPI *system_policy)(void)=(void *)GetProcAddress(kernel,"GetSystemDEPPolicy");
    BOOL (WINAPI *policy)(HANDLE,DWORD *,BOOL *)=(void *)GetProcAddress(kernel,"GetProcessDEPPolicy");
    BOOL (WINAPI *mitigation)(HANDLE,PROCESS_MITIGATION_POLICY,void *,SIZE_T)=
        (void *)GetProcAddress(kernel,"GetProcessMitigationPolicy");
    LONG (WINAPI *query)(HANDLE,ULONG,void *,ULONG,ULONG *)=
        (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationProcess");
    HANDLE self=GetCurrentProcess();
    DWORD flags=0,raw=0,size=0;
    BOOL permanent=FALSE;
    PROCESS_MITIGATION_DEP_POLICY dep;
    if (!system_policy || system_policy()!=DEPPolicyOptIn) ExitProcess(209);
    if (!query || query(self,34,&raw,sizeof(raw),&size) || size!=4 ||
        raw!=(1|4|8) || query(self,34,&raw,3,NULL)!=(LONG)0xc0000004) ExitProcess(210);
    if (!policy || !policy(self,&flags,&permanent) || !permanent ||
        flags!=(PROCESS_DEP_ENABLE|PROCESS_DEP_DISABLE_ATL_THUNK_EMULATION)) ExitProcess(211);
    if (!mitigation || !mitigation(self,ProcessDEPPolicy,&dep,sizeof(dep)) ||
        dep.Flags!=flags || !dep.Permanent) ExitProcess(212);
    ULONG64 mask[2]={0,1};
    if (!mitigation(self,ProcessMitigationOptionsMask,mask,sizeof(mask[0])) || mask[1]!=1 ||
        mask[0]!=PROCESS_CREATION_MITIGATION_POLICY_DEP_ENABLE ||
        !mitigation(self,ProcessMitigationOptionsMask,mask,sizeof(mask)) || mask[1] ||
        mitigation(self,ProcessMitigationOptionsMask,mask,4) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(214);
    BOOL (WINAPI *set)(DWORD)=(void *)GetProcAddress(kernel,"SetProcessDEPPolicy");
    if (!set || set(flags) || GetLastError()!=(sizeof(void *)==4 ? ERROR_ACCESS_DENIED : ERROR_NOT_SUPPORTED))
        ExitProcess(213);
}
