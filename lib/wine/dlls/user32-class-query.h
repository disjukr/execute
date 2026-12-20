/* Wine returns the matching class atom, class attributes, stored Unicode
 * menu name, and the caller's original class name or atom. */
BOOL WINAPI GetClassInfoExW(HINSTANCE instance,LPCWSTR name,WNDCLASSEXW *info)
{
    if (!info) { SetLastError(ERROR_NOACCESS); return FALSE; }
    const HINSTANCE builtin=GetModuleHandleW(L"user32.dll");
    if (!instance) instance=builtin;
    LPCWSTR lookup=name;
#ifdef _WIN64
    if (instance==builtin && name && ((UINT_PTR)name==32770 || (!IS_INTRESOURCE(name) &&
        CompareStringOrdinal(name,-1,L"#32770",-1,TRUE)==CSTR_EQUAL))) {
        ATOM atom=dialog_class_atom();
        if (IS_INTRESOURCE(name) && atom) lookup=MAKEINTRESOURCEW(atom);
    }
#endif
#ifndef EXECUTE_USER32_EDIT_FIXTURE
    /* A superclass can query a built-in before the first child is created,
     * with either a NULL module or the application's own instance. */
    if (!find_class_resources(lookup)) production_control_class(name);
#endif
    load_control_class(name);
    const struct guest_class_resources *res=find_class_resources(lookup);
    WNDCLASSEXW wc;
    if (res) wc=read_class_info(res);
    if (!res || (!(wc.style&CS_GLOBALCLASS) && (wc.hInstance ? wc.hInstance : GetModuleHandleW(NULL))!=instance)) {
        SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
        return FALSE;
    }
    *info=wc;
    info->lpszClassName=name;
    return res->atom;
}

BOOL WINAPI GetClassInfoExA(HINSTANCE instance,LPCSTR name,WNDCLASSEXA *info)
{
    WCHAR wide[256];
    LPCWSTR lookup=(LPCWSTR)name;
    if (!IS_INTRESOURCE(name)) {
        if (!MultiByteToWideChar(CP_ACP,0,name,-1,wide,ARRAY_SIZE(wide))) return FALSE;
        lookup=wide;
    }
    WNDCLASSEXW wc;
    if (!info) { SetLastError(ERROR_NOACCESS); return FALSE; }
    BOOL atom=GetClassInfoExW(instance,lookup,&wc);
    if (!atom) return FALSE;
    LPCSTR menu=(LPCSTR)wc.lpszMenuName;
    if (!IS_INTRESOURCE(menu))
        menu=(LPCSTR)(wc.lpszMenuName+class_resource_length(wc.lpszMenuName,32768)+1);
    *info=(WNDCLASSEXA){sizeof(*info),wc.style,wc.lpfnWndProc,wc.cbClsExtra,wc.cbWndExtra,
        wc.hInstance,wc.hIcon,wc.hCursor,wc.hbrBackground,menu,name,wc.hIconSm};
    return atom;
}

/* Wine exposes the registration's class values separately from window data. */
/* Wine searches direct siblings and compares the server's stored caption,
 * so a custom WM_GETTEXT callback cannot change the match. */
static BOOL CALLBACK first_guest_top_window(HWND hwnd,LPARAM output)
{
    *(HWND *)output=hwnd;
    return FALSE;
}

static HWND find_window_in_tree(HWND parent,HWND after,LPCWSTR class_name,LPCWSTR title)
{
    const HWND desktop=GetDesktopWindow();
    if (parent==HWND_MESSAGE)
        parent=(HWND)WindowQuery(HWND_MESSAGE,GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_DESKTOP);
    else if (!parent) parent=desktop;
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

HWND WINAPI FindWindowExW(HWND parent,HWND after,LPCWSTR class_name,LPCWSTR title)
{
    HWND found=find_window_in_tree(parent,after,class_name,title);
    if (!found && !parent && !after) found=find_window_in_tree(HWND_MESSAGE,NULL,class_name,title);
    return found;
}
