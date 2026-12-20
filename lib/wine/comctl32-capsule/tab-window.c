/* Classic GDI adapter for Wine dlls/comctl32/tab.c (LGPL-2.1-or-later). */
#include "wine-control-helpers.h"

#include "wine-tab.inc"

static void TAB_DrawLoneItemInterior(const TAB_INFO *tab,int index)
{
    RECT rect;
    if (TAB_GetItemRect(tab,index,&rect)) InvalidateRect(tab->hwnd,&rect,FALSE);
}

static void TAB_Refresh(const TAB_INFO *tab,HDC dc)
{
    if (!tab->DoRedraw || !dc) return;
    HFONT font=tab->hFont ? tab->hFont : GetStockObject(SYSTEM_FONT);
    HGDIOBJ old=SelectObject(dc,font);
    int mode=SetBkMode(dc,TRANSPARENT);
    for (int i=0;i<tab->uNumItem;++i) {
        RECT rect;
        if (!TAB_GetItemRect(tab,i,&rect)) continue;
        TAB_ITEM *item=TAB_GetItem(tab,i);
        BOOL selected=i==tab->iSelected;
        FillRect(dc,&rect,GetSysColorBrush(COLOR_3DSHADOW));
        InflateRect(&rect,-1,-1);
        FillRect(dc,&rect,GetSysColorBrush(selected ? COLOR_WINDOW : COLOR_BTNFACE));
        if (tab->dwStyle & TCS_OWNERDRAWFIXED) {
            UINT id=GetWindowLongPtrW(tab->hwnd,GWLP_ID);
            DRAWITEMSTRUCT draw={.CtlType=ODT_TAB,.CtlID=id,.itemID=i,.itemAction=ODA_DRAWENTIRE,
                .itemState=selected ? ODS_SELECTED : 0,.hwndItem=tab->hwnd,.hDC=dc,.rcItem=rect};
            copy_bytes(&draw.itemData,item->extra,sizeof(draw.itemData));
            SendMessageW(tab->hwndNotify,WM_DRAWITEM,id,(LPARAM)&draw);
            if (TAB_GetInfoPtr(draw.hwndItem)!=tab) break;
            continue;
        }
        if (tab->himl && item->iImage>=0) {
            int cx,cy;
            if (ImageList_GetIconSize(tab->himl,&cx,&cy)) {
                ImageList_Draw(tab->himl,item->iImage,dc,rect.left+tab->uHItemPadding,
                               (rect.top+rect.bottom-cy)/2,ILD_NORMAL);
                rect.left+=cx+tab->uHItemPadding;
            }
        }
        if (item->pszText)
            DrawTextW(dc,item->pszText,-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
    }
    if (mode) SetBkMode(dc,mode);
    if (old && old!=HGDI_ERROR) SelectObject(dc,old);
}

BOOL register_tab_class(void)
{
    WNDCLASSW cls={.style=CS_GLOBALCLASS|CS_DBLCLKS|CS_HREDRAW|CS_VREDRAW,
                   .lpfnWndProc=TAB_WindowProc,.cbWndExtra=sizeof(TAB_INFO *),
                   .hInstance=GetModuleHandleW(L"comctl32.dll"),.hCursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32512)),
                   .hbrBackground=(HBRUSH)(COLOR_BTNFACE+1),.lpszClassName=WC_TABCONTROLW};
    return RegisterClassW(&cls) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}
