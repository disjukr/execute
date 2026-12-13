/* Wine's menu semantics over the compact guest menu list. */
static struct display_menu *checked_menu(HMENU handle)
{
    if (handle && HeapValidate(GetProcessHeap(),0,handle)) return (struct display_menu *)handle;
    SetLastError(ERROR_INVALID_MENU_HANDLE);
    return NULL;
}

BOOL WINAPI SetMenuDefaultItem(HMENU handle,UINT item,UINT by_position)
{
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return FALSE;
    BOOL found=item==UINT_MAX;
    UINT position=0;
    for (struct display_menu_item *entry=menu->first;entry;entry=entry->next,++position) {
        const BOOL match=item!=UINT_MAX && (by_position ? position==item : entry->id==item);
        if (match) found=TRUE;
        UINT flags=(entry->flags & ~MFS_DEFAULT) | (match ? MFS_DEFAULT : 0);
        if (flags!=entry->flags) {
            entry->flags=flags;
            GuiRequest(NULL,GUI_MENU_ITEM_STATE,flags,(unsigned *)entry);
        }
    }
    publish_system_menu(menu);
    return found;
}

UINT WINAPI GetMenuDefaultItem(HMENU handle,UINT by_position,UINT flags)
{
    const struct display_menu *menu=checked_menu(handle);
    if (!menu) return UINT_MAX;
    UINT position=0;
    for (const struct display_menu_item *item=menu->first;item;item=item->next,++position) {
        if (!(item->flags&MFS_DEFAULT)) continue;
        if (!(flags&GMDI_USEDISABLED) && (item->flags&MFS_DISABLED)) break;
        if (item->submenu && (flags&GMDI_GOINTOPOPUPS)) {
            UINT child=GetMenuDefaultItem(item->submenu,by_position,flags);
            if (child!=UINT_MAX) return child;
        }
        return by_position ? position : item->id;
    }
    return UINT_MAX;
}

static void copy_menu_info(void *out,const void *in,SIZE_T size)
{
    for (SIZE_T i=0;i<size;++i) ((BYTE *)out)[i]=((const BYTE *)in)[i];
}
static BOOL apply_menu_item_info(HMENU handle,UINT item,UINT flags,UINT operation,MENUITEMINFOW *info,void *unused)
{
    const UINT type=MFT_SEPARATOR|MFT_MENUBREAK|MFT_MENUBARBREAK|MFT_RADIOCHECK|MFT_RIGHTJUSTIFY|MFT_RIGHTORDER;
    const UINT state=MFS_DISABLED|MFS_CHECKED|MFS_HILITE|MFS_DEFAULT;
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return FALSE;
    struct display_menu_item *entry=find_item(handle,item,flags);
    if (!entry) {
        SetLastError(ERROR_MENU_ITEM_NOT_FOUND);
        return FALSE;
    }
    if ((info->fMask & ~(MIIM_STATE|MIIM_ID|MIIM_SUBMENU|MIIM_DATA|MIIM_STRING|MIIM_FTYPE|MIIM_TYPE)) ||
        ((info->fMask&MIIM_FTYPE) && (info->fType&~type)) ||
        ((info->fMask&MIIM_SUBMENU) && info->hSubMenu!=entry->submenu)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    WCHAR *text=NULL;
    if ((info->fMask&MIIM_STRING) && info->dwTypeData) {
        UINT count=menu_strlen(info->dwTypeData)+1;
        text=HeapAlloc(GetProcessHeap(),0,count*sizeof(WCHAR));
        if (!text) {
            SetLastError(ERROR_OUTOFMEMORY);
            return FALSE;
        }
        copy_menu_info(text,info->dwTypeData,count*sizeof(WCHAR));
    }
    if (info->fMask&MIIM_STRING) {
        if (entry->replacement_text) HeapFree(GetProcessHeap(),0,entry->replacement_text);
        entry->text=entry->replacement_text=text;
    }
    if (info->fMask&MIIM_ID) entry->id=info->wID;
    if (info->fMask&MIIM_DATA) entry->data=info->dwItemData;
    if (info->fMask&MIIM_STATE) entry->flags=(entry->flags&~state)|(info->fState&state);
    if (info->fMask&MIIM_FTYPE) entry->flags=(entry->flags&~type)|(info->fType&type);
    GuiRequest(NULL,GUI_MENU_ITEM_STATE,0x80000000u,(unsigned *)entry);
    publish_system_menu(menu);
    return TRUE;
}

#define memcpy copy_menu_info
#define IS_STRING_ITEM(type) (!(type & (MFT_SEPARATOR|MFT_BITMAP|MFT_OWNERDRAW)))
#define NtUserThunkedMenuItemInfo apply_menu_item_info
#define NtUserSetMenuItemInfo 0
#include "wine-user32-menu-items.inc"
#undef NtUserSetMenuItemInfo
#undef NtUserThunkedMenuItemInfo
#undef IS_STRING_ITEM
#undef memcpy
