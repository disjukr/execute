/* Wine shell32/shlexec.c ultimately starts an executable using the Windows
 * process API. Protocol activation is opt-in via the embedding guest
 * desktop. No host shell, elevation, file class registry or DDE. */
static BOOL shell_exec_device(LPCWSTR start, LPCWSTR end)
{
    WCHAR base[8];
    LPCWSTR cut = start;
    while (cut < end && *cut != L'.') ++cut;
    while (cut > start && cut[-1] == L' ') --cut;
    UINT length = cut - start;
    if (length >= ARRAYSIZE(base)) return FALSE;
    for (UINT i=0;i<length;++i) base[i] = start[i];
    base[length] = 0;
    if (shell_case_equal(base,L"CON") || shell_case_equal(base,L"PRN") ||
        shell_case_equal(base,L"AUX") || shell_case_equal(base,L"NUL") ||
        shell_case_equal(base,L"CONIN$") || shell_case_equal(base,L"CONOUT$")) return TRUE;

    if (length == 4 && ((base[3] >= L'1' && base[3] <= L'9') ||
          base[3] == 0x00b9 || base[3] == 0x00b2 || base[3] == 0x00b3)) {
        base[3] = 0;
        return shell_case_equal(base,L"COM") || shell_case_equal(base,L"LPT");
    }
    return FALSE;
}

static BOOL shell_exec_path(LPCWSTR raw, WCHAR path[MAX_PATH], BOOL quoted)
{
    if (!raw) return FALSE;
    BOOL quote = quoted && *raw == L'"';
    if (quote) ++raw;
    UINT length = 0;
    while (raw[length] && (!quote || raw[length] != L'"')) {
        if (length == MAX_PATH - 1) return FALSE;
        path[length] = raw[length];
        ++length;
    }
    if (quote && (!raw[length] || raw[length+1])) return FALSE;
    path[length] = 0;
    if (!shell_absolute_path(path)) return FALSE;
    for (LPCWSTR part = path+3; *part;) {
        LPCWSTR end = part;
        while (*end && *end != L'\\') ++end;
        if (shell_exec_device(part,end)) return FALSE;
        part = *end ? end+1 : end;
    }
    return TRUE;
}

static BOOL shell_exec_directory(LPCWSTR directory, LPCWSTR executable)
{
    if (!directory || !*directory) return TRUE;

    WCHAR expected[MAX_PATH], requested[MAX_PATH];
    if (!shell_exec_path(directory,requested,FALSE)) return FALSE;
    UINT length = shell_path_length(executable);
    while (length > 3 && executable[length-1] != L'\\') --length;
    if (length > 3) --length;
    for (UINT i=0;i<length;++i) expected[i]=executable[i];
    expected[length]=0;

    length = shell_path_length(requested);
    if (length > 3 && requested[length-1] == L'\\') requested[length-1]=0;
    return shell_case_equal(expected,requested);
}

static UINT shell_exec_error_code(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
        return SE_ERR_FNF;
    case ERROR_PATH_NOT_FOUND:
    case ERROR_DIRECTORY:
        return SE_ERR_PNF;
    case ERROR_ACCESS_DENIED:
    case ERROR_ELEVATION_REQUIRED:
        return SE_ERR_ACCESSDENIED;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:
        return SE_ERR_OOM;
    case ERROR_BAD_FORMAT:
    case ERROR_BAD_EXE_FORMAT:
        return ERROR_BAD_FORMAT;
    case ERROR_SHARING_VIOLATION:
        return SE_ERR_SHARE;
    case ERROR_MOD_NOT_FOUND:
        return SE_ERR_DLLNOTFOUND;
    case ERROR_INVALID_NAME:
        return SE_ERR_FNF;
    default:
        return SE_ERR_NOASSOC;
    }
}

static BOOL shell_exec_fail(SHELLEXECUTEINFOW *info, DWORD error)
{
    info->hInstApp = (HINSTANCE)(UINT_PTR)shell_exec_error_code(error);
    SetLastError(error);
    return FALSE;
}

BOOL WINAPI ShellExecuteExW(SHELLEXECUTEINFOW *info)
{
    if (!info || info->cbSize != sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    info->hProcess = NULL;
    const DWORD allowed = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI |
                          SEE_MASK_UNICODE | SEE_MASK_NO_CONSOLE;
    if ((info->fMask & ~allowed) ||
        (info->lpVerb && *info->lpVerb && !shell_case_equal(info->lpVerb,L"open")) ||
        (info->nShow != SW_SHOWNORMAL && info->nShow != SW_SHOWDEFAULT))
        return shell_exec_fail(info,ERROR_NOT_SUPPORTED);

    WCHAR executable[MAX_PATH];
    if (!info->lpFile || !*info->lpFile) return shell_exec_fail(info,ERROR_FILE_NOT_FOUND);
    LPCWSTR scheme = info->lpFile;
    while ((*scheme >= 'a' && *scheme <= 'z') || (*scheme >= 'A' && *scheme <= 'Z') ||
           (*scheme >= '0' && *scheme <= '9') || *scheme == '+' || *scheme == '-' || *scheme == '.') {
        if (scheme - info->lpFile >= 2048) return shell_exec_fail(info,ERROR_FILENAME_EXCED_RANGE);
        ++scheme;
    }
    if (scheme - info->lpFile > 1 && *scheme == ':' && !scheme[1]) {
        if ((info->lpParameters && *info->lpParameters) || (info->lpDirectory && *info->lpDirectory))
            return shell_exec_fail(info,ERROR_NOT_SUPPORTED);
        if (scheme - info->lpFile >= 2048) return shell_exec_fail(info,ERROR_FILENAME_EXCED_RANGE);
        DWORD error = GuiRequest(NULL,GUI_SHELL_OPEN_URI,0,(unsigned *)info->lpFile);
        if (error) return shell_exec_fail(info,error);
        info->hInstApp = (HINSTANCE)(UINT_PTR)33;
        return TRUE;
    }
    if (!shell_exec_path(info->lpFile,executable,TRUE)) return shell_exec_fail(info,ERROR_INVALID_NAME);
    UINT length = shell_path_length(executable);
    if (length < 7 || !shell_case_equal(executable+length-4,L".exe"))
        return shell_exec_fail(info,ERROR_NO_ASSOCIATION);
    if (!shell_exec_directory(info->lpDirectory,executable))
        return shell_exec_fail(info,ERROR_NOT_SUPPORTED);

    /* CreateProcessW counts the executable quotes, space and terminator
     * in its 32,767 UTF-16 code units. */
    UINT parameters = 0;
    if (info->lpParameters)
        while (info->lpParameters[parameters])
            if (++parameters + length + 3 >= 32767)
                return shell_exec_fail(info,ERROR_FILENAME_EXCED_RANGE);

    UINT command_length = length + 2 + (parameters ? parameters + 1 : 0);
    DWORD saved_error = GetLastError();
    HANDLE heap = GetProcessHeap();
    WCHAR *command = HeapAlloc(heap,0,(command_length+1)*sizeof(WCHAR));
    if (!command) return shell_exec_fail(info,ERROR_NOT_ENOUGH_MEMORY);
    command[0] = L'"';
    for (UINT i=0;i<length;++i) command[i+1] = executable[i];
    length += 1;
    command[length++] = L'"';
    if (parameters) {
        command[length++] = L' ';
        for (UINT i=0;i<parameters;++i) command[length++] = info->lpParameters[i];
    }
    command[length] = 0;

    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION child;
    /* Use an explicit image path to prevent argv parsing, PATH or a shell
     * command processor from selecting any other executable. */
    /* The shell accepts only the image directory as a working directory.
     * Pass its canonical path now that CreateProcess inherits the caller's
     * directory when lpCurrentDirectory is NULL. */
    WCHAR directory[MAX_PATH];
    UINT end=shell_path_length(executable);
    while (end>3 && executable[end-1]!=L'\\') --end;
    for (UINT i=0;i<end;++i) directory[i]=executable[i];
    directory[end]=0;
    BOOL created = CreateProcessW(executable,command,NULL,NULL,FALSE,0,NULL,directory,&startup,&child);
    DWORD error = created ? ERROR_SUCCESS : GetLastError();
    HeapFree(heap,0,command);
    if (!created) return shell_exec_fail(info,error ? error : ERROR_GEN_FAILURE);

    CloseHandle(child.hThread);
    if (info->fMask & SEE_MASK_NOCLOSEPROCESS) info->hProcess = child.hProcess;
    else CloseHandle(child.hProcess);
    info->hInstApp = (HINSTANCE)(UINT_PTR)33;
    SetLastError(saved_error);
    return TRUE;
}

HINSTANCE WINAPI ShellExecuteW(HWND owner, LPCWSTR verb, LPCWSTR file, LPCWSTR parameters,
                               LPCWSTR directory, INT show)
{
    SHELLEXECUTEINFOW info = {
        .cbSize = sizeof(info),
        .fMask = SEE_MASK_FLAG_NO_UI,
        .hwnd = owner,
        .lpVerb = verb,
        .lpFile = file,
        .lpParameters = parameters,
        .lpDirectory = directory,
        .nShow = show,
    };
    ShellExecuteExW(&info);
    return info.hInstApp;
}

/* Wine shlexec.c converts the ANSI fields using the process code page,
 * then forwards to the same shell execution backend. */
BOOL WINAPI ShellExecuteExA(SHELLEXECUTEINFOA *info)
{
    if (!info || info->cbSize!=sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD error=GetLastError();
    WCHAR *verb=shell_acp_string(info->lpVerb),*file=shell_acp_string(info->lpFile);
    WCHAR *parameters=shell_acp_string(info->lpParameters),*directory=shell_acp_string(info->lpDirectory);
    SHELLEXECUTEINFOW wide={.cbSize=sizeof(wide),.fMask=info->fMask,.hwnd=info->hwnd,
        .lpVerb=verb,.lpFile=file,.lpParameters=parameters,.lpDirectory=directory,.nShow=info->nShow};
    BOOL ok;
    if ((info->lpVerb && !verb) || (info->lpFile && !file) ||
        (info->lpParameters && !parameters) || (info->lpDirectory && !directory)) {
        ok=shell_exec_fail(&wide,ERROR_NOT_ENOUGH_MEMORY);
    } else {
        SetLastError(error);
        ok=ShellExecuteExW(&wide);
    }
    error=GetLastError();
    info->hInstApp=wide.hInstApp;
    if (info->fMask&SEE_MASK_NOCLOSEPROCESS) info->hProcess=wide.hProcess;
    shell_item_task_free(directory);
    shell_item_task_free(parameters);
    shell_item_task_free(file);
    shell_item_task_free(verb);
    SetLastError(error);
    return ok;
}

HINSTANCE WINAPI ShellExecuteA(HWND owner,LPCSTR verb,LPCSTR file,LPCSTR parameters,
                               LPCSTR directory,INT show)
{
    SHELLEXECUTEINFOA info={.cbSize=sizeof(info),.fMask=SEE_MASK_FLAG_NO_UI,.hwnd=owner,
        .lpVerb=verb,.lpFile=file,.lpParameters=parameters,.lpDirectory=directory,.nShow=show};
    ShellExecuteExA(&info);
    return info.hInstApp;
}
