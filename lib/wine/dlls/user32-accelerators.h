/* Compact USER accelerator objects.
 * The API behavior follows Wine win32u/menu.c's NtUser{Create,Copy,Destroy}AcceleratorTable.
 * Use a process-private table instead of exporting a Wine USER handle service. */
enum { ACCELERATOR_COUNT_MAX=32767 }; /* Win32 CreateAcceleratorTableW */
#ifdef _WIN64
#define ACCELERATOR_SERIAL_BITS 31
#define ACCELERATOR_PROCESS_MASK UINT32_MAX
#else
#define ACCELERATOR_SERIAL_BITS 16
#define ACCELERATOR_PROCESS_MASK 0x7fffu
#endif
#define ACCELERATOR_HANDLE_FLAG ((UINT_PTR)1<<(sizeof(UINT_PTR)*8-1))
#define ACCELERATOR_SERIAL_MAX (((UINT_PTR)1<<ACCELERATOR_SERIAL_BITS)-1)

struct accelerator_table {
    struct accelerator_table *next;
    UINT_PTR handle;
    SIZE_T refs;
    INT count;
    ACCEL items[];
};

static struct accelerator_table *accelerator_tables;
static unsigned accelerator_serial;
static unsigned accelerator_table_lock;

static void lock_accelerator_tables(void)
{
    /* No guest callbacks, allocations, or caller memory accesses inside this lock. */
    while (__atomic_exchange_n(&accelerator_table_lock,1,__ATOMIC_ACQUIRE))
        __builtin_ia32_pause();
}

static void unlock_accelerator_tables(void)
{
    __atomic_store_n(&accelerator_table_lock,0,__ATOMIC_RELEASE);
}

static UINT_PTR accelerator_namespace(void)
{
    /* Cookies are scalar, not guest addresses or HWNDs. A child cannot
     * look up this parent's cookie even if it creates the same table first. */
    return ACCELERATOR_HANDLE_FLAG | (((UINT_PTR)GetCurrentProcessId()&ACCELERATOR_PROCESS_MASK)<<ACCELERATOR_SERIAL_BITS);
}

static struct accelerator_table **find_accelerator(UINT_PTR handle)
{
    struct accelerator_table **link=&accelerator_tables;
    while (*link && (*link)->handle!=handle) link=&(*link)->next;
    return link;
}

static struct accelerator_table *acquire_accelerator(HACCEL handle)
{
    if (((UINT_PTR)handle & ~(UINT_PTR)ACCELERATOR_SERIAL_MAX)!=accelerator_namespace()) return NULL;

    lock_accelerator_tables();
    struct accelerator_table *table=*find_accelerator((UINT_PTR)handle);
    if (table) ++table->refs;
    unlock_accelerator_tables();
    return table;
}

static void free_accelerator(struct accelerator_table *table)
{
    if (table) HeapFree(GetProcessHeap(),0,table);
}

static void release_accelerator(struct accelerator_table *table)
{
    lock_accelerator_tables();
    BOOL free_table=!--table->refs;
    unlock_accelerator_tables();
    if (free_table) free_accelerator(table);
}

HACCEL WINAPI CreateAcceleratorTableW(LPACCEL input,INT count)
{
    if (!input || count<1 || count>ACCELERATOR_COUNT_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    struct accelerator_table *table=HeapAlloc(GetProcessHeap(),0,sizeof(*table)+count*sizeof(ACCEL));
    if (!table) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    table->count=count;
    table->refs=1; /* the table list owns a reference until Destroy */
    for (INT i=0;i<count;++i) {
        table->items[i].fVirt=input[i].fVirt;
        table->items[i].key=input[i].key;
        table->items[i].cmd=input[i].cmd;
    }

    UINT_PTR handle=accelerator_namespace();
    lock_accelerator_tables();
    if (accelerator_serial<ACCELERATOR_SERIAL_MAX) {
        handle|=++accelerator_serial;
        table->handle=handle;
        table->next=accelerator_tables;
        accelerator_tables=table;
    } else handle=0; /* do not recycle a destroyed handle */
    unlock_accelerator_tables();

    if (!handle) {
        free_accelerator(table);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    }
    return (HACCEL)handle;
}

INT WINAPI CopyAcceleratorTableW(HACCEL source,LPACCEL output,INT count)
{
    if (output && count<=0) return 0;
    struct accelerator_table *table=acquire_accelerator(source);
    if (!table) return 0;

    if (!output || count>table->count) count=table->count;
    if (output) {
        /* Like Wine, only write these three fields, preserve struct padding
         * and the destination tail, and clear the resource terminator bit. */
        for (INT i=0;i<count;++i) {
            output[i].fVirt=table->items[i].fVirt & 0x7f;
            output[i].key=table->items[i].key;
            output[i].cmd=table->items[i].cmd;
        }
    }
    release_accelerator(table);
    return count;
}

BOOL WINAPI DestroyAcceleratorTable(HACCEL handle)
{
    if (((UINT_PTR)handle & ~(UINT_PTR)ACCELERATOR_SERIAL_MAX)!=accelerator_namespace()) return FALSE;

    lock_accelerator_tables();
    struct accelerator_table **link=find_accelerator((UINT_PTR)handle);
    struct accelerator_table *table=*link;
    if (table) *link=table->next;
    unlock_accelerator_tables();
    if (!table) return FALSE;
    release_accelerator(table);
    return TRUE;
}

/* Match only same-thread Unicode windows with a dispatchable procedure. */
static WNDPROC accelerator_target(HWND hwnd,HMENU *menu)
{
    *menu=NULL;
#ifndef _WIN64
    if (!IsWindow(hwnd)) return NULL;
    LONG style=GetWindowLongW(hwnd,GWL_STYLE);
    if ((style&(WS_CHILD|WS_DISABLED|WS_MINIMIZE)) || !(style&WS_VISIBLE)) return NULL;
    return window_procedure(hwnd);
#else
    if (IsWindowInDestroy(hwnd)) return NULL;
    WNDPROC proc;
    BOOL ansi;
    if (!caption_target(hwnd,&proc,&ansi,TRUE) || ansi) return NULL;

    const LONG style=GetWindowLongW(hwnd,GWL_STYLE);
    if (style & (WS_CHILD | WS_DISABLED | WS_MINIMIZE) ||
        !(style & WS_VISIBLE) || GetAncestor(hwnd,GA_ROOT)!=hwnd)
        return NULL;

    const HDC dc=DisplayWindowDC(hwnd);
    if (!dc) return NULL;
    *menu=DisplayMenu(dc);

    GUITHREADINFO thread={sizeof(thread)};
    if (!GetGUIThreadInfo(GetCurrentThreadId(),&thread) || thread.hwndCapture ||
        thread.hwndMenuOwner || (thread.flags & (GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE | GUI_INMOVESIZE)))
        return NULL;
    return proc;
#endif
}

#ifdef _WIN64
/* Index the popup in its immediate parent, including nested submenus.
 * Do not keep a pointer to a menu entry across application callbacks. */
static HMENU accelerator_item(HMENU handle,WORD command,UINT *position,UINT depth)
{
    if (!handle || depth>30 || !HeapValidate(GetProcessHeap(),0,handle)) return NULL;
    const struct display_menu *menu=(const void *)handle;
    UINT index=0;
    for (const struct display_menu_item *item=menu->first;item;item=item->next,++index) {
        if (!item->submenu) {
            if (item->id==command && !(item->flags&MF_SEPARATOR)) return handle;
            continue;
        }
        HMENU child=accelerator_item(item->submenu,command,position,depth+1);
        if (child) {
            if (child==item->submenu) *position=index;
            return child;
        }
    }
    return NULL;
}

static BOOL accelerator_menu_current(HWND hwnd,WNDPROC proc,HMENU menu,BOOL system)
{
    HMENU current;
    return accelerator_target(hwnd,&current)==proc &&
           (system ? lookup_system_menu(hwnd) : current)==menu &&
           HeapValidate(GetProcessHeap(),0,menu);
}
#endif

INT WINAPI TranslateAcceleratorW(HWND hwnd,HACCEL handle,LPMSG msg)
{
    if (!hwnd || !msg) return 0;
    const UINT message=msg->message;
    const WPARAM key=msg->wParam;
    const BOOL character=message==WM_CHAR || message==WM_SYSCHAR;
    if ((!character && message!=WM_KEYDOWN && message!=WM_SYSKEYDOWN) || key>UINT16_MAX) return 0;

    HMENU menu;
    const WNDPROC proc=accelerator_target(hwnd,&menu);
    if (!proc) return 0;

    struct accelerator_table *table=acquire_accelerator(handle);
    if (!table) return 0;
    /* Queries observe Wine's guest input queue, never host key state. */
    BYTE modifiers=0;
    if (GetKeyState(VK_CONTROL) & 0x8000) modifiers|=FCONTROL;
    if (GetKeyState(VK_SHIFT) & 0x8000) modifiers|=FSHIFT;
    if (GetKeyState(VK_MENU) & 0x8000) modifiers|=FALT;
    const WORD vk=(WORD)key;

    BOOL match=FALSE;
    WORD command=0;
    for (INT i=0;i<table->count;++i) {
        const ACCEL *item=&table->items[i];
        if (item->key!=vk) continue;
        if (character) {
            if ((item->fVirt&FVIRTKEY) || ((item->fVirt^modifiers)&FALT)) continue;
        } else if (item->fVirt&FVIRTKEY) {
            if ((item->fVirt&(FCONTROL|FSHIFT|FALT))!=modifiers) continue;
        } else if (!(item->fVirt&FALT) || (msg->lParam&0x21000000)!=0x20000000) continue;
        match=TRUE;
        command=item->cmd;
        break;
    }
    /* WndProc can re-enter this API or destroy its own table/window. */
    release_accelerator(table);
    if (!match) return 0;
#ifdef _WIN64
    /* Wine looks in the system menu first. Shortcuts with no corresponding
     * menu item still send WM_COMMAND, including on a WS_SYSMENU frame. */
    UINT position=0;
    HMENU sys=command>=0xf000 ? GetSystemMenu(hwnd,FALSE) : lookup_system_menu(hwnd);
    BOOL system=accelerator_item(sys,command,&position,0)!=NULL;
    if (system) menu=sys;
    if (system || accelerator_item(menu,command,&position,0)) {
        /* Like Wine, initialize the menu and then test the current item.
         * An accelerator for a disabled command is consumed without firing. */
        proc(hwnd,WM_INITMENU,(WPARAM)menu,0);
        if (!accelerator_menu_current(hwnd,proc,menu,system)) return 1;
        HMENU popup=accelerator_item(menu,command,&position,0);
        if (!popup) return 1;
        if (popup!=menu) {
            proc(hwnd,WM_INITMENUPOPUP,(WPARAM)popup,MAKELPARAM(position,system));
            if (!accelerator_menu_current(hwnd,proc,menu,system)) return 1;
        }
        const struct display_menu_item *item=find_item(menu,command,MF_BYCOMMAND);
        if (!item || (item->flags&(MF_SEPARATOR|MF_DISABLED|MF_GRAYED))) return 1;
        if (system) {
            proc(hwnd,WM_SYSCOMMAND,command,0x10000);
            return 1;
        }
    }
#endif
    proc(hwnd,WM_COMMAND,MAKEWPARAM(command,1),0);
    return 1;
}
