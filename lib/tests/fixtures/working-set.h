/* Exercise both the native SIZE_T and the four-byte WoW64 output slots. */
static void check_working_set(void)
{
    HANDLE self=GetCurrentProcess(),query;
    const DWORD soft=QUOTA_LIMITS_HARDWS_MIN_DISABLE|QUOTA_LIMITS_HARDWS_MAX_DISABLE;
    struct { SIZE_T low,high; DWORD guard; } bounds={0,0,0x12345678};
    DWORD flags=~0u;
    if (!GetProcessWorkingSetSizeEx(self,&bounds.low,&bounds.high,&flags) ||
        !bounds.low || bounds.high<bounds.low || flags!=soft || bounds.guard!=0x12345678)
        ExitProcess(211);
    if (!DuplicateHandle(self,self,self,&query,PROCESS_QUERY_LIMITED_INFORMATION,FALSE,0) ||
        SetProcessWorkingSetSize(query,-1,-1) || GetLastError()!=ERROR_ACCESS_DENIED)
        ExitProcess(212);
    if (SetProcessWorkingSetSize(NULL,-1,-1) || GetLastError()!=ERROR_INVALID_HANDLE ||
        SetProcessWorkingSetSize(self,0,0) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetProcessWorkingSetSize(self,0x200000,0x100000) || GetLastError()!=ERROR_INVALID_PARAMETER ||
        SetProcessWorkingSetSizeEx(self,-1,-1,3) || GetLastError()!=ERROR_INVALID_PARAMETER)
        ExitProcess(213);
    if (!SetProcessWorkingSetSizeEx(self,0x100b00,0x300700,soft) ||
        !SetProcessWorkingSetSize(self,-1,-1) ||
        !GetProcessWorkingSetSize(query,&bounds.low,&bounds.high) ||
        bounds.low!=0x100000 || bounds.high!=0x300000 || bounds.guard!=0x12345678 ||
        !CloseHandle(query)) ExitProcess(214);
}
