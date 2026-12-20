#include <windows.h>
#include <commctrl.h>
#define CHECK(test, n) if (!(test)) ExitProcess(n)
static HRESULT CALLBACK unsupported(HWND hwnd, UINT code, WPARAM wp, LPARAM lp, LONG_PTR data)
{ return E_NOTIMPL; }

static int activations,double_clicks,returns,list_changes,list_reads,tree_changes,tree_deletes;
static int toolbar_commands;
static int edit_starts,edit_ends,edit_mode;
static WCHAR edited;
static LRESULT CALLBACK control_owner(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_COMMAND && LOWORD(wp)==700) ++toolbar_commands;
    if (msg==WM_NOTIFY) {
        NMHDR *hdr=(NMHDR *)lp;
        if (hdr->code==TVN_SELCHANGEDW) ++tree_changes;
        if (hdr->code==TVN_DELETEITEMW) ++tree_deletes;
        if (hdr->code==NM_DBLCLK) ++double_clicks;
        if (hdr->code==NM_RETURN) ++returns;
        if (hdr->code==LVN_ITEMACTIVATE) {
            NMITEMACTIVATE *item=(NMITEMACTIVATE *)lp;
            CHECK(item->iItem==0 && item->lParam==0x100002233LL && item->uChanged==LVIF_STATE &&
                  (item->uNewState&LVIS_ACTIVATING) && double_clicks+returns==activations+1,110);
            ++activations;
        }
        if (hdr->code==LVN_ITEMCHANGED) ++list_changes;
        if (hdr->code==LVN_BEGINLABELEDITW || hdr->code==LVN_ENDLABELEDITW) {
            LVITEMW *item=&((NMLVDISPINFOW *)hdr)->item;
            CHECK(item->iItem==0 && item->lParam==0x100002233LL &&
                  SendMessageW(hdr->hwndFrom,LVM_GETEDITCONTROL,0,0),165);
            if (hdr->code==LVN_BEGINLABELEDITW) {
                CHECK(item->mask==LVIF_PARAM && !item->pszText,166);
                ++edit_starts;
                return edit_mode==1;
            }
            CHECK(!item->pszText || (item->mask==LVIF_TEXT && item->cchTextMax==MAX_PATH),167);
            ++edit_ends;
            edited=item->pszText ? item->pszText[0] : 0;
            if (edit_mode==3) DestroyWindow(hdr->hwndFrom);
            return edit_mode!=2;
        }
        if (hdr->code==LVN_GETDISPINFOW) {
            LVITEMW *item=&((NMLVDISPINFOW *)lp)->item;
            if (item->mask&LVIF_TEXT) item->pszText=item->iItem==2 ? L"third" : L"other";
            ++list_reads;
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void paint_child(HWND child,COLORREF color)
{
    RECT rect;
    HDC dc=GetDC(child);
    HBRUSH brush=CreateSolidBrush(color);
    CHECK(dc && brush && GetClientRect(child,&rect) && FillRect(dc,&rect,brush) &&
          DeleteObject(brush) && ReleaseDC(child,dc),145);
}

static void expect_child_click(HWND target)
{
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) {
        if (msg.message==WM_LBUTTONDOWN) {
            CHECK(msg.hwnd==target,146);
            return;
        }
        DispatchMessageW(&msg);
    }
    ExitProcess(147);
}

static __declspec(noinline) void check_child_paint(HWND parent)
{
    /* A non-notifying Static receives HTTRANSPARENT. Keep its Z position
     * above both controls and exercise a real browser click through it. */
    HWND cover=CreateWindowExW(0,WC_STATICW,L"cover",WS_VISIBLE|WS_CHILD,
                                10,10,100,40,parent,NULL,NULL,NULL);
    HWND field=CreateWindowExW(WS_EX_TOPMOST,L"crt-control-check",L"",WS_VISIBLE|WS_CHILD,
                                0,0,1,1,parent,NULL,NULL,NULL);
    HWND clipped=CreateWindowExW(0,L"crt-control-check",L"",WS_VISIBLE|WS_CHILD|WS_CLIPSIBLINGS,
                                  0,0,1,1,parent,NULL,NULL,NULL);
    HDWP batch=BeginDeferWindowPos(1);
    CHECK(cover && field && clipped && batch &&
          (batch=DeferWindowPos(batch,field,NULL,20,20,30,20,SWP_NOZORDER)) &&
          (batch=DeferWindowPos(batch,clipped,NULL,60,20,30,20,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER)) &&
          EndDeferWindowPos(batch),142);
    CHECK((GetWindowLongW(field,GWL_EXSTYLE)&WS_EX_TOPMOST) && GetWindow(cover,GW_HWNDNEXT)==field &&
          GetWindow(field,GW_HWNDNEXT)==clipped,153);
    HDC dc=GetDC(field);
    RECT rect={0};
    WCHAR label[]=L"Find:";
    HGDIOBJ old=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    CHECK(dc && old && DrawTextExW(dc,label,5,&rect,DT_CALCRECT|DT_NOCLIP|DT_EDITCONTROL,NULL)>0 &&
          rect.right>0 && rect.bottom>0 && SelectObject(dc,old) && ReleaseDC(field,dc),143);
    UpdateWindow(cover);
    UpdateWindow(field);
    UpdateWindow(clipped);
    paint_child(cover,RGB(255,0,0));
    paint_child(clipped,RGB(0,0,255));
    paint_child(field,RGB(0,255,0));
    CHECK(SetWindowTextW(parent,L"child-painted"),144);
    expect_child_click(field);
    ShowWindow(field,SW_HIDE);
    CHECK(SetWindowTextW(parent,L"child-hidden"),148);
    expect_child_click(parent);
    /* The browser click focused the Static canvas. Hiding that child
     * must leave the parent able to receive the next keyboard event. */
    ShowWindow(cover,SW_HIDE);
    CHECK(SetWindowTextW(parent,L"child-keyboard"),150);
    MSG msg;
    do {
        CHECK(GetMessageW(&msg,NULL,0,0)>0,151);
        DispatchMessageW(&msg);
    } while (msg.message!=WM_KEYDOWN);
    CHECK(msg.hwnd==parent && msg.wParam==VK_F8,152);
    CHECK(DestroyWindow(cover) && DestroyWindow(field) && DestroyWindow(clipped),149);

    /* A child may still have a focused descendant when it is destroyed.
     * The focus moves up through both windows before the handles retire. */
    HWND container=CreateWindowExW(0,L"crt-control-check",NULL,WS_CHILD|WS_VISIBLE,
                                    0,0,100,80,parent,NULL,NULL,NULL);
    HWND nested=CreateWindowExW(0,L"crt-control-check",NULL,WS_CHILD|WS_VISIBLE,
                                 0,0,80,20,container,NULL,NULL,NULL);
    CHECK(container && nested,175);
    SetFocus(nested);
    CHECK(GetFocus()==nested && DestroyWindow(container) && GetFocus()==parent,176);
}

static __declspec(noinline) void check_bars(HWND parent)
{
    HWND band=CreateWindowExW(WS_EX_TOOLWINDOW,REBARCLASSNAMEW,NULL,
        WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN|RBS_VARHEIGHT|CCS_NODIVIDER|CCS_NOPARENTALIGN,
        0,0,480,32,parent,(HMENU)40,NULL,NULL);
    HWND bar=CreateWindowExW(0,TOOLBARCLASSNAMEW,NULL,
        WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|TBSTYLE_FLAT|CCS_NODIVIDER|CCS_NOPARENTALIGN,
        0,0,480,32,band,(HMENU)41,NULL,NULL);
    CHECK(band && bar && GetParent(bar)==band,130);
    const BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=32,
        .biHeight=-16,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,32*16*4,NULL);
    DWORD *pixels=NULL;
    HBITMAP bitmap=CreateDIBSection(NULL,&info,DIB_RGB_COLORS,(void **)&pixels,mapping,0);
    HIMAGELIST icons=ImageList_Create(16,16,ILC_COLOR32,2,0);
    CHECK(mapping && bitmap && pixels && icons,131);
    /* The first tile is XRGB. The second is straight-alpha BGRA and has
     * nonzero RGB under a transparent pixel. Both must be copied by Add. */
    pixels[0]=0x000000ff;
    pixels[16]=0x80ff0000;
    pixels[17]=0x00ffffff;
    CHECK(ImageList_Add(icons,bitmap,NULL)==0 && ImageList_GetImageCount(icons)==2,132);
    pixels[0]=pixels[16]=0;
    CHECK(DeleteObject(bitmap) && CloseHandle(mapping),133);
    HDC dc=GetDC(parent);
    RECT area={0,0,32,16};
    CHECK(dc && FillRect(dc,&area,(HBRUSH)(COLOR_WINDOW+1)) &&
          ImageList_Draw(icons,0,dc,0,0,ILD_NORMAL) && GetPixel(dc,0,0)==RGB(0,0,255) &&
          ImageList_Draw(icons,1,dc,16,0,ILD_NORMAL) && GetPixel(dc,16,0)==RGB(255,127,127) &&
          GetPixel(dc,17,0)==RGB(255,255,255),134);
    CHECK(ImageList_Remove(icons,0) && ImageList_Draw(icons,0,dc,0,0,ILD_NORMAL) &&
          GetPixel(dc,0,0)==RGB(128,0,127) /* blue background */ && ReleaseDC(parent,dc),135);

    TBBUTTON buttons[]={
        {.iBitmap=0,.idCommand=700,.fsState=TBSTATE_ENABLED,.iString=-1},
        {.iBitmap=8,.fsStyle=BTNS_SEP,.iString=-1},
        {.iBitmap=0,.idCommand=701,.fsState=TBSTATE_ENABLED,.iString=-1}
    };
    SendMessageW(bar,TB_BUTTONSTRUCTSIZE,sizeof(TBBUTTON),0);
    SendMessageW(bar,TB_SETPARENT,(WPARAM)parent,0);
    CHECK(!SendMessageW(bar,TB_SETIMAGELIST,0,(LPARAM)icons) &&
          (HIMAGELIST)SendMessageW(bar,TB_GETIMAGELIST,0,0)==icons &&
          SendMessageW(bar,TB_ADDBUTTONSW,1,(LPARAM)buttons) &&
          SendMessageW(bar,TB_ADDBUTTONSW,2,(LPARAM)(buttons+1)) &&
          SendMessageW(bar,TB_BUTTONCOUNT,0,0)==3 && SendMessageW(bar,TB_COMMANDTOINDEX,701,0)==2,136);
    REBARBANDINFOW rb={.cbSize=sizeof(rb),.fMask=RBBIM_STYLE|RBBIM_CHILD|RBBIM_CHILDSIZE,
        .fStyle=RBBS_FIXEDSIZE,.hwndChild=bar,.cxMinChild=120,.cyMinChild=24};
    CHECK(SendMessageW(band,RB_INSERTBANDW,-1,(LPARAM)&rb) &&
          SendMessageW(band,RB_GETBANDCOUNT,0,0)==1 && SendMessageW(band,RB_GETBARHEIGHT,0,0)>=24,137);
    RECT rect;
    CHECK(SendMessageW(bar,TB_GETRECT,700,(LPARAM)&rect) && rect.right>rect.left && rect.bottom>rect.top,138);
    LPARAM point=MAKELPARAM((rect.left+rect.right)/2,(rect.top+rect.bottom)/2);
    SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,point);
    SendMessageW(bar,WM_LBUTTONUP,0,point);
    CHECK(toolbar_commands==1 && SendMessageW(bar,TB_ENABLEBUTTON,700,FALSE) &&
          !SendMessageW(bar,TB_ISBUTTONENABLED,700,0),139);
    SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,point);
    SendMessageW(bar,WM_LBUTTONUP,0,point);
    CHECK(toolbar_commands==1 && SendMessageW(bar,TB_DELETEBUTTON,1,0) &&
          SendMessageW(bar,TB_COMMANDTOINDEX,701,0)==1 && !SendMessageW(bar,TB_DELETEBUTTON,2,0),140);
    CHECK(DestroyWindow(band) && ImageList_Destroy(icons),141);
}

static __declspec(noinline) void check_progress(HWND parent)
{
    HWND bar=CreateWindowExW(0,PROGRESS_CLASSW,L"",WS_CHILD|WS_VISIBLE|PBS_SMOOTH,
                             0,0,260,20,parent,(HMENU)37,0,0);
    PBRANGE range;
    CHECK(bar && SendMessageW(bar,PBM_GETRANGE,FALSE,(LPARAM)&range)==100 &&
          !range.iLow && range.iHigh==100 && SendMessageW(bar,PBM_GETSTEP,0,0)==10,120);
    CHECK(SendMessageW(bar,PBM_SETRANGE32,0,100000)==MAKELONG(0,100) &&
          !SendMessageW(bar,PBM_SETPOS,99995,0) && SendMessageW(bar,PBM_STEPIT,0,0)==99995 &&
          SendMessageW(bar,PBM_GETPOS,0,0)==5,121);
    CHECK(SendMessageW(bar,PBM_DELTAPOS,-30,0)==5 && !SendMessageW(bar,PBM_GETPOS,0,0) &&
          SendMessageW(bar,PBM_SETSTATE,PBST_ERROR,0)==PBST_NORMAL &&
          SendMessageW(bar,PBM_GETSTATE,0,0)==PBST_ERROR,122);
    SendMessageW(bar,PBM_SETBARCOLOR,0,RGB(0,255,45));
    CHECK(SendMessageW(bar,PBM_GETBARCOLOR,0,0)==RGB(0,255,45) && DestroyWindow(bar),123);
}

static __declspec(noinline) void check_list(HWND parent)
{
    HWND list=CreateWindowExW(0,WC_LISTVIEWW,NULL,WS_CHILD|WS_VISIBLE|LVS_REPORT,
                              0,0,450,200,parent,(HMENU)35,0,0);
    CHECK(list,80);
    LVCOLUMNW col={.mask=LVCF_TEXT|LVCF_WIDTH,.pszText=L"Name",.cx=145};
    CHECK(SendMessageW(list,LVM_INSERTCOLUMNW,0,(LPARAM)&col)==0,81);
    col.pszText=L"Size";
    CHECK(SendMessageW(list,LVM_INSERTCOLUMNW,1,(LPARAM)&col)==1,82);
    HWND head=(HWND)SendMessageW(list,LVM_GETHEADER,0,0);
    CHECK(head && GetParent(head)==list && SendMessageW(head,HDM_GETITEMCOUNT,0,0)==2,83);
    LVITEMW row={.mask=LVIF_TEXT|LVIF_PARAM,.pszText=L"\xd55c\xae00.txt",.lParam=0x100002233LL};
    CHECK(SendMessageW(list,LVM_INSERTITEMW,0,(LPARAM)&row)==0 && SendMessageW(list,LVM_GETITEMCOUNT,0,0)==1,84);
    row.iSubItem=1;
    row.pszText=L"5";
    CHECK(SendMessageW(list,LVM_SETITEMTEXTW,0,(LPARAM)&row),85);
    WCHAR label[32];
    row.pszText=label;
    row.cchTextMax=32;
    CHECK(SendMessageW(list,LVM_GETITEMTEXTW,0,(LPARAM)&row)==1 && label[0]=='5' && !label[1],86);
    row.iSubItem=0;
    row.lParam=0;
    CHECK(SendMessageW(list,LVM_GETITEMW,0,(LPARAM)&row) && row.lParam==0x100002233LL && label[0]==0xd55c,87);
    row.stateMask=row.state=LVIS_SELECTED|LVIS_FOCUSED;
    CHECK(SendMessageW(list,LVM_SETITEMSTATE,0,(LPARAM)&row) && list_changes==1 &&
          SendMessageW(list,LVM_GETSELECTEDCOUNT,0,0)==1 &&
          SendMessageW(list,LVM_GETNEXTITEM,-1,LVNI_SELECTED)==0,88);
    RECT r={0};
    CHECK(SendMessageW(list,LVM_GETITEMRECT,0,(LPARAM)&r) && r.top>0 && r.bottom>r.top,89);
    LVHITTESTINFO hit={.pt={154,r.top+1}};
    CHECK(SendMessageW(list,LVM_SUBITEMHITTEST,0,(LPARAM)&hit)==0 && hit.iSubItem==1,90);
    SendMessageW(list,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(40,r.top+1));
    CHECK(double_clicks==1 && activations==1,111);
    SendMessageW(list,WM_KEYDOWN,VK_RETURN,1);
    CHECK(returns==1 && activations==2,112);
    CHECK(SendMessageW(list,LVM_DELETEALLITEMS,0,0) && !SendMessageW(list,LVM_GETITEMCOUNT,0,0) &&
          DestroyWindow(list),91);

    list=CreateWindowExW(0,WC_LISTVIEWW,NULL,WS_CHILD|LVS_REPORT|LVS_OWNERDATA,
                         0,0,400,120,parent,(HMENU)36,0,0);
    CHECK(list && SendMessageW(list,LVM_SETITEMCOUNT,4,0),92);
    CHECK(SendMessageW(list,LVM_GETITEMTEXTW,2,(LPARAM)&row)==5 && label[0]=='t' && list_reads,93);
    CHECK(SendMessageW(list,LVM_SETITEMSTATE,3,(LPARAM)&row) &&
          SendMessageW(list,LVM_GETNEXTITEM,-1,LVNI_SELECTED)==3 &&
          SendMessageW(list,LVM_SETITEMCOUNT,2,0) && !SendMessageW(list,LVM_GETSELECTEDCOUNT,0,0),94);
    CHECK(DestroyWindow(list),95);
}

static __declspec(noinline) void check_label_edit(HWND parent)
{
    HWND list=CreateWindowExW(0,WC_LISTVIEWW,NULL,WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_EDITLABELS,
                              0,0,360,110,parent,(HMENU)37,0,0);
    LVITEMW item={.mask=LVIF_TEXT|LVIF_PARAM,.lParam=0x100002233LL,.pszText=L"test"};
    CHECK(list && !SendMessageW(list,LVM_EDITLABELW,0,0) &&
          !SendMessageW(list,LVM_INSERTITEMW,0,(LPARAM)&item),168);
    edit_mode=1;
    CHECK(!SendMessageW(list,LVM_EDITLABELW,0,0) && edit_starts==1 && !edit_ends &&
          !SendMessageW(list,LVM_GETEDITCONTROL,0,0),169);
    WCHAR label[32];
    item.pszText=label;
    item.cchTextMax=32;
    for (int step=0;step<6;++step) {
        edit_mode=step==1 ? 2 : step==5 ? 3 : 0;
        HWND edit=(HWND)SendMessageW(list,step==2 ? LVM_EDITLABELA : LVM_EDITLABELW,0,0);
        CHECK(edit && GetParent(edit)==list && GetFocus()==edit &&
              SendMessageW(edit,EM_GETLIMITTEXT,0,0)==MAX_PATH-1,170);
        if (!step) CHECK(SendMessageW(edit,EM_GETSEL,0,0)==MAKELONG(0,4),171);
        SendMessageW(edit,WM_CHAR,0xd55c+step,1);
        if (step==4) {
            CHECK(SendMessageW(list,LVM_DELETEITEM,0,0) && !edited && edit_ends==5 &&
                  !SendMessageW(list,LVM_GETEDITCONTROL,0,0),177);
            item.pszText=L"again";
            CHECK(!SendMessageW(list,LVM_INSERTITEMW,0,(LPARAM)&item),178);
            continue;
        }
        if (step==3) { CHECK(SendMessageW(list,LVM_CANCELEDITLABEL,0,0),172); }
        else SendMessageW(edit,WM_KEYDOWN,step ? VK_RETURN : VK_ESCAPE,1);
        CHECK(edit_ends==step+1 && (step ? edited==0xd55c+step : !edited),173);
        if (step==5) break; /* owner destroyed the list in LVN_ENDLABELEDIT */
        CHECK(!SendMessageW(list,LVM_GETEDITCONTROL,0,0) && GetFocus()==list &&
              SendMessageW(list,LVM_GETITEMTEXTW,0,(LPARAM)&item)==(step<2 ? 4 : 1) &&
              label[0]==(step<2 ? 't' : 0xd55c+step),174);
    }
}

static __declspec(noinline) void check_tree(HWND parent)
{
    const DWORD ex_style=WS_EX_STATICEDGE|WS_EX_NOPARENTNOTIFY;
    RECT outer,client;
    POINT origin={0};
    HWND plain=CreateWindowExW(ex_style,L"crt-control-check",NULL,WS_VISIBLE|WS_CHILD,
                               4,6,50,40,parent,NULL,NULL,NULL);
    CHECK(plain && GetClientRect(plain,&client) && client.right==48 && client.bottom==38 &&
          ClientToScreen(plain,&origin) && ScreenToClient(parent,&origin) &&
          origin.x==5 && origin.y==7 && DestroyWindow(plain),154);
    HWND tree=CreateWindowExW(ex_style,WC_TREEVIEWW,L"outline",
                              WS_CHILD|WS_VISIBLE|WS_BORDER|TVS_HASBUTTONS|TVS_LINESATROOT,
                              0,0,0,0,parent,(HMENU)37,0,0);
    CHECK(tree && (GetWindowLongW(tree,GWL_EXSTYLE)&ex_style)==ex_style,100);
    origin=(POINT){0};
    CHECK(GetWindowRect(tree,&outer) && outer.left==outer.right && outer.top==outer.bottom &&
          GetClientRect(tree,&client) && !client.right && !client.bottom &&
          ClientToScreen(tree,&origin) && ScreenToClient(parent,&origin) &&
          origin.x==2 && origin.y==2,155);
    origin=(POINT){0};
    CHECK(SetWindowPos(tree,NULL,6,8,200,160,SWP_NOZORDER|SWP_NOACTIVATE) &&
          GetWindowRect(tree,&outer) && outer.right-outer.left==200 && outer.bottom-outer.top==160 &&
          GetClientRect(tree,&client) && client.right==196 && client.bottom==156 &&
          ClientToScreen(tree,&origin) && ScreenToClient(parent,&origin) &&
          origin.x==8 && origin.y==10,156);
    CHECK(SetWindowTextW(parent,L"tree-insets"),157);
    expect_child_click(tree);
    TVINSERTSTRUCTW add={.hParent=TVI_ROOT,.hInsertAfter=TVI_LAST};
    add.item.mask=TVIF_TEXT|TVIF_PARAM;
    add.item.pszText=L"Folder";
    add.item.lParam=0x1234;
    HTREEITEM root=(HTREEITEM)SendMessageW(tree,TVM_INSERTITEMW,0,(LPARAM)&add);
    CHECK(root && (HTREEITEM)SendMessageW(tree,TVM_GETNEXTITEM,TVGN_ROOT,0)==root,101);
    add.hParent=root;
    add.item.pszText=L"\xd55c\xae00.txt";
    add.item.lParam=0x432100005678LL;
    HTREEITEM child=(HTREEITEM)SendMessageW(tree,TVM_INSERTITEMW,0,(LPARAM)&add);
    CHECK(child && SendMessageW(tree,TVM_GETCOUNT,0,0)==2 &&
          (HTREEITEM)SendMessageW(tree,TVM_GETNEXTITEM,TVGN_CHILD,(LPARAM)root)==child &&
          (HTREEITEM)SendMessageW(tree,TVM_GETNEXTITEM,TVGN_PARENT,(LPARAM)child)==root,102);
    WCHAR label[32];
    TVITEMW item={.mask=TVIF_TEXT|TVIF_PARAM,.hItem=child,.pszText=label,.cchTextMax=32};
    CHECK(SendMessageW(tree,TVM_GETITEMW,0,(LPARAM)&item) && item.lParam==add.item.lParam &&
          label[0]==0xd55c && label[1]==0xae00,103);
    CHECK(!SendMessageW(tree,TVM_GETNEXTITEM,TVGN_NEXTVISIBLE,(LPARAM)root) &&
          SendMessageW(tree,TVM_EXPAND,TVE_EXPAND,(LPARAM)root) &&
          (HTREEITEM)SendMessageW(tree,TVM_GETNEXTITEM,TVGN_NEXTVISIBLE,(LPARAM)root)==child,104);
    CHECK(SendMessageW(tree,TVM_SELECTITEM,TVGN_CARET,(LPARAM)child) && tree_changes==1 &&
          (HTREEITEM)SendMessageW(tree,TVM_GETNEXTITEM,TVGN_CARET,0)==child,105);
    union { RECT rect; HTREEITEM handle; } r={.handle=child};
    CHECK(SendMessageW(tree,TVM_GETITEMRECT,0,(LPARAM)&r) && r.rect.top>0,106);
    TVHITTESTINFO hit={.pt={90,r.rect.top+2}};
    CHECK((HTREEITEM)SendMessageW(tree,TVM_HITTEST,0,(LPARAM)&hit)==child && hit.hItem==child,107);
    CHECK(SendMessageW(tree,TVM_DELETEITEM,0,(LPARAM)root) && !SendMessageW(tree,TVM_GETCOUNT,0,0) &&
          !SendMessageW(tree,TVM_GETITEMW,0,(LPARAM)&item) && tree_deletes==2,108);
    CHECK(DestroyWindow(tree),109);
}

static void check_tabs(HWND parent)
{
    HWND tabs=CreateWindowExW(0,WC_TABCONTROLW,NULL,WS_CHILD|WS_VISIBLE|TCS_FIXEDWIDTH,
                              0,0,450,42,parent,(HMENU)34,0,0);
    CHECK(tabs && !SendMessageW(tabs,TCM_GETITEMCOUNT,0,0), 60);
    CHECK(SendMessageW(tabs,TCM_GETCURSEL,0,0)==-1 && SendMessageW(tabs,TCM_GETCURFOCUS,0,0)==-1, 61);
    SendMessageW(tabs,TCM_SETITEMSIZE,0,MAKELPARAM(110,24));
    TCITEMW entry={.mask=TCIF_TEXT|TCIF_PARAM,.pszText=L"\xd55c\xae00",.lParam=0x123456789LL};
    CHECK(SendMessageW(tabs,TCM_INSERTITEMW,0,(LPARAM)&entry)==0 && SendMessageW(tabs,TCM_GETCURSEL,0,0)==0, 62);
    TCITEMA first={.mask=TCIF_TEXT,.pszText="first"};
    CHECK(SendMessageW(tabs,TCM_INSERTITEMA,0,(LPARAM)&first)==0 && SendMessageW(tabs,TCM_GETCURSEL,0,0)==1, 63);
    WCHAR text[3];
    entry.pszText=text;
    entry.cchTextMax=3;
    entry.lParam=0;
    CHECK(SendMessageW(tabs,TCM_GETITEMW,1,(LPARAM)&entry) && text[0]==0xd55c && text[1]==0xae00 &&
          !text[2] && entry.lParam==0x123456789LL, 64);
    RECT rect;
    CHECK(SendMessageW(tabs,TCM_GETITEMRECT,1,(LPARAM)&rect) && rect.right>rect.left && rect.bottom>rect.top, 65);
    TCHITTESTINFO hit={.pt={(rect.left+rect.right)/2,(rect.top+rect.bottom)/2}};
    CHECK(SendMessageW(tabs,TCM_HITTEST,0,(LPARAM)&hit)==1 && (hit.flags&TCHT_ONITEM), 66);
    CHECK(SendMessageW(tabs,TCM_SETCURSEL,0,0)==1 && SendMessageW(tabs,TCM_SETCURSEL,3,0)==-1, 67);
    CHECK(SendMessageW(tabs,TCM_DELETEITEM,0,0) && SendMessageW(tabs,TCM_GETCURSEL,0,0)==-1, 68);
    CHECK(SendMessageW(tabs,TCM_DELETEALLITEMS,0,0) && !SendMessageW(tabs,TCM_GETITEMCOUNT,0,0), 69);
    CHECK(DestroyWindow(tabs), 70);
}

static void check_class_icons(HICON icon)
{
    HINSTANCE module=GetModuleHandleW(NULL);
    WNDCLASSW wc={.hInstance=module,.lpfnWndProc=DefWindowProcW,.lpszClassName=L"class-icons",.hIcon=icon};
    WNDCLASSEXW info={.cbSize=sizeof(info)};
    CHECK(RegisterClassW(&wc) && GetClassInfoExW(module,wc.lpszClassName,&info),158);
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,NULL,WS_POPUP,0,0,160,120,NULL,NULL,module,NULL);
    HICON small=(HICON)GetClassLongPtrW(hwnd,GCLP_HICONSM);
    ICONINFO planes;
    CHECK(hwnd && small && small!=icon && info.hIconSm==small && info.hIcon==icon &&
          GetIconInfo(small,&planes) && DeleteObject(planes.hbmColor) && DeleteObject(planes.hbmMask),159);
    /* An implicit icon is owned by the class and is never returned as the
     * old explicit value when the caller supplies its own small icon. */
    CHECK(!SetClassLongPtrW(hwnd,GCLP_HICONSM,(LONG_PTR)icon) &&
          (HICON)GetClassLongPtrW(hwnd,GCLP_HICONSM)==icon && !GetIconInfo(small,&planes),160);
    CHECK((HICON)SetClassLongPtrW(hwnd,GCLP_HICONSM,0)==icon &&
          (small=(HICON)GetClassLongPtrW(hwnd,GCLP_HICONSM)) && small!=icon,161);
    CHECK((HICON)SetClassLongPtrW(hwnd,GCLP_HICON,0)==icon &&
          !GetClassLongPtrW(hwnd,GCLP_HICONSM) && !GetIconInfo(small,&planes),162);
    CHECK(!SetClassLongPtrW(hwnd,GCLP_HICON,(LONG_PTR)icon) &&
          (small=(HICON)GetClassLongPtrW(hwnd,GCLP_HICONSM)) && small!=icon,163);
    CHECK(DestroyWindow(hwnd) && UnregisterClassW(wc.lpszClassName,module) &&
          !GetIconInfo(small,&planes),164);
}

void WINAPI start(void)
{
    WNDCLASSW wc = {.lpfnWndProc=control_owner, .lpszClassName=L"crt-control-check"};
    CHECK(RegisterClassW(&wc), 10);
    HWND parent=CreateWindowExW(0,wc.lpszClassName,L"owner",WS_POPUP|WS_VISIBLE,12,12,480,260,0,0,0,0);
    CHECK(parent, 11);
    check_tabs(parent);
    check_list(parent);
    check_label_edit(parent);
    check_progress(parent);
    check_tree(parent);
    check_bars(parent);
    check_child_paint(parent);
    HWND status=CreateStatusWindowW(WS_CHILD|WS_VISIBLE,L"Ready",parent,33);
    CHECK(status, 12);
    CHECK(GetParent(status)==parent, 13);
    RECT rect;
    CHECK(GetClientRect(status,&rect) && rect.right==480 && rect.bottom==22, 14);
    WCHAR scratch[32];
    CHECK(SendMessageW(status,SB_GETTEXTW,0,(LPARAM)scratch)==5 && scratch[0]=='R', 15);
    INT edges[]={60,-1}, output[2]={0};
    CHECK(SendMessageW(status,SB_SETPARTS,2,(LPARAM)edges), 16);
    CHECK(SendMessageW(status,SB_GETPARTS,2,(LPARAM)output)==2 && output[0]==60 && output[1]==-1, 17);
    CHECK(SendMessageW(status,SB_SETTEXTW,1,(LPARAM)L"UTF \x03b1"), 18);
    CHECK(SendMessageW(status,SB_GETTEXTW,1,(LPARAM)scratch)==5 && scratch[4]==0x03b1, 19);
    INT borders[3];
    CHECK(SendMessageW(status,SB_GETBORDERS,0,(LPARAM)borders) &&
          !borders[0] && borders[1]==2 && borders[2]==2, 50);
    CHECK(SendMessageW(status,SB_GETRECT,1,(LPARAM)&rect) &&
          rect.left==62 && rect.top==2 && rect.right==480 && rect.bottom==22, 51);
    CHECK(!SendMessageW(status,SB_GETRECT,2,(LPARAM)&rect), 52);

    HICON icon=LoadImageW(GetModuleHandleW(NULL),MAKEINTRESOURCEW(101),IMAGE_ICON,16,16,0);
    CHECK(icon, 30);
    check_class_icons(icon);
    HIMAGELIST list=ImageList_Create(16,16,ILC_COLOR32,2,1);
    CHECK(list, 31);
    CHECK(ImageList_ReplaceIcon(list,-1,icon)==0, 32);
    CHECK(ImageList_ReplaceIcon(list,-1,icon)==1 && ImageList_GetImageCount(list)==2, 33);
    CHECK(ImageList_ReplaceIcon(list,0,icon)==0 && ImageList_GetImageCount(list)==2, 34);
    CHECK(DestroyIcon(icon) && ImageList_ReplaceIcon(list,0,icon)==-1, 35);
    HDC dc=GetDC(parent);
    RECT paint={0,0,32,32};
    CHECK(dc && FillRect(dc,&paint,(HBRUSH)(COLOR_WINDOW+1)), 36);
    CHECK(ImageList_Draw(list,0,dc,0,0,ILD_NORMAL), 37);
    CHECK(ImageList_Draw(list,1,dc,16,0,ILD_NORMAL), 38);
    HICON copy=ImageList_GetIcon(list,1,ILD_TRANSPARENT);
    CHECK(copy && !ImageList_GetIcon(list,2,ILD_NORMAL), 71);
    CHECK(ImageList_Remove(list,0) && ImageList_GetImageCount(list)==1 &&
          ImageList_Draw(list,0,dc,0,0,ILD_NORMAL) && !ImageList_Remove(list,1), 72);
    int width,height;
    CHECK(ImageList_SetIconSize(list,16,16) && !ImageList_GetImageCount(list) &&
          ImageList_ReplaceIcon(list,-1,copy)==0 && DestroyIcon(copy), 73);
    CHECK(ImageList_Remove(list,-1) && !ImageList_GetImageCount(list) &&
          ImageList_SetIconSize(list,32,24) && ImageList_GetIconSize(list,&width,&height) &&
          width==32 && height==24, 74);
    CHECK(ReleaseDC(parent,dc) && ImageList_Destroy(list), 39);

    TASKDIALOG_BUTTON custom={902,L"Choose this"};
    TASKDIALOGCONFIG config={.cbSize=sizeof(config),.hwndParent=parent,.dwCommonButtons=TDCBF_YES_BUTTON|TDCBF_NO_BUTTON,
        .cButtons=1,.pButtons=&custom,.nDefaultButton=902,
        .pszWindowTitle=L"Task check",.pszMainInstruction=L"Inspect controls",.pszContent=L"Choose a button.",
        .pfCallback=unsupported};
    int button=-1, radio=-1;
    BOOL verification=TRUE;
    CHECK(TaskDialogIndirect(&config,&button,&radio,&verification)==HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) && button==-1, 20);
    config.pfCallback=NULL;
    HRESULT hr=TaskDialogIndirect(&config,&button,&radio,&verification);
    if (hr != S_OK) ExitProcess(hr);
    CHECK(button==902 && radio==0 && !verification, 21);
    CHECK(IsWindowEnabled(parent), 22);
    config.hInstance=GetModuleHandleW(NULL);
    config.dwFlags=TDF_POSITION_RELATIVE_TO_WINDOW|TDF_ALLOW_DIALOG_CANCELLATION;
    config.pszWindowTitle=MAKEINTRESOURCEW(210);
    config.pszMainInstruction=MAKEINTRESOURCEW(211);
    config.pszContent=MAKEINTRESOURCEW(212);
    config.pszVerificationText=MAKEINTRESOURCEW(213);
    custom.pszButtonText=MAKEINTRESOURCEW(214);
    config.nDefaultButton=IDYES;
    CHECK(TaskDialogIndirect(&config,&button,NULL,&verification)==S_OK &&
          button==902 && verification && IsWindowEnabled(parent), 24);
    config.dwFlags|=TDF_VERIFICATION_FLAG_CHECKED;
    CHECK(TaskDialogIndirect(&config,&button,NULL,&verification)==S_OK &&
          button==IDCANCEL && !verification && IsWindowEnabled(parent), 25);
    CHECK(DestroyWindow(parent), 23);
    ExitProcess(42);
}
