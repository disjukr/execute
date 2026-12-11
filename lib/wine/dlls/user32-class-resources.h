/* Like Wine's class menu descriptor, keep the registration's instance and
 * an owned copy of a named resource. Class atoms are process-scoped. */
struct guest_class_resources {
    struct guest_class_resources *next;
    ATOM atom;
    WNDCLASSEXW info;
    WCHAR name[];
};

static SRWLOCK class_resource_lock;
static struct guest_class_resources *class_resource_list;
static BOOL class_backgrounds;

static UINT class_resource_length(LPCWSTR text,UINT capacity)
{
    UINT length=0;
    while (length<capacity && text[length]) length++;
    return length;
}

static struct guest_class_resources *allocate_class_resources(const WNDCLASSEXW *wc)
{
    if (IS_INTRESOURCE(wc->lpszClassName)) return NULL;
    const UINT name_length=class_resource_length(wc->lpszClassName,256);
    if (!name_length || name_length>=256) return NULL;
    const BOOL string_menu=!IS_INTRESOURCE(wc->lpszMenuName);
    const UINT menu_length=string_menu ? class_resource_length(wc->lpszMenuName,32768) : 0;
    if (menu_length>=32768) return NULL;
    struct guest_class_resources *res=HeapAlloc(GetProcessHeap(),0,sizeof(*res)+
        (name_length+menu_length+2)*sizeof(WCHAR));
    if (!res) return NULL;
    res->info=*wc;
    res->info.lpszClassName=res->name;
    for (UINT i=0;i<=name_length;i++) res->name[i]=wc->lpszClassName[i];
    if (string_menu) {
        WCHAR *menu=res->name+name_length+1;
        for (UINT i=0;i<=menu_length;i++) menu[i]=wc->lpszMenuName[i];
        res->info.lpszMenuName=menu;
    }
    return res;
}

static void remember_class_resources(struct guest_class_resources *res,ATOM atom)
{
    res->atom=atom;
    AcquireSRWLockExclusive(&class_resource_lock);
    res->next=class_resource_list;
    class_resource_list=res;
    if (res->info.hbrBackground) class_backgrounds=TRUE;
    ReleaseSRWLockExclusive(&class_resource_lock);
}

static const struct guest_class_resources *find_class_resources(LPCWSTR name)
{
    if (!name) return NULL;
    const struct guest_class_resources *found=NULL;
    AcquireSRWLockShared(&class_resource_lock);
    for (const struct guest_class_resources *res=class_resource_list;res;res=res->next) {
        if (IS_INTRESOURCE(name) ? res->atom!=(UINT_PTR)name :
            CompareStringOrdinal(res->name,-1,name,-1,TRUE)!=CSTR_EQUAL) continue;
        found=res;
        break;
    }
    ReleaseSRWLockShared(&class_resource_lock);
    return found;
}

static BOOL class_menu_resource(LPCWSTR name,HINSTANCE *module,LPCWSTR *resource)
{
    const struct guest_class_resources *res=find_class_resources(name);
    if (!res || !res->info.lpszMenuName) return FALSE;
    *module=res->info.hInstance;
    *resource=res->info.lpszMenuName;
    return TRUE;
}

static HBRUSH class_background_brush(HWND hwnd)
{
    AcquireSRWLockShared(&class_resource_lock);
    const BOOL any=class_backgrounds;
    ReleaseSRWLockShared(&class_resource_lock);
    WCHAR name[256];
    if (!any || !GetClassNameW(hwnd,name,ARRAY_SIZE(name))) return NULL;
    const struct guest_class_resources *res=find_class_resources(name);
    if (!res || !res->info.hbrBackground) return NULL;
    const UINT_PTR background=(UINT_PTR)res->info.hbrBackground;
    return background<=COLOR_MENUBAR+1 ? GetSysColorBrush(background-1) : res->info.hbrBackground;
}
