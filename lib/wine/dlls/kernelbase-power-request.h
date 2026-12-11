/* Wine's kernel32 power request functions are stubs. Keep the actual
 * request state in typed objects on the guest Wine server. */

HANDLE WINAPI PowerCreateRequest(PREASON_CONTEXT context)
{
    if (!context || context->Version!=POWER_REQUEST_CONTEXT_VERSION) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    struct {
        const WCHAR *reason;
        const WCHAR *const *substitutions;
        DWORD resource,count,flags;
        HANDLE handle;
    } request={0};
    request.flags=context->Flags;
    WCHAR *module_path=NULL;
    if (request.flags==POWER_REQUEST_CONTEXT_SIMPLE_STRING) {
        request.reason=context->Reason.SimpleReasonString;
        if (!request.reason || !*request.reason) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return INVALID_HANDLE_VALUE;
        }
    } else if (request.flags==POWER_REQUEST_CONTEXT_DETAILED_STRING) {
        HMODULE module=context->Reason.Detailed.LocalizedReasonModule;
        request.count=context->Reason.Detailed.ReasonStringCount;
        request.resource=context->Reason.Detailed.LocalizedReasonId;
        request.substitutions=(const WCHAR *const *)context->Reason.Detailed.ReasonStrings;
        if (!module || (request.count && !request.substitutions)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return INVALID_HANDLE_VALUE;
        }
        const DWORD capacity=32768;
        module_path=HeapAlloc(GetProcessHeap(),0,capacity*sizeof(*module_path));
        if (!module_path) {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return INVALID_HANDLE_VALUE;
        }
        DWORD length=GetModuleFileNameW(module,module_path,capacity);
        if (!length || length>=capacity) {
            HeapFree(GetProcessHeap(),0,module_path);
            SetLastError(length ? ERROR_INSUFFICIENT_BUFFER : ERROR_INVALID_HANDLE);
            return INVALID_HANDLE_VALUE;
        }
        request.reason=module_path;
    } else {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    NTSTATUS status=GuiRequest(NULL,GUI_POWER_REQUEST,0,(unsigned *)&request);
    if (module_path) HeapFree(GetProcessHeap(),0,module_path);
    if (status) {
        SetLastError(RtlNtStatusToDosErrorNoTeb(status));
        return INVALID_HANDLE_VALUE;
    }
    return request.handle;
}

static BOOL change_power_request(HANDLE request,POWER_REQUEST_TYPE type,BOOL active)
{
    if (!request || (ULONG_PTR)request>MAXDWORD) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if ((unsigned)type>PowerRequestExecutionRequired) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const NTSTATUS status=GuiRequest(request,GUI_POWER_REQUEST,active ? 1 : 2,(unsigned *)&type);
    if (status) SetLastError(RtlNtStatusToDosErrorNoTeb(status));
    return !status;
}

BOOL WINAPI PowerSetRequest(HANDLE request,POWER_REQUEST_TYPE type)
{
    return change_power_request(request,type,TRUE);
}

BOOL WINAPI PowerClearRequest(HANDLE request,POWER_REQUEST_TYPE type)
{
    return change_power_request(request,type,FALSE);
}
