/* Filesystem entries and default path suffixes follow Wine shell32/shellpath.c.
 * Execute resolves only the current guest user, does not synchronize registry
 * keys and asks the workspace filesystem to verify directories. */
#include <initguid.h>
#include <knownfolders.h>

enum shell_folder_key {
    USER_SHELL_FOLDERS, MACHINE_SHELL_FOLDERS, VOLATILE_ENVIRONMENT,
    PROFILE_LIST, CURRENT_VERSION
};

struct shell_folder_query {
    /* GUI_SHELL_FOLDER_REGISTRY uses offsets 0, 8 and 16 on both ABIs. */
    ULONGLONG name;
    ULONGLONG text;
    DWORD type;
};

struct shell_known_folder {
    const GUID *id;
    enum shell_folder_key key;
    LPCWSTR name;
    LPCWSTR variable;
    LPCWSTR suffix;
};

static const struct shell_known_folder shell_known_folders[] = {
    {&FOLDERID_Profile, VOLATILE_ENVIRONMENT, L"USERPROFILE", L"USERPROFILE"},
    {&FOLDERID_Desktop, USER_SHELL_FOLDERS, L"Desktop", L"USERPROFILE", L"Desktop"},
    {&FOLDERID_Favorites, USER_SHELL_FOLDERS, L"Favorites", L"USERPROFILE", L"Favorites"},
    {&FOLDERID_Recent, USER_SHELL_FOLDERS, L"Recent", NULL, L"Microsoft\\Windows\\Recent"},
    {&FOLDERID_SavedGames, USER_SHELL_FOLDERS, L"{4C5C32FF-BB9D-43B0-B5B4-2D72E54EAAA4}", L"USERPROFILE", L"Saved Games"},
    {&FOLDERID_Documents, USER_SHELL_FOLDERS, L"Personal", L"USERPROFILE", L"Documents"},
    {&FOLDERID_Downloads, USER_SHELL_FOLDERS, L"{374DE290-123F-4565-9164-39C4925E467B}", L"USERPROFILE", L"Downloads"},
    {&FOLDERID_Music, USER_SHELL_FOLDERS, L"My Music", L"USERPROFILE", L"Music"},
    {&FOLDERID_Pictures, USER_SHELL_FOLDERS, L"My Pictures", L"USERPROFILE", L"Pictures"},
    {&FOLDERID_Videos, USER_SHELL_FOLDERS, L"My Video", L"USERPROFILE", L"Videos"},
    {&FOLDERID_LocalAppData, USER_SHELL_FOLDERS, L"Local AppData", L"USERPROFILE", L"AppData\\Local"},
    {&FOLDERID_LocalAppDataLow, USER_SHELL_FOLDERS, L"{A520A1A4-1780-4FF6-BD18-167343C5AF16}", L"USERPROFILE", L"AppData\\LocalLow"},
    {&FOLDERID_RoamingAppData, USER_SHELL_FOLDERS, L"AppData", L"USERPROFILE", L"AppData\\Roaming"},
    {&FOLDERID_Windows, CURRENT_VERSION, NULL, L"SystemRoot"},
    {&FOLDERID_Fonts, CURRENT_VERSION, NULL, L"SystemRoot", L"Fonts"},
    {&FOLDERID_System, CURRENT_VERSION, NULL, L"SystemRoot", L"System32"},
    {&FOLDERID_SystemX86, CURRENT_VERSION, NULL, L"SystemRoot", L"SysWOW64"},
    {&FOLDERID_ProgramData, MACHINE_SHELL_FOLDERS, L"Common AppData", L"ProgramData"},
    {&FOLDERID_Public, PROFILE_LIST, L"Public", L"PUBLIC"},
    {&FOLDERID_ProgramFiles, CURRENT_VERSION, L"ProgramFilesDir", L"SystemDrive", L"Program Files"},
    {&FOLDERID_ProgramFilesX64, CURRENT_VERSION, L"ProgramFilesDir", L"SystemDrive", L"Program Files"},
    {&FOLDERID_ProgramFilesX86, CURRENT_VERSION, L"ProgramFilesDir (x86)", L"SystemDrive", L"Program Files (x86)"},
};

static BOOL shell_case_equal(LPCWSTR a, LPCWSTR b)
{
    WCHAR x, y;
    do {
        x = *a++; y = *b++;
        if (x >= L'a' && x <= L'z') x -= L'a' - L'A';
        if (y >= L'a' && y <= L'z') y -= L'a' - L'A';
        if (x != y) return FALSE;
    } while (x);
    return TRUE;
}

static DWORD shell_folder_registry(enum shell_folder_key key, LPCWSTR name, WCHAR value[MAX_PATH], DWORD *type)
{
    struct shell_folder_query query = {(ULONG_PTR)name, (ULONG_PTR)value, 0};
    DWORD error = GuiRequest(NULL, GUI_SHELL_FOLDER_REGISTRY, key, (unsigned *)&query);
    if (!error) *type = query.type;
    return error;
}

static DWORD shell_folder_expand(LPCWSTR input, WCHAR output[MAX_PATH], UINT depth);

static DWORD shell_folder_variable(LPCWSTR name, WCHAR value[MAX_PATH], UINT depth)
{
    DWORD n = GetEnvironmentVariableW(name, value, MAX_PATH);
    if (n) return n < MAX_PATH ? 0 : ERROR_INSUFFICIENT_BUFFER;
    DWORD error = GetLastError();
    if (error != ERROR_ENVVAR_NOT_FOUND) return error ? error : ERROR_ENVVAR_NOT_FOUND;

    /* The standalone process environment does not invent a logged-in user.
     * Resolve the real configured profile only through the registry adapter. */
    if (shell_case_equal(name, L"USERPROFILE")) {
        DWORD type;
        error = shell_folder_registry(VOLATILE_ENVIRONMENT, L"USERPROFILE", value, &type);
        if (!error && type != REG_SZ) return ERROR_INVALID_DATA;
        return error;
    }
    if (shell_case_equal(name, L"SystemDrive")) {
        error = shell_folder_variable(L"SystemRoot", value, depth);
        if (error) return error;
        if (!value[0] || value[1] != L':') return ERROR_INVALID_DATA;
        value[2] = 0;
        return 0;
    }
    /* Common AppData normally expands to %ProgramData%. Both the
     * redirected and default paths resolve relative to ProfileList.
     * Do not recursively expand a self-referential registry entry. */
    if (shell_case_equal(name,L"ProgramData") || shell_case_equal(name,L"PUBLIC")) {
        DWORD type;
        error=shell_folder_registry(PROFILE_LIST,name,value,&type);
        if (error || type==REG_SZ) return error;
        if (type!=REG_EXPAND_SZ) return ERROR_INVALID_DATA;
        if (depth >= 8) return ERROR_INVALID_DATA;
        WCHAR input[MAX_PATH];
        for (UINT i = 0; (input[i] = value[i]); ++i) {}
        return shell_folder_expand(input, value, depth+1);
    }
    return ERROR_ENVVAR_NOT_FOUND;
}

static DWORD shell_folder_expand(LPCWSTR input, WCHAR output[MAX_PATH], UINT depth)
{
    UINT used = 0;
    while (*input) {
        if (*input != L'%') {
            if (used == MAX_PATH - 1) return ERROR_INSUFFICIENT_BUFFER;
            output[used++] = *input++;
            continue;
        }

        WCHAR variable[MAX_PATH], value[MAX_PATH];
        UINT length = 0;
        for (++input; *input && *input != L'%'; ++input) {
            if (length == MAX_PATH - 1) return ERROR_INVALID_DATA;
            variable[length++] = *input;
        }
        if (!length || *input++ != L'%') return ERROR_INVALID_DATA;
        variable[length] = 0;
        DWORD error = shell_folder_variable(variable, value, depth);
        if (error) return error;
        for (UINT i = 0; value[i]; ++i) {
            if (used == MAX_PATH - 1) return ERROR_INSUFFICIENT_BUFFER;
            output[used++] = value[i];
        }
    }
    output[used] = 0;
    return 0;
}

static DWORD shell_folder_path(const struct shell_known_folder *folder, DWORD flags, WCHAR path[MAX_PATH])
{
    DWORD error = ERROR_FILE_NOT_FOUND, type;
    WCHAR configured[MAX_PATH];
    if (folder->name && !(flags & KF_FLAG_DEFAULT_PATH)) {
        error = shell_folder_registry(folder->key, folder->name, configured, &type);
        if (error == ERROR_FILE_NOT_FOUND && folder->key == USER_SHELL_FOLDERS)
            error = shell_folder_registry(MACHINE_SHELL_FOLDERS, folder->name, configured, &type);
        if (!error) {
            if (type == REG_EXPAND_SZ) return shell_folder_expand(configured, path, 0);
            UINT length = shell_path_length(configured);
            for (UINT i = 0; i <= length; ++i) path[i] = configured[i];
            return 0;
        }
        /* Do not hide an explicit but invalid/inaccessible configuration. */
        if (error != ERROR_FILE_NOT_FOUND) return error;
    }

    if (!(flags & KF_FLAG_DEFAULT_PATH) &&
        (folder->id == &FOLDERID_LocalAppData || folder->id == &FOLDERID_RoamingAppData)) {
        error = shell_folder_variable(folder->id == &FOLDERID_LocalAppData ? L"LOCALAPPDATA" : L"APPDATA", path, 0);
        if (error != ERROR_ENVVAR_NOT_FOUND) return error;
    }

    if (folder->id == &FOLDERID_Recent) {
        /* Recent is a child of the resolved RoamingAppData known folder,
         * including registry redirection; it is not always under USERPROFILE. */
        const struct shell_known_folder *roaming=NULL;
        for (UINT i=0;i<ARRAYSIZE(shell_known_folders);++i)
            if (shell_known_folders[i].id==&FOLDERID_RoamingAppData) roaming=&shell_known_folders[i];
        error=roaming ? shell_folder_path(roaming,flags,path) : ERROR_PATH_NOT_FOUND;
    } else error = shell_folder_variable(folder->variable, path, 0);
    if (error) return error;
    if (!folder->suffix) return 0;
    UINT used = shell_path_length(path), append = shell_path_length(folder->suffix);
    if (!used) return ERROR_PATH_NOT_FOUND;
    BOOL separator = path[used - 1] != L'\\';
    if (used + separator + append >= MAX_PATH) return ERROR_INSUFFICIENT_BUFFER;
    if (separator) path[used++] = L'\\';
    for (UINT i = 0; i <= append; ++i) path[used+i] = folder->suffix[i];
    return 0;
}

static BOOL shell_valid_component(LPCWSTR component,LPCWSTR end)
{
    if (end==component || end[-1]==L'.' || end[-1]==L' ') return FALSE;
    for (LPCWSTR p=component;p<end;++p)
        if (*p<L' ' || *p==L'\\' || *p==L'/' || *p==L':' || *p==L'*' ||
            *p==L'?' || *p==L'"' || *p==L'<' || *p==L'>' || *p==L'|') return FALSE;
    return TRUE;
}

static BOOL shell_absolute_path(LPCWSTR path)
{
    if (!((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) ||
        path[1] != L':' || path[2] != L'\\') return FALSE;
    /* Return only drive paths the workspace can interpret. */
    for (LPCWSTR component = path + 3; *component;) {
        LPCWSTR end = component;
        while (*end && *end != L'\\') ++end;
        if (!shell_valid_component(component,end)) return FALSE;
        component = *end ? end + 1 : end;
    }
    return TRUE;
}

static BOOL shell_is_equal_id(const GUID *a, const GUID *b)
{
    if (a->Data1 != b->Data1 || a->Data2 != b->Data2 || a->Data3 != b->Data3) return FALSE;
    for (UINT i = 0; i < sizeof(a->Data4); ++i) if (a->Data4[i] != b->Data4[i]) return FALSE;
    return TRUE;
}

HRESULT WINAPI SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE token, PWSTR *output)
{
    if (!output) return E_INVALIDARG;
    *output = NULL;
    /* Windows 10 package-redirection flags may be absent in older SDK headers. */
    const DWORD package_flags = 0x000f0000;
    if (!id || (flags & ~(package_flags | KF_FLAG_CREATE | KF_FLAG_SIMPLE_IDLIST | KF_FLAG_DONT_UNEXPAND |
        KF_FLAG_DONT_VERIFY | KF_FLAG_NO_ALIAS | KF_FLAG_INIT | KF_FLAG_DEFAULT_PATH | KF_FLAG_NOT_PARENT_RELATIVE)) ||
        ((flags & KF_FLAG_NOT_PARENT_RELATIVE) && !(flags & KF_FLAG_DEFAULT_PATH))) return E_INVALIDARG;

    const struct shell_known_folder *folder = NULL;
    for (UINT i = 0; i < ARRAYSIZE(shell_known_folders); ++i)
        if (shell_is_equal_id(id, shell_known_folders[i].id)) { folder = &shell_known_folders[i]; break; }
    if (!folder) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    /* No unrelated token/profile or guest folder creation. */
    if (token || (flags & (KF_FLAG_CREATE | KF_FLAG_INIT))) return E_NOTIMPL;

    WCHAR path[MAX_PATH];
    if (flags & package_flags) {
        const DWORD force_app_data = 0x00080000;
        if ((flags & package_flags) != force_app_data || flags & KF_FLAG_DEFAULT_PATH ||
            (folder->id != &FOLDERID_LocalAppData && folder->id != &FOLDERID_RoamingAppData))
            return E_NOTIMPL;
        HRESULT status = (HRESULT)GuiRequest(NULL, GUI_SHELL_PACKAGE_FOLDER,
                                            folder->id == &FOLDERID_RoamingAppData, (unsigned *)path);
        if (FAILED(status)) return status;
    } else {
        DWORD error = shell_folder_path(folder, flags, path);
        if (error) return HRESULT_FROM_WIN32(error == ERROR_ENVVAR_NOT_FOUND ? ERROR_PATH_NOT_FOUND : error);
    }
    if (!shell_absolute_path(path)) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

    UINT length = shell_path_length(path);
    while (length > 3 && path[length - 1] == L'\\') path[--length] = 0;
    if (!(flags & KF_FLAG_DONT_VERIFY)) {
        HRESULT status = (HRESULT)GuiRequest(NULL, GUI_SHELL_STAT, 0, (unsigned *)path);
        if (FAILED(status)) return status;
    }

    task_alloc_fn alloc;
    task_free_fn release;
    shell_allocator(&alloc, &release);
    UINT bytes = (length + 1) * sizeof(WCHAR);
    WCHAR *copy = alloc && release ? alloc(bytes) : HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!copy) return E_OUTOFMEMORY;
    for (UINT i = 0; i <= length; ++i) copy[i] = path[i];
    *output = copy;
    return S_OK;
}
