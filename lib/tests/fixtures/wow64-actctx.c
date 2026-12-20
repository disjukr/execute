#include <windows.h>

void start(void)
{
    ACTCTXW spec={.cbSize=sizeof(spec),.dwFlags=ACTCTX_FLAG_HMODULE_VALID|ACTCTX_FLAG_RESOURCE_NAME_VALID,
                  .hModule=GetModuleHandleW(NULL),.lpResourceName=MAKEINTRESOURCEW(1)};
    ACTCTXA ansi={.cbSize=sizeof(ansi),.dwFlags=spec.dwFlags|ACTCTX_FLAG_APPLICATION_NAME_VALID,
                  .hModule=spec.hModule,.lpResourceName=MAKEINTRESOURCEA(1),.lpApplicationName="sample.exe"};
    HANDLE context=CreateActCtxA(&ansi);
    if (context==INVALID_HANDLE_VALUE) ExitProcess(22);
    ReleaseActCtx(context);
    ansi.cbSize=FIELD_OFFSET(ACTCTXA,hModule);
    if (CreateActCtxA(&ansi)!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_INVALID_PARAMETER) ExitProcess(23);
    context=CreateActCtxW(&spec);
    if (context==INVALID_HANDLE_VALUE) ExitProcess(11);
    struct { ULONG_PTR cookie; DWORD sentinel; } stack={0,41};
    SetLastError(5555);
    if (!DeactivateActCtx(0,0) || GetLastError()!=5555) ExitProcess(20);
    if (!ActivateActCtx(context,&stack.cookie) || !stack.cookie || stack.sentinel!=41) ExitProcess(12);
    if (!DeactivateActCtx(DEACTIVATE_ACTCTX_FLAG_FORCE_EARLY_DEACTIVATION,0)) ExitProcess(21);
    HANDLE active;
    if (!GetCurrentActCtx(&active) || active!=context) ExitProcess(13);
    ReleaseActCtx(active);
    struct { HANDLE handle; DWORD flags,guard; } basic={NULL,1,42};
    struct { SIZE_T size; DWORD guard; } length={0,43};
    if (!QueryActCtxW(QUERY_ACTCTX_FLAG_USE_ACTIVE_ACTCTX,NULL,NULL,ActivationContextBasicInformation,
                    &basic,8,&length.size) || length.size!=8 || length.guard!=43 ||
        basic.handle!=context || basic.flags || basic.guard!=42) ExitProcess(14);
    ReleaseActCtx(basic.handle);
    union {
        ACTIVATION_CONTEXT_DETAILED_INFORMATION details;
        ACTIVATION_CONTEXT_ASSEMBLY_DETAILED_INFORMATION assembly;
        ASSEMBLY_FILE_DETAILED_INFORMATION file;
        BYTE data[2048];
    } out;
    if (QueryActCtxW(0,context,NULL,ActivationContextDetailedInformation,NULL,0,&length.size) ||
        GetLastError()!=ERROR_INSUFFICIENT_BUFFER || length.size<sizeof(out.details) ||
        length.size>=sizeof(out)) ExitProcess(15);
    DWORD limit=length.size;
    out.data[limit]=73;
    if (!QueryActCtxW(0,context,NULL,ActivationContextDetailedInformation,&out,limit,&length.size) ||
        length.size!=limit || out.data[limit]!=73 || out.details.ulAssemblyCount!=1 ||
        !out.details.lpAppDirPath || !*out.details.lpAppDirPath ||
        out.details.lpAppDirPath[out.details.ulAppDirPathChars]) ExitProcess(16);
    DWORD first=1;
    if (!QueryActCtxW(0,context,&first,AssemblyDetailedInformationInActivationContext,
                      &out,sizeof(out),&length.size) ||
        (void *)out.assembly.lpAssemblyEncodedAssemblyIdentity!=&out.assembly+1 ||
        !*out.assembly.lpAssemblyEncodedAssemblyIdentity) ExitProcess(17);
    DWORD file[2]={0,0};
    if (!QueryActCtxW(0,context,file,FileInformationInAssemblyOfAssemblyInActivationContext,
                      &out,sizeof(out),&length.size) || length.size || length.guard!=43 ||
        lstrcmpW(out.file.lpFileName,L"attached.dll")) ExitProcess(18);
    if (!DeactivateActCtx(0,stack.cookie)) ExitProcess(19);
    ReleaseActCtx(context);
    ExitProcess(42);
}
