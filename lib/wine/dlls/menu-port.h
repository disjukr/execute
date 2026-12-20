/* Guest-side menu storage consumed by the surface driver at window creation. */
struct display_menu_item {
    struct display_menu_item *next;
    HMENU submenu;
    WCHAR *text;
    UINT id, flags;
    WCHAR *replacement_text;
    ULONG_PTR data;
    HBITMAP bitmap,checked,unchecked;
};
struct display_menu {
    struct display_menu_item *first, *last;
    HWND system_owner;
    MENUINFO info;
    struct display_menu *self;
    struct display_menu *system_peer;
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
    struct display_menu *menu=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*menu));
    if (menu) menu->self=menu;
    return (HMENU)menu;
}
#define NtUserCreatePopupMenu NtUserCreateMenu
static BOOL NtUserDestroyMenu(HMENU handle)
{
    struct display_menu *menu=(void *)handle;
    if (!menu) return FALSE;
    /* GetMenuBarInfo exposes the one-entry parent of GetSystemMenu.
     * Either handle can be destroyed, including after RemoveMenu. */
    struct display_menu *peer=menu->system_peer;
    if (peer) {
        peer->system_peer=menu->system_peer=NULL;
        if (menu->system_owner) {
            for (struct display_menu_item *entry=peer->first;entry;entry=entry->next)
                if (entry->submenu==handle) entry->submenu=NULL;
            NtUserDestroyMenu((HMENU)peer);
        }
    }
    clear_system_menu(menu);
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
    return NtUserDestroyMenu(menu);
}
static BOOL append_resource_item(HMENU menu,UINT pos,BOOL by_pos,const MENUITEMINFOW *m)
{
    return AppendMenuW(menu,m->fType|m->fState,(m->fMask&MIIM_SUBMENU) ? (UINT_PTR)m->hSubMenu : m->wID,m->dwTypeData);
}
#define InsertMenuItemW append_resource_item
