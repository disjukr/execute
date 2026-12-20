#include <windows.h>
#include <commctrl.h>
#define CHECK(test, n) if (!(test)) ExitProcess(n)
static HRESULT CALLBACK unsupported(HWND hwnd, UINT code, WPARAM wp, LPARAM lp, LONG_PTR data)
{ return E_NOTIMPL; }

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

void WINAPI start(void)
{
    WNDCLASSW wc = {.lpfnWndProc=DefWindowProcW, .lpszClassName=L"crt-control-check"};
    CHECK(RegisterClassW(&wc), 10);
    HWND parent=CreateWindowExW(0,wc.lpszClassName,L"owner",WS_POPUP|WS_VISIBLE,12,12,480,260,0,0,0,0);
    CHECK(parent, 11);
    check_tabs(parent);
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
