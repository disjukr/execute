/*
 * Common color selection, using the standard control IDs and palette from
 * Wine comdlg32/colordlg.c (Martin Ayotte, Albrecht Kleine, Vijay Kiran Kamuju).
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#define WIN32_LEAN_AND_MEAN
#define _COMDLG32_
#define UNICODE
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>
#include "colordlg.h"
#include "wine-colors.inc"

void WINAPI COMDLG32_SetCommDlgExtendedError(DWORD);
__declspec(dllimport) void WINAPI ColorRGBToHLS(COLORREF,WORD *,WORD *,WORD *);
__declspec(dllimport) COLORREF WINAPI ColorHLSToRGB(WORD,WORD,WORD);
__declspec(dllimport) FARPROC WINAPI ResolveDelayLoadedAPI(void *,const void *,void *,void *,FARPROC *,DWORD);
extern BYTE __ImageBase;

/* File-only callers may run without a display or graphics DLLs. */
FARPROC WINAPI __delayLoadHelper2(const void *desc,FARPROC *slot)
{
    return ResolveDelayLoadedAPI(&__ImageBase,desc,NULL,NULL,slot,0);
}

struct color_dialog {
    CHOOSECOLORW *params;
    CHOOSECOLORA *ansi;
    COLORREF rgb;
    WORD hue,sat,lum;
    UINT next,drag,set_rgb,help,color_ok;
    BOOL full,updating,standard;
    int wide,narrow;
    RECT basic,custom,graph,light,preview;
    DWORD *plane;
};

static const WCHAR color_key[]=L"Execute.ColorDialog";
static const UINT help_id=1038;

static LPARAM color_parameters(const struct color_dialog *d)
{
    return d->ansi ? (LPARAM)d->ansi : (LPARAM)d->params;
}

static RECT dialog_rect(HWND w,int x,int y,int right,int bottom)
{
    RECT r={x,y,right,bottom};
    MapDialogRect(w,&r);
    return r;
}

static void update_fields(HWND w,struct color_dialog *d,UINT source)
{
    if (d->full) {
        UINT values[]={d->hue,d->sat,d->lum,GetRValue(d->rgb),GetGValue(d->rgb),GetBValue(d->rgb)};
        d->updating=TRUE;
        for (unsigned i=0;i<6;i++)
            if (COLOR_HUE+i!=source) SetDlgItemInt(w,COLOR_HUE+i,values[i],FALSE);
        d->updating=FALSE;
    }
    InvalidateRect(w,NULL,FALSE);
}

static void select_rgb(HWND w,struct color_dialog *d,COLORREF color,UINT source)
{
    d->rgb=color&0xffffff;
    ColorRGBToHLS(d->rgb,&d->hue,&d->lum,&d->sat);
    update_fields(w,d,source);
}

static void select_hls(HWND w,struct color_dialog *d,UINT source)
{
    d->rgb=ColorHLSToRGB(d->hue,d->lum,d->sat);
    update_fields(w,d,source);
}

static void edit_color(HWND w,struct color_dialog *d,UINT id)
{
    BOOL valid;
    UINT value=GetDlgItemInt(w,id,&valid,FALSE);
    if (!valid) return;
    UINT limit=id==COLOR_HUE ? 239 : id<=COLOR_LUM ? 240 : 255;
    UINT source=value>limit ? 0 : id;
    if (value>limit) value=limit;
    if (id>=COLOR_RED) {
        unsigned shift=(id-COLOR_RED)*8;
        select_rgb(w,d,(d->rgb&~(255u<<shift))|(value<<shift),source);
    } else {
        if (id==COLOR_HUE) d->hue=value;
        if (id==COLOR_SAT) d->sat=value;
        if (id==COLOR_LUM) d->lum=value;
        select_hls(w,d,source);
    }
}

static RECT swatch(const RECT *grid,unsigned rows,unsigned index)
{
    int width=grid->right-grid->left,height=grid->bottom-grid->top;
    int col=index%8,row=index/8;
    return (RECT){grid->left+col*width/8+2,grid->top+row*height/rows+2,
                  grid->left+(col+1)*width/8-2,grid->top+(row+1)*height/rows-2};
}

static void paint_color(HDC dc,RECT r,COLORREF rgb)
{
    HBRUSH brush=CreateSolidBrush(rgb);
    if (brush) { FillRect(dc,&r,brush);DeleteObject(brush); }
    FrameRect(dc,&r,GetSysColorBrush(COLOR_3DSHADOW));
}

static void draw_grid(HDC dc,const RECT *grid,struct color_dialog *d,BOOL custom)
{
    unsigned rows=custom ? 2 : 6;
    for (unsigned i=0;i<rows*8;i++) {
        COLORREF rgb=custom ? d->params->lpCustColors[i] : predefcolors[i/8][i%8];
        RECT r=swatch(grid,rows,i);
        paint_color(dc,r,rgb);
        if (rgb==d->rgb) {
            r.left-=2;r.top-=2;r.right+=2;r.bottom+=2;
            FrameRect(dc,&r,GetSysColorBrush(COLOR_WINDOWTEXT));
        }
    }
}

/* BI_RGB stores B,G,R byte order, the reverse of COLORREF. */
static DWORD dib_pixel(COLORREF rgb)
{
    return RGB(GetBValue(rgb),GetGValue(rgb),GetRValue(rgb));
}

static void draw_pixels(HDC dc,const RECT *r,DWORD *pixels,int width)
{
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=width,
        .biHeight=-241,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    StretchDIBits(dc,r->left,r->top,r->right-r->left,r->bottom-r->top,
                  0,0,width,241,pixels,&info,DIB_RGB_COLORS,SRCCOPY);
}

static void draw_picker(HDC dc,struct color_dialog *d)
{
    if (!d->plane) {
        d->plane=HeapAlloc(GetProcessHeap(),0,240*241*sizeof(DWORD));
        if (!d->plane) return;
        for (unsigned y=0;y<=240;y++)
            for (unsigned x=0;x<240;x++)
                d->plane[240*y+x]=dib_pixel(ColorHLSToRGB(x,120,240-y));
    }
    DWORD light[241];
    for (unsigned y=0;y<=240;y++) light[y]=dib_pixel(ColorHLSToRGB(d->hue,240-y,d->sat));
    draw_pixels(dc,&d->graph,d->plane,240);
    draw_pixels(dc,&d->light,light,1);
    int x=d->graph.left+(d->graph.right-d->graph.left-1)*d->hue/239;
    int y=d->graph.top+(d->graph.bottom-d->graph.top-1)*(240-d->sat)/240;
    RECT marker={x-4,y-4,x+5,y+5};
    FrameRect(dc,&marker,GetSysColorBrush(COLOR_WINDOWTEXT));
    marker=(RECT){x-3,y-3,x+4,y+4};
    FrameRect(dc,&marker,GetSysColorBrush(COLOR_WINDOW));
    y=d->light.top+(d->light.bottom-d->light.top-1)*(240-d->lum)/240;
    marker=(RECT){d->light.left-3,y-2,d->light.right+3,y+3};
    FrameRect(dc,&marker,GetSysColorBrush(COLOR_WINDOWTEXT));
    paint_color(dc,d->preview,d->rgb);
}

static BOOL inside(const RECT *r,POINT p)
{
    return p.x>=r->left && p.x<r->right && p.y>=r->top && p.y<r->bottom;
}

static unsigned channel(int position,int start,int end,unsigned range)
{
    if (position<=start) return 0;
    if (position>=end-1) return range;
    return (position-start)*range/(end-start-1);
}

static void pointer_color(HWND w,struct color_dialog *d,POINT p)
{
    if (d->drag==COLOR_RAINBOW) {
        d->hue=channel(p.x,d->graph.left,d->graph.right,239);
        d->sat=240-channel(p.y,d->graph.top,d->graph.bottom,240);
    } else if (d->drag==COLOR_LUMSCROLL) {
        d->lum=240-channel(p.y,d->light.top,d->light.bottom,240);
    } else return;
    select_hls(w,d,0);
}

static void press_color(HWND w,struct color_dialog *d,POINT p)
{
    BOOL custom=inside(&d->custom,p);
    if (custom || inside(&d->basic,p)) {
        const RECT *grid=custom ? &d->custom : &d->basic;
        unsigned rows=custom ? 2 : 6;
        for (unsigned i=0;i<rows*8;i++) {
            RECT r=swatch(grid,rows,i);
            if (!inside(&r,p)) continue;
            if (custom) d->next=(i%8)*2+i/8;
            select_rgb(w,d,custom ? d->params->lpCustColors[i] : predefcolors[i/8][i%8],0);
            break;
        }
        return;
    }
    if (!d->full) return;
    if (inside(&d->graph,p)) d->drag=COLOR_RAINBOW;
    else if (inside(&d->light,p)) d->drag=COLOR_LUMSCROLL;
    if (d->drag) { SetCapture(w);pointer_color(w,d,p); }
}

static void expand_color(HWND w,struct color_dialog *d,BOOL full)
{
    d->full=full;
    EnableWindow(GetDlgItem(w,COLOR_MIX),!full && !(d->params->Flags&CC_PREVENTFULLOPEN));
    EnableWindow(GetDlgItem(w,COLOR_ADD),full);
    for (UINT i=COLOR_HUE;i<=COLOR_BLUE;i++) EnableWindow(GetDlgItem(w,i),full);
    if (d->standard) {
        RECT window;
        if (GetWindowRect(w,&window))
            SetWindowPos(w,NULL,0,0,full ? d->wide : d->narrow,window.bottom-window.top,
                         SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
}

static BOOL init_color(HWND w,struct color_dialog *d)
{
    if (!SetPropW(w,color_key,(HANDLE)d)) return FALSE;
    d->set_rgb=RegisterWindowMessageW(SETRGBSTRINGW);
    d->color_ok=RegisterWindowMessageW(COLOROKSTRINGW);
    d->help=RegisterWindowMessageW(HELPMSGSTRINGW);
    if (d->standard) {
        RECT client,window;
        if (!GetWindowRect(w,&window) || !GetClientRect(w,&client)) return FALSE;
        d->wide=window.right-window.left;
        d->narrow=d->wide-client.right+dialog_rect(w,0,0,155,0).right;
        d->basic=dialog_rect(w,6,16,149,103);
        d->custom=dialog_rect(w,6,117,149,148);
        d->graph=dialog_rect(w,158,6,284,116);
        d->light=dialog_rect(w,291,6,302,116);
        d->preview=dialog_rect(w,158,122,192,149);
        if (PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_KOREAN) {
            static const struct { UINT id;LPCWSTR text; } labels[]={
                {740,L"기본 색"},{741,L"사용자 지정 색"},{742,L"색"},
                {IDOK,L"확인"},{IDCANCEL,L"취소"},{1038,L"도움말"},
                {COLOR_MIX,L"사용자 지정 색 만들기 >>"},{COLOR_ADD,L"사용자 지정 색에 추가"},
                {COLOR_HUEACCEL,L"색상"},{COLOR_SATACCEL,L"채도"},{COLOR_LUMACCEL,L"명도"},
                {COLOR_REDACCEL,L"빨강"},{COLOR_GREENACCEL,L"녹색"},{COLOR_BLUEACCEL,L"파랑"}
            };
            SetWindowTextW(w,L"색");
            for (unsigned i=0;i<sizeof(labels)/sizeof(*labels);i++)
                SetDlgItemTextW(w,labels[i].id,labels[i].text);
        }
    }
    if (!(d->params->Flags&CC_SHOWHELP)) ShowWindow(GetDlgItem(w,help_id),SW_HIDE);
    expand_color(w,d,!!(d->params->Flags&CC_FULLOPEN));
    select_rgb(w,d,(d->params->Flags&CC_RGBINIT) ? d->params->rgbResult : 0,0);
    return TRUE;
}

static INT_PTR CALLBACK color_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    struct color_dialog *d;
    if (msg==WM_INITDIALOG) {
        d=(struct color_dialog *)lp;
        if (!init_color(w,d)) { EndDialog(w,-1);return TRUE; }
        lp=color_parameters(d);
    } else d=(struct color_dialog *)GetPropW(w,color_key);
    if (!d) return FALSE;
    CHOOSECOLORW *p=d->params;
    LPCCHOOKPROC hook=(p->Flags&CC_ENABLEHOOK) ? p->lpfnHook : NULL;
    UINT_PTR handled=hook ? hook(w,msg,wp,lp) : 0;
    if (msg==WM_NCDESTROY) RemovePropW(w,color_key);
    if (handled) return handled;
    if (msg && msg==d->set_rgb) { select_rgb(w,d,(COLORREF)lp,0);return TRUE; }
    POINT point={(short)LOWORD(lp),(short)HIWORD(lp)};
    switch (msg) {
    case WM_INITDIALOG:
        return TRUE;
    case WM_PAINT:
        if (d->standard) {
            PAINTSTRUCT ps;
            HDC dc=BeginPaint(w,&ps);
            if (!dc) return FALSE;
            FillRect(dc,&ps.rcPaint,GetSysColorBrush(COLOR_BTNFACE));
            draw_grid(dc,&d->basic,d,FALSE);
            draw_grid(dc,&d->custom,d,TRUE);
            if (d->full) draw_picker(dc,d);
            EndPaint(w,&ps);
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (d->standard) { press_color(w,d,point);return TRUE; }
        break;
    case WM_MOUSEMOVE:
        if (d->drag) { pointer_color(w,d,point);return TRUE; }
        break;
    case WM_LBUTTONUP:
        if (d->drag) { pointer_color(w,d,point);d->drag=0;ReleaseCapture();return TRUE; }
        break;
    case WM_CAPTURECHANGED:
        d->drag=0;
        break;
    case WM_COMMAND: {
        UINT id=LOWORD(wp);
        if (id==IDOK) {
            p->rgbResult=d->rgb;
            if (d->ansi) d->ansi->rgbResult=d->rgb;
            /* Windows gives the hook the actual caller's structure with the
             * candidate already stored. Vetoing keeps the dialog open. */
            if (!hook || !d->color_ok || !hook(w,d->color_ok,0,color_parameters(d))) EndDialog(w,IDOK);
            return TRUE;
        }
        if (id==IDCANCEL) { EndDialog(w,IDCANCEL);return TRUE; }
        if (id==help_id) {
            if (p->hwndOwner && d->help) SendMessageW(p->hwndOwner,d->help,(WPARAM)w,color_parameters(d));
            return TRUE;
        }
        if (id==COLOR_MIX && !d->full && !(p->Flags&CC_PREVENTFULLOPEN)) {
            expand_color(w,d,TRUE);
            update_fields(w,d,0);
            SetFocus(GetDlgItem(w,COLOR_HUE));
            return TRUE;
        }
        if (id==COLOR_ADD && d->full) {
            p->lpCustColors[(d->next%2)*8+d->next/2]=d->rgb;
            d->next=(d->next+1)%16;
            InvalidateRect(w,&d->custom,FALSE);
            return TRUE;
        }
        if (id>=COLOR_HUE && id<=COLOR_BLUE && d->full && HIWORD(wp)==EN_CHANGE && !d->updating) {
            edit_color(w,d,id);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static BOOL choose_color(CHOOSECOLORW *p,CHOOSECOLORA *ansi)
{
    COMDLG32_SetCommDlgExtendedError(0);
    if (!p || p->lStructSize!=sizeof(*p)) { COMDLG32_SetCommDlgExtendedError(CDERR_STRUCTSIZE);return FALSE; }
    if ((p->Flags&CC_ENABLEHOOK) && !p->lpfnHook) { COMDLG32_SetCommDlgExtendedError(CDERR_NOHOOK);return FALSE; }
    if (!p->lpCustColors) { COMDLG32_SetCommDlgExtendedError(CDERR_INITIALIZATION);return FALSE; }
    struct color_dialog state={.params=p,.ansi=ansi,.standard=!(p->Flags&(CC_ENABLETEMPLATE|CC_ENABLETEMPLATEHANDLE))};
    HINSTANCE module=(HINSTANCE)&__ImageBase;
    INT_PTR result;
    if (p->Flags&CC_ENABLETEMPLATEHANDLE) {
        void *template=GlobalLock((HGLOBAL)p->hInstance);
        if (!template) { COMDLG32_SetCommDlgExtendedError(CDERR_LOCKRESFAILURE);return FALSE; }
        result=ansi ? DialogBoxIndirectParamA(module,template,p->hwndOwner,color_proc,(LPARAM)&state)
                    : DialogBoxIndirectParamW(module,template,p->hwndOwner,color_proc,(LPARAM)&state);
        GlobalUnlock((HGLOBAL)p->hInstance);
    } else {
        LPCWSTR name=MAKEINTRESOURCEW(10);
        if (!state.standard) {
            module=(HINSTANCE)p->hInstance;
            name=p->lpTemplateName;
            if (!name || !(ansi ? FindResourceA(module,ansi->lpTemplateName,MAKEINTRESOURCEA(5))
                                : FindResourceW(module,name,RT_DIALOG))) {
                COMDLG32_SetCommDlgExtendedError(CDERR_FINDRESFAILURE);
                return FALSE;
            }
        }
        result=ansi ? DialogBoxParamA(module,(LPCSTR)name,p->hwndOwner,color_proc,(LPARAM)&state)
                    : DialogBoxParamW(module,name,p->hwndOwner,color_proc,(LPARAM)&state);
    }
    if (state.plane) HeapFree(GetProcessHeap(),0,state.plane);
    if (result==-1) COMDLG32_SetCommDlgExtendedError(CDERR_DIALOGFAILURE);
    return result==IDOK;
}

BOOL WINAPI ChooseColorW(CHOOSECOLORW *p)
{
    return choose_color(p,NULL);
}

BOOL WINAPI ChooseColorA(CHOOSECOLORA *p)
{
    if (!p || p->lStructSize!=sizeof(*p)) return choose_color(NULL,NULL);
    CHOOSECOLORW wide={sizeof(wide),p->hwndOwner,p->hInstance,p->rgbResult,p->lpCustColors,
                      p->Flags,p->lCustData,p->lpfnHook,(LPCWSTR)p->lpTemplateName};
    return choose_color(&wide,p);
}
