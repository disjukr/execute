/* Like Wine's class menu descriptor, keep the registration's instance and
 * an owned copy of a named resource. Class atoms are process-scoped. */
struct guest_class_resources {
    struct guest_class_resources *next;
    ATOM atom;
    WNDCLASSEXW info;
    HICON implicit_icon;
    WCHAR name[];
};

#ifdef _WIN64
static SRWLOCK class_resource_lock;
static void lock_class_resources(void) { AcquireSRWLockExclusive(&class_resource_lock); }
static void unlock_class_resources(void) { ReleaseSRWLockExclusive(&class_resource_lock); }
static void read_lock_class_resources(void) { AcquireSRWLockShared(&class_resource_lock); }
static void read_unlock_class_resources(void) { ReleaseSRWLockShared(&class_resource_lock); }
#else
/* The guest's 32-bit critical section is managed by Wine in the PE32 DLL. */
static CRITICAL_SECTION class_resource_lock={.LockCount=-1};
static void lock_class_resources(void) { EnterCriticalSection(&class_resource_lock); }
static void unlock_class_resources(void) { LeaveCriticalSection(&class_resource_lock); }
#define read_lock_class_resources lock_class_resources
#define read_unlock_class_resources unlock_class_resources
#endif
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
    UINT menu_bytes=0;
    if (string_menu && !(menu_bytes=WideCharToMultiByte(CP_ACP,0,wc->lpszMenuName,-1,NULL,0,NULL,NULL)))
        return NULL;
    struct guest_class_resources *res=HeapAlloc(GetProcessHeap(),0,sizeof(*res)+
        (name_length+menu_length+2)*sizeof(WCHAR)+menu_bytes);
    if (!res) return NULL;
    res->info=*wc;
    res->info.lpszClassName=res->name;
    for (UINT i=0;i<=name_length;i++) res->name[i]=wc->lpszClassName[i];
    if (string_menu) {
        WCHAR *menu=res->name+name_length+1;
        for (UINT i=0;i<=menu_length;i++) menu[i]=wc->lpszMenuName[i];
        res->info.lpszMenuName=menu;
        /* GetClassInfoExA returns the class-owned ANSI string immediately after its wide copy. */
        if (!WideCharToMultiByte(CP_ACP,0,menu,-1,(char *)(menu+menu_length+1),menu_bytes,NULL,NULL)) {
            HeapFree(GetProcessHeap(),0,res);
            return NULL;
        }
    }
    return res;
}

/* Like Wine's class->icon_internal, the generated icon is class-owned.
 * GCLP_HICONSM reads it, but SetClassLongPtr returns the former explicit
 * handle only. Preserve the caller's last error if no copy can be made. */
static HICON small_class_icon(const WNDCLASSEXW *info)
{
    if (!info->hIcon || info->hIconSm) return NULL;
    DWORD error=GetLastError();
    HICON icon=CopyImage(info->hIcon,IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),
                         GetSystemMetrics(SM_CYSMICON),0);
    SetLastError(error);
    return icon;
}

static void remember_class_resources(struct guest_class_resources *res,ATOM atom)
{
    res->atom=atom;
    res->implicit_icon=small_class_icon(&res->info);
    lock_class_resources();
    res->next=class_resource_list;
    class_resource_list=res;
    if (res->info.hbrBackground) class_backgrounds=TRUE;
    unlock_class_resources();
}

static struct guest_class_resources *find_class_resources(LPCWSTR name)
{
    if (!name) return NULL;
    struct guest_class_resources *found=NULL;
    read_lock_class_resources();
    for (struct guest_class_resources *res=class_resource_list;res;res=res->next) {
        if (IS_INTRESOURCE(name) ? res->atom!=(UINT_PTR)name :
            CompareStringOrdinal(res->name,-1,name,-1,TRUE)!=CSTR_EQUAL) continue;
        found=res;
        break;
    }
    read_unlock_class_resources();
    return found;
}

/* Never hold the class lock across guest callbacks. The class name and
 * menu strings remain valid even if a callback changes the class. */
static WNDCLASSEXW read_class_info(const struct guest_class_resources *res)
{
    read_lock_class_resources();
    WNDCLASSEXW info=res->info;
    if (!info.hIconSm) info.hIconSm=res->implicit_icon;
    read_unlock_class_resources();
    return info;
}

/* Keep the class-sized bytes in the owning process from WM_NCCREATE
 * through WM_NCDESTROY. Never hold the lock across a window callback. */
struct window_extra {
    struct window_extra *next;
    HWND hwnd;
    UINT size;
    BYTE bytes[];
};
static struct window_extra *window_extras;

static BOOL allocate_window_extra(HWND hwnd,LPCWSTR name)
{
    const struct guest_class_resources *res=find_class_resources(name);
    if (!res || !res->info.cbWndExtra) return TRUE;
    struct window_extra *entry=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*entry)+res->info.cbWndExtra);
    if (!entry) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    entry->hwnd=hwnd;
    entry->size=res->info.cbWndExtra;
    lock_class_resources();
    entry->next=window_extras;
    window_extras=entry;
    unlock_class_resources();
    return TRUE;
}

static void free_window_extra(HWND hwnd)
{
    lock_class_resources();
    struct window_extra **link=&window_extras;
    while (*link && (*link)->hwnd!=hwnd) link=&(*link)->next;
    struct window_extra *entry=*link;
    if (entry) *link=entry->next;
    unlock_class_resources();
    if (entry) HeapFree(GetProcessHeap(),0,entry);
}

static BOOL extra_window_long(HWND hwnd,INT offset,ULONG_PTR *value,UINT width,BOOL write)
{
    lock_class_resources();
    struct window_extra *entry=window_extras;
    while (entry && entry->hwnd!=hwnd) entry=entry->next;
    if (entry) {
        ULONG_PTR previous=0;
        if (width>entry->size || (UINT)offset>entry->size-width) SetLastError(ERROR_INVALID_INDEX);
        else {
            for (UINT i=0;i<width;i++) {
                previous|=(ULONG_PTR)entry->bytes[offset+i]<<(8*i);
                if (write) entry->bytes[offset+i]=(BYTE)(*value>>(8*i));
            }
        }
        *value=previous;
    }
    unlock_class_resources();
    return entry!=NULL;
}

#ifdef _WIN64
static BOOL class_menu_resource(LPCWSTR name,HINSTANCE *module,LPCWSTR *resource)
{
    const struct guest_class_resources *res=find_class_resources(name);
    if (!res) return FALSE;
    WNDCLASSEXW info=read_class_info(res);
    if (!info.lpszMenuName) return FALSE;
    *module=info.hInstance;
    *resource=info.lpszMenuName;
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
    if (!res) return NULL;
    HBRUSH brush=read_class_info(res).hbrBackground;
    const UINT_PTR background=(UINT_PTR)brush;
    return brush && background<=COLOR_MENUBAR+1 ? GetSysColorBrush(background-1) : brush;
}
#endif

static struct guest_class_resources *get_window_class(HWND hwnd)
{
    DWORD pid=0;
    if (!GetWindowThreadProcessId(hwnd,&pid)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (pid!=GetCurrentProcessId()) { SetLastError(ERROR_ACCESS_DENIED); return 0; }
    WCHAR class_name[256];
    if (!GetClassNameW(hwnd,class_name,ARRAYSIZE(class_name))) return 0;
    struct guest_class_resources *res=find_class_resources(class_name);
    if (!res) SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
    return res;
}

ULONG_PTR WINAPI GetClassLongPtrW(HWND hwnd,INT offset)
{
    const struct guest_class_resources *res=get_window_class(hwnd);
    if (!res) return 0;
    const WNDCLASSEXW info=read_class_info(res),*value=&info;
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

static ULONG_PTR ansi_class_value(INT offset,ULONG_PTR value)
{
    if (offset!=GCLP_MENUNAME || IS_INTRESOURCE(value)) return value;
    LPCWSTR menu=(LPCWSTR)value;
    return (ULONG_PTR)(menu+class_resource_length(menu,32768)+1);
}

ULONG_PTR WINAPI GetClassLongPtrA(HWND hwnd,INT offset)
{
    return ansi_class_value(offset,GetClassLongPtrW(hwnd,offset));
}

/* As in Wine user32/class.c, make both representations before publishing a
 * new menu. Callers may keep the returned pointer across message dispatch. */
static LPCWSTR copy_class_menu(LONG_PTR value,BOOL ansi)
{
    if (IS_INTRESOURCE(value)) return (LPCWSTR)value;
    INT wide=ansi ? MultiByteToWideChar(CP_ACP,0,(LPCSTR)value,-1,NULL,0) :
                    (INT)class_resource_length((LPCWSTR)value,32768)+1;
    if (wide<=0 || wide>32768) return NULL;
    INT bytes=ansi ? lstrlenA((LPCSTR)value)+1 :
                    WideCharToMultiByte(CP_ACP,0,(LPCWSTR)value,-1,NULL,0,NULL,NULL);
    if (bytes<=0) return NULL;
    WCHAR *menu=HeapAlloc(GetProcessHeap(),0,wide*sizeof(WCHAR)+bytes);
    if (!menu) return NULL;
    char *narrow=(char *)(menu+wide);
    if (ansi) {
        if (!MultiByteToWideChar(CP_ACP,0,(LPCSTR)value,-1,menu,wide)) goto failed;
        for (INT i=0;i<bytes;i++) narrow[i]=((LPCSTR)value)[i];
    } else {
        for (INT i=0;i<wide;i++) menu[i]=((LPCWSTR)value)[i];
        if (!WideCharToMultiByte(CP_ACP,0,menu,-1,narrow,bytes,NULL,NULL)) goto failed;
    }
    return menu;
failed:
    HeapFree(GetProcessHeap(),0,menu);
    return NULL;
}

static ULONG_PTR set_class_long(HWND hwnd,INT offset,LONG_PTR value,BOOL ansi)
{
    struct guest_class_resources *res=get_window_class(hwnd);
    if (!res) return 0;
    if (offset==GCLP_MENUNAME && value) {
        value=(LONG_PTR)copy_class_menu(value,ansi);
        if (!value) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    }
    WNDCLASSEXW *wc=&res->info;
    ULONG_PTR old=0;
    HICON retired=NULL;
    lock_class_resources();
    switch (offset) {
    case GCL_STYLE:
        old=wc->style;
        wc->style=(UINT)value;
        break;
    case GCLP_WNDPROC:
        old=WindowStyleLong(hwnd,offset,value,ansi ? WINDOW_LONG_CLASS_PROC_A : WINDOW_LONG_CLASS_PROC_W);
        if (old) wc->lpfnWndProc=(WNDPROC)value;
        break;
    case GCLP_HBRBACKGROUND:
        old=(ULONG_PTR)wc->hbrBackground;
        wc->hbrBackground=(HBRUSH)value;
        if (value) class_backgrounds=TRUE;
        break;
    case GCLP_HCURSOR:
        old=(ULONG_PTR)wc->hCursor;
        wc->hCursor=(HCURSOR)value;
        set_class_cursor(res->atom,wc->hCursor);
        break;
    case GCLP_HICON:
    case GCLP_HICONSM: {
        HICON *icon=offset==GCLP_HICON ? &wc->hIcon : &wc->hIconSm;
        old=(ULONG_PTR)*icon;
        *icon=(HICON)value;
        if (res->implicit_icon!=wc->hIcon && res->implicit_icon!=wc->hIconSm)
            retired=res->implicit_icon;
        res->implicit_icon=small_class_icon(wc);
        set_class_icons(res->atom,wc->hIconSm,wc->hIcon);
        break;
    }
    case GCLP_HMODULE:
        old=(ULONG_PTR)wc->hInstance;
        wc->hInstance=(HINSTANCE)value;
        break;
    case GCLP_MENUNAME:
        old=(ULONG_PTR)wc->lpszMenuName;
        wc->lpszMenuName=(LPCWSTR)value;
        break;
    default:
        SetLastError(ERROR_INVALID_INDEX);
        break;
    }
    unlock_class_resources();
    if (retired) DestroyIcon(retired);
    return ansi ? ansi_class_value(offset,old) : old;
}

ULONG_PTR WINAPI SetClassLongPtrW(HWND hwnd,INT offset,LONG_PTR value)
{
    return set_class_long(hwnd,offset,value,FALSE);
}
ULONG_PTR WINAPI SetClassLongPtrA(HWND hwnd,INT offset,LONG_PTR value)
{
    return set_class_long(hwnd,offset,value,TRUE);
}

#ifdef _WIN64
DWORD WINAPI GetClassLongA(HWND hwnd,INT offset) { return GetClassLongPtrA(hwnd,offset); }
DWORD WINAPI GetClassLongW(HWND hwnd,INT offset) { return GetClassLongPtrW(hwnd,offset); }
DWORD WINAPI SetClassLongA(HWND hwnd,INT offset,LONG value) { return SetClassLongPtrA(hwnd,offset,value); }
DWORD WINAPI SetClassLongW(HWND hwnd,INT offset,LONG value) { return SetClassLongPtrW(hwnd,offset,value); }
#endif
