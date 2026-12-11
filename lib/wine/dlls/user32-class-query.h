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
