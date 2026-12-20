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

INT WINAPI GetMenuItemCount(HMENU handle)
{
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return -1;
    INT count=0;
    for (struct display_menu_item *it=menu->first;it;it=it->next) ++count;
    return count;
}

static BOOL menu_contains(struct display_menu *root,struct display_menu *child,UINT depth)
{
    if (root==child || depth>=30) return TRUE;
    for (struct display_menu_item *it=root->first;it;it=it->next)
        if (it->submenu && menu_contains((void *)it->submenu,child,depth+1)) return TRUE;
    return FALSE;
}

static void menu_info_copy(MENUINFO *dst,const MENUINFO *src,UINT mask)
{
    if (mask&MIM_STYLE) dst->dwStyle=src->dwStyle;
    if (mask&MIM_BACKGROUND) dst->hbrBack=src->hbrBack;
    if (mask&MIM_MAXHEIGHT) dst->cyMax=src->cyMax;
    if (mask&MIM_HELPID) dst->dwContextHelpID=src->dwContextHelpID;
    if (mask&MIM_MENUDATA) dst->dwMenuData=src->dwMenuData;
}
BOOL WINAPI SetMenuInfo(HMENU handle,const MENUINFO *info)
{
    if (!info || info->cbSize!=sizeof(*info)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return FALSE;
    menu_info_copy(&menu->info,info,info->fMask);
    if (info->fMask&MIM_APPLYTOSUBMENUS)
        for (struct display_menu_item *it=menu->first;it;it=it->next)
            if (it->submenu && !SetMenuInfo(it->submenu,info)) return FALSE;
    return TRUE;
}
BOOL WINAPI GetMenuInfo(HMENU handle,MENUINFO *info)
{
    if (!info || info->cbSize!=sizeof(*info)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return FALSE;
    menu_info_copy(info,&menu->info,info->fMask);
    return TRUE;
}

BOOL WINAPI DeleteMenu(HMENU handle,UINT item,UINT flags)
{
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return FALSE;
    UINT pos=0;
    for (struct display_menu_item *it=menu->first;it;it=it->next,++pos) {
        if ((flags&MF_BYPOSITION) ? pos==item : it->id==item) {
            HMENU child=it->submenu;
            if (!RemoveMenu(handle,pos,MF_BYPOSITION)) return FALSE;
            return !child || DestroyMenu(child);
        }
        if (!(flags&MF_BYPOSITION) && it->submenu && DeleteMenu(it->submenu,item,0)) {
            publish_system_menu(menu);
            return TRUE;
        }
    }
    SetLastError(ERROR_MENU_ITEM_NOT_FOUND);
    return FALSE;
}

static void copy_menu_info(void *out,const void *in,SIZE_T size)
{
    for (SIZE_T i=0;i<size;++i) ((BYTE *)out)[i]=((const BYTE *)in)[i];
}
/* Wine's GetMenuItemInfoW handles both MENUITEMINFO structure sizes.
 * The guest menu owns the text, so return a counted copy, never its pointer. */
static BOOL read_menu_item_info(const struct display_menu_item *item,MENUITEMINFOW *info)
{
    if (!item) { SetLastError(ERROR_MENU_ITEM_NOT_FOUND); return FALSE; }
    UINT mask=info->fMask;
    if ((mask&MIIM_TYPE) && (mask&(MIIM_STRING|MIIM_FTYPE|MIIM_BITMAP))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (mask&(MIIM_TYPE|MIIM_FTYPE))
        info->fType=item->flags&(MFT_SEPARATOR|MFT_MENUBREAK|MFT_MENUBARBREAK|MFT_RADIOCHECK|
                                 MFT_RIGHTJUSTIFY|MFT_RIGHTORDER);
    if (mask&MIIM_STATE) {
        info->fState=item->flags&(MFS_DISABLED|MFS_CHECKED|MFS_HILITE|MFS_DEFAULT);
        if (item->flags&MFT_SEPARATOR) info->fState|=MFS_DISABLED;
    }
    if (mask&MIIM_ID) info->wID=item->id;
    if (mask&MIIM_DATA) info->dwItemData=item->data;
    if (mask&MIIM_CHECKMARKS) info->hbmpChecked=info->hbmpUnchecked=NULL;
    if (mask&(MIIM_TYPE|MIIM_BITMAP)) info->hbmpItem=NULL;
    info->hSubMenu=mask&MIIM_SUBMENU ? item->submenu : NULL;
    if ((mask&MIIM_TYPE) && (item->flags&MFT_SEPARATOR)) {
        info->dwTypeData=NULL;
        info->cch=0;
    } else if (mask&(MIIM_TYPE|MIIM_STRING)) {
        UINT len=item->text ? menu_strlen(item->text) : 0;
        if (info->dwTypeData && info->cch) {
            if (len>=info->cch) len=info->cch-1;
            for (UINT i=0;i<len;++i) info->dwTypeData[i]=item->text[i];
            info->dwTypeData[len]=0;
        }
        info->cch=len;
    }
    return TRUE;
}

#define NtUserGetMenuItemInfoW 2
#define NtUserInsertMenuItem 1
#define NtUserSetMenuItemInfo 0
static BOOL apply_menu_item_info(HMENU handle,UINT item,UINT flags,UINT operation,MENUITEMINFOW *info,void *unused)
{
    const UINT type=MFT_SEPARATOR|MFT_MENUBREAK|MFT_MENUBARBREAK|MFT_RADIOCHECK|MFT_RIGHTJUSTIFY|MFT_RIGHTORDER;
    const UINT state=MFS_DISABLED|MFS_CHECKED|MFS_HILITE|MFS_DEFAULT;
    struct display_menu *menu=checked_menu(handle);
    if (!menu) return FALSE;
    if (operation==NtUserGetMenuItemInfoW) return read_menu_item_info(find_item(handle,item,flags),info);
    struct display_menu_item *entry=operation ? NULL : find_item(handle,item,flags);
    if (!operation && !entry) {
        SetLastError(ERROR_MENU_ITEM_NOT_FOUND);
        return FALSE;
    }
    if ((info->fMask & ~(MIIM_STATE|MIIM_ID|MIIM_SUBMENU|MIIM_DATA|MIIM_STRING|MIIM_FTYPE|MIIM_TYPE)) ||
        ((info->fMask&MIIM_FTYPE) && (info->fType&~type))) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if ((info->fMask&MIIM_SUBMENU) && info->hSubMenu) {
        struct display_menu *child=checked_menu(info->hSubMenu);
        if (!child) return FALSE;
        if (menu_contains(child,menu,0)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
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
    if (operation) {
        entry=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*entry));
        if (!entry) {
            if (text) HeapFree(GetProcessHeap(),0,text);
            SetLastError(ERROR_OUTOFMEMORY);
            return FALSE;
        }
        struct display_menu_item **slot=&menu->first;
        for (UINT pos=0;*slot;pos++) {
            if ((flags&MF_BYPOSITION) ? pos==item : (*slot)->id==item) break;
            slot=&(*slot)->next;
        }
        entry->next=*slot;
        *slot=entry;
        if (!entry->next) menu->last=entry;
    }
    if (info->fMask&MIIM_SUBMENU) {
        entry->submenu=info->hSubMenu;
        entry->flags=(entry->flags&~MF_POPUP)|(entry->submenu ? MF_POPUP : 0);
    }
    if (info->fMask&MIIM_STRING) {
        if (entry->replacement_text) HeapFree(GetProcessHeap(),0,entry->replacement_text);
        entry->text=entry->replacement_text=text;
    }
    if (info->fMask&MIIM_ID) entry->id=info->wID;
    if (info->fMask&MIIM_DATA) entry->data=info->dwItemData;
    if (info->fMask&MIIM_STATE) entry->flags=(entry->flags&~state)|(info->fState&state);
    if (info->fMask&MIIM_FTYPE) entry->flags=(entry->flags&~type)|(info->fType&type);
    if (!operation) GuiRequest(NULL,GUI_MENU_ITEM_STATE,0x80000000u,(unsigned *)entry);
    publish_system_menu(menu);
    return TRUE;
}

#define memcpy copy_menu_info
#define IS_STRING_ITEM(type) (!(type & (MFT_SEPARATOR|MFT_BITMAP|MFT_OWNERDRAW)))
#define NtUserThunkedMenuItemInfo apply_menu_item_info
#undef InsertMenuItemW
#include "wine-user32-menu-items.inc"
#undef NtUserGetMenuItemInfoW
#undef NtUserInsertMenuItem
#undef NtUserSetMenuItemInfo
#undef NtUserThunkedMenuItemInfo
#undef IS_STRING_ITEM
#undef memcpy
