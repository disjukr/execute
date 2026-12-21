/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>

static DWORD rgb(int index)
{
    COLORREF c=GetSysColor(index);
    return RGB(GetBValue(c),GetGValue(c),GetRValue(c));
}

void start(void)
{
    HDC dc=CreateCompatibleDC(NULL);
    BITMAPINFO bi={.bmiHeader={sizeof(BITMAPINFOHEADER),16,-16,1,32,BI_RGB}};
    DWORD *bits;
    HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,(void **)&bits,NULL,0);
    if (!dc || !bmp || !bits) ExitProcess(1);
    HGDIOBJ old=SelectObject(dc,bmp),pen=GetCurrentObject(dc,OBJ_PEN);
    POINT point;
    if (!old || !pen || !MoveToEx(dc,14,13,NULL)) ExitProcess(2);
    static const UINT flags[]={BF_RECT|BF_MIDDLE,BF_RECT|BF_SOFT,BF_TOP|BF_LEFT|BF_FLAT,
        BF_DIAGONAL_ENDTOPRIGHT|BF_SOFT,BF_DIAGONAL_ENDBOTTOMLEFT|BF_MIDDLE,BF_RECT|BF_MONO};
    /* System color indices at y=7, x=2..11, from Windows. A negative
     * index denotes a pixel that should retain the DIB's previous color. */
    static const signed char expected[][10]={
        {22,20,15,15,15,15,15,15,16,21},
        {21,16,-1,-1,-1,-1,-1,-1,22,20},
        {16,15,-1,-1,-1,-1,-1,-1,-1,-1},
        {-1,-1,-1,-1,21,16,-1,-1,-1,-1},
        {15,15,15,16,21,-1,-1,-1,-1,-1},
        {6,5,-1,-1,-1,-1,-1,-1,5,6},
    };
    for (unsigned i=0;i<ARRAYSIZE(flags);i++) {
        RECT box={2,2,12,12};
        for (unsigned j=0;j<256;j++) bits[j]=0x112233;
        if (!DrawEdge(dc,&box,i&1 ? EDGE_SUNKEN : EDGE_RAISED,flags[i]|BF_ADJUST) ||
            box.left!=(flags[i]&BF_LEFT ? 4 : 2) || box.top!=(flags[i]&BF_TOP ? 4 : 2) ||
            box.right!=(flags[i]&BF_RIGHT ? 10 : 12) || box.bottom!=(flags[i]&BF_BOTTOM ? 10 : 12))
            ExitProcess(10+i);
        if (!GetCurrentPositionEx(dc,&point) || point.x!=14 || point.y!=13 ||
            GetCurrentObject(dc,OBJ_PEN)!=pen) ExitProcess(20+i);
        for (unsigned x=0;x<10;x++) {
            int index=expected[i][x];
            if ((bits[16*7+2+x]&0xffffff)!=(index<0 ? 0x112233 : rgb(index))) ExitProcess(100+10*i+x);
        }
    }
    SelectObject(dc,old);
    if (!DeleteObject(bmp) || !DeleteDC(dc)) ExitProcess(30);
    ExitProcess(42);
}
