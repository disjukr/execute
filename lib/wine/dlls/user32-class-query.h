/* Wine returns the matching class atom, class attributes, stored Unicode
 * menu name, and the caller's original class name or atom. */
BOOL WINAPI GetClassInfoExW(HINSTANCE instance,LPCWSTR name,WNDCLASSEXW *info)
{
    if (!info) { SetLastError(ERROR_NOACCESS); return FALSE; }
    const HINSTANCE builtin=GetModuleHandleW(L"user32.dll");
    if (!instance) instance=builtin;
    LPCWSTR lookup=name;
    if (instance==builtin && name) {
        if ((UINT_PTR)name==32770 || (!IS_INTRESOURCE(name) &&
            CompareStringOrdinal(name,-1,L"#32770",-1,TRUE)==CSTR_EQUAL)) {
            ATOM atom=dialog_class_atom();
            if (IS_INTRESOURCE(name) && atom) lookup=MAKEINTRESOURCEW(atom);
        } else production_edit_class(name);
    }
    const struct guest_class_resources *res=find_class_resources(lookup);
    if (!res || (res->info.hInstance ? res->info.hInstance : GetModuleHandleW(NULL))!=instance) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return FALSE;
    }
    *info=res->info;
    info->lpszClassName=name;
    return res->atom;
}

/* Wine exposes the registration's class values separately from window data. */
ULONG_PTR WINAPI GetClassLongPtrW(HWND hwnd,INT offset)
{
    DWORD pid=0;
    if (!GetWindowThreadProcessId(hwnd,&pid)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (pid!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return 0; }
    WCHAR class_name[256];
    if (!GetClassNameW(hwnd,class_name,ARRAYSIZE(class_name))) return 0;
    const struct guest_class_resources *res=find_class_resources(class_name);
    if (!res) { SetLastError(ERROR_CLASS_DOES_NOT_EXIST); return 0; }
    const WNDCLASSEXW *value=&res->info;
    switch (offset) {
    case GCW_ATOM: return res->atom;
    case GCL_STYLE: return value->style;
    case GCL_CBCLSEXTRA: return value->cbClsExtra;
    case GCL_CBWNDEXTRA: return value->cbWndExtra;
    case GCLP_HBRBACKGROUND: return (ULONG_PTR)value->hbrBackground;
    case GCLP_HCURSOR: return (ULONG_PTR)value->hCursor;
    case GCLP_HICON: return (ULONG_PTR)value->hIcon;
    case GCLP_HICONSM: return (ULONG_PTR)value->hIconSm;
    case GCLP_HMODULE: return (ULONG_PTR)value->hInstance;
    case GCLP_MENUNAME: return (ULONG_PTR)value->lpszMenuName;
    case GCLP_WNDPROC: return (ULONG_PTR)value->lpfnWndProc;
    default: SetLastError(ERROR_INVALID_INDEX); return 0;
    }
}
