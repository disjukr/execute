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

/* Wine searches direct siblings and compares the server's stored caption,
 * so a custom WM_GETTEXT callback cannot change the match. */
static BOOL CALLBACK first_guest_top_window(HWND hwnd,LPARAM output)
{
    *(HWND *)output=hwnd;
    return FALSE;
}

HWND WINAPI FindWindowExW(HWND parent,HWND after,LPCWSTR class_name,LPCWSTR title)
{
    if (parent==HWND_MESSAGE) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    const HWND desktop=GetDesktopWindow();
    if (!parent) parent=desktop;
    if (!parent || (after && GetAncestor(after,GA_PARENT)!=parent)) return NULL;
    if (class_name && !IS_INTRESOURCE(class_name) && !*class_name) return NULL;

    const UINT title_length=title ? class_resource_length(title,GUEST_WINDOW_CAPTION_MAX+1) : 0;
    if (title_length>GUEST_WINDOW_CAPTION_MAX) return NULL;
    WCHAR *caption=title ? HeapAlloc(GetProcessHeap(),0,(title_length+2)*sizeof(WCHAR)) : NULL;
    if (title && !caption) return NULL;

    HWND found=NULL;
    HWND hwnd=NULL;
    if (after) hwnd=GetWindow(after,GW_HWNDNEXT);
    else if (parent==desktop) EnumWindows(first_guest_top_window,(LPARAM)&hwnd);
    else hwnd=GetWindow(parent,GW_CHILD);
    for (UINT i=0;hwnd && i<GUEST_WINDOW_SIBLING_LIMIT;i++,hwnd=GetWindow(hwnd,GW_HWNDNEXT)) {
        if (class_name) {
            WCHAR name[256];
            if (!GetClassNameW(hwnd,name,ARRAYSIZE(name))) continue;
            if (IS_INTRESOURCE(class_name)) {
                const struct guest_class_resources *res=find_class_resources(name);
                if (!res || res->atom!=(ATOM)(UINT_PTR)class_name) continue;
            } else if (CompareStringOrdinal(name,-1,class_name,-1,TRUE)!=CSTR_EQUAL) continue;
        }
        if (title) {
            const INT length=ReadWindowCaption(hwnd,caption,title_length+2);
            if (length!=(INT)title_length || (length && CompareStringOrdinal(caption,length,title,length,TRUE)!=CSTR_EQUAL))
                continue;
        }
        found=hwnd;
        break;
    }
    if (caption) HeapFree(GetProcessHeap(),0,caption);
    return found;
}
