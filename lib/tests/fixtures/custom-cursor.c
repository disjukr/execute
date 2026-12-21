#include <windows.h>

static HCURSOR mono,color,arrow;
static int clicked;

static HCURSOR duplicate(HCURSOR source)
{
    ICONINFO info;
    if (!GetIconInfo((HICON)source,&info)) ExitProcess(10);
    HCURSOR copy=(HCURSOR)CreateIconIndirect(&info);
    if (!copy || copy==source || !DeleteObject(info.hbmMask) ||
        (info.hbmColor && !DeleteObject(info.hbmColor)) || !DestroyCursor(source)) ExitProcess(11);
    return copy;
}

static BOOL planes(HCURSOR cursor,int x,int y,int width,int height,BOOL rgb)
{
    BITMAP bitmap;
    ICONINFO info;
    if (!cursor || !GetIconInfo((HICON)cursor,&info) || info.fIcon ||
        info.xHotspot!=x || info.yHotspot!=y || !!info.hbmColor!=rgb ||
        !GetObjectW(info.hbmMask,sizeof(bitmap),&bitmap) || bitmap.bmWidth!=width ||
        bitmap.bmHeight!=(rgb ? height : 2*height) || bitmap.bmBitsPixel!=1) return FALSE;
    if (rgb && (!GetObjectW(info.hbmColor,sizeof(bitmap),&bitmap) ||
        bitmap.bmWidth!=width || bitmap.bmHeight!=height || !DeleteObject(info.hbmColor))) return FALSE;
    return DeleteObject(info.hbmMask);
}

static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==WM_LBUTTONDOWN) {
        if (LOWORD(lp)!=24 || HIWORD(lp)!=23) ExitProcess(20);
        if (!clicked++) {
            CURSORINFO ci={.cbSize=sizeof(ci)};
            if (SetCursor(mono)!=color || GetCursor()!=mono ||
                !GetCursorInfo(&ci) || ci.hCursor!=mono || !planes(mono,4,1,17,5,FALSE)) ExitProcess(21);
        } else {
            if (SetCursor(arrow)!=mono || !DestroyCursor(mono) || DestroyCursor(mono)) ExitProcess(22);
            if (SetCursor(mono) || GetLastError()!=ERROR_INVALID_CURSOR_HANDLE || GetCursor()!=arrow)
                ExitProcess(23);
            DestroyWindow(hwnd);
            if (!DestroyCursor(color)) ExitProcess(24);
            ExitProcess(42);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

void start(void)
{
    static const BITMAPV5HEADER header={
        .bV5Size=sizeof(BITMAPV5HEADER),.bV5Width=4,.bV5Height=4,.bV5Planes=1,.bV5BitCount=32,
        .bV5Compression=BI_BITFIELDS,.bV5RedMask=0xff0000,.bV5GreenMask=0xff00,
        .bV5BlueMask=0xff,.bV5AlphaMask=0xff000000,
    };
    DWORD *pixels=NULL;
    ICONINFO cursor={.xHotspot=1,.yHotspot=2,
        .hbmMask=CreateBitmap(4,4,1,1,NULL),
        .hbmColor=CreateDIBSection(NULL,(const BITMAPINFO *)&header,DIB_RGB_COLORS,(void **)&pixels,NULL,0)};
    if (!cursor.hbmMask || !cursor.hbmColor || !pixels) ExitProcess(12);
    pixels[3]=0xff572abb;
    HCURSOR rgba=(HCURSOR)CreateIconIndirect(&cursor);
    if (!rgba || !DeleteObject(cursor.hbmMask) || !DeleteObject(cursor.hbmColor) ||
        !planes(rgba,1,2,4,4,TRUE) || !DestroyCursor(rgba)) ExitProcess(13);

    static BYTE a[34*4],b[34*4];
    HCURSOR wide=CreateCursor(NULL,9,2,257,4,a,b);
    if (!planes(wide,9,2,257,4,FALSE) || !DestroyCursor(wide)) ExitProcess(1);
    if (CreateCursor(NULL,17,0,17,5,a,b) || CreateCursor(NULL,0,0,0,0,a,b)) ExitProcess(2);
    for (int i=0;i<20;i++) a[i]=255;
    a[0]=0x3f;b[0]=0x40;
    mono=CreateCursor(NULL,4,1,17,5,a,b);
    if (wide==mono || DestroyCursor(wide) || !planes(mono,4,1,17,5,FALSE)) ExitProcess(3);
    a[0]=b[0]=0;
    mono=duplicate(mono);
    if (LoadCursorFromFileW(L"D:\\Programs\\Family\\broken.cur")) ExitProcess(4);
    color=LoadCursorFromFileW(L"D:\\Programs\\Family\\화살표.cur");
    if (!planes(color,8,16,32,32,TRUE)) ExitProcess(5);
    color=duplicate(color);
    HCURSOR other=LoadCursorFromFileA("D:\\Programs\\Family\\arrow.cur");
    if (other==color || !planes(other,8,16,32,32,TRUE) || !DestroyCursor(other)) ExitProcess(6);
    other=LoadImageW(NULL,L"D:\\Programs\\Family\\화살표.cur",IMAGE_CURSOR,0,0,LR_LOADFROMFILE);
    if (!planes(other,1,2,4,4,TRUE) || !DestroyCursor(other)) ExitProcess(7);
    arrow=LoadCursorW(NULL,MAKEINTRESOURCEW(32512));
    WNDCLASSW wc={.lpfnWndProc=proc,.lpszClassName=L"GuestCursor",.hCursor=color};
    if (!RegisterClassW(&wc) || !CreateWindowExW(0,wc.lpszClassName,L"Guest Cursor",WS_POPUP|WS_VISIBLE,
        20,20,120,100,NULL,NULL,NULL,NULL)) ExitProcess(8);
    SetCursor(color);
    MSG msg;
    while (GetMessageW(&msg,NULL,0,0)>0) DispatchMessageW(&msg);
    ExitProcess(9);
}
