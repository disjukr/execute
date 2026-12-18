/* Guest-side menu storage consumed by the surface driver at window creation. */
struct display_menu_item {
    struct display_menu_item *next;
    HMENU submenu;
    WCHAR *text;
    UINT id, flags;
    WCHAR *replacement_text;
    ULONG_PTR data;
};
struct display_menu {
    struct display_menu_item *first, *last;
    HWND system_owner;
    MENUINFO info;
};
static BOOL publish_system_menu(struct display_menu *menu);
static void clear_system_menu(struct display_menu *menu);
#define GET_WORD(p) (*(const WORD *)(p))
#define GET_DWORD(p) (*(const DWORD *)(p))
#define TRACE(...) ((void)0)
#define ERR(...) ((void)0)
#define WARN(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
static int menu_strlen(LPCWSTR s) { int n=0; while (s[n]) ++n; return n; }
#define lstrlenW menu_strlen
static HMENU NtUserCreateMenu(void)
{
    return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(struct display_menu));
}
#define NtUserCreatePopupMenu NtUserCreateMenu
static BOOL NtUserDestroyMenu(HMENU handle)
{
    struct display_menu *menu=(void *)handle;
    if (!menu) return FALSE;
    struct display_menu_item *item=menu->first;
    while (item) {
        struct display_menu_item *next=item->next;
        if (item->submenu) NtUserDestroyMenu(item->submenu);
        if (item->replacement_text) HeapFree(GetProcessHeap(),0,item->replacement_text);
        HeapFree(GetProcessHeap(),0,item);
        item=next;
    }
    return HeapFree(GetProcessHeap(),0,menu);
}
BOOL WINAPI DestroyMenu(HMENU menu)
{
    if (!menu || !HeapValidate(GetProcessHeap(),0,menu)) return FALSE;
    clear_system_menu((struct display_menu *)menu);
    return NtUserDestroyMenu(menu);
}
BOOL WINAPI AppendMenuW(HMENU handle,UINT flags,UINT_PTR id,LPCWSTR text)
{
    struct display_menu *menu=(void *)handle;
    if (!menu || (flags&(MF_OWNERDRAW|MF_BITMAP))) return FALSE;
    UINT len=text ? menu_strlen(text)+1 : 0;
    struct display_menu_item *item=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*item)+len*sizeof(WCHAR));
    if (!item) return FALSE;
    if (text) {
        item->text=(WCHAR *)(item+1);
        for (UINT i=0;i<len;i++) item->text[i]=text[i];
    }
    item->flags=flags;
    if (flags&MF_POPUP) item->submenu=(HMENU)id;
    else item->id=(UINT)id;
    if (menu->last) menu->last->next=item;
    else menu->first=item;
    menu->last=item;
    publish_system_menu(menu);
    return TRUE;
}
static BOOL append_resource_item(HMENU menu,UINT pos,BOOL by_pos,const MENUITEMINFOW *m)
{
    return AppendMenuW(menu,m->fType|m->fState,(m->fMask&MIIM_SUBMENU) ? (UINT_PTR)m->hSubMenu : m->wID,m->dwTypeData);
}
#define InsertMenuItemW append_resource_item
