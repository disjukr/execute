/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>

static CHOOSECOLORW cc;
static COLORREF custom[16];
static unsigned mode,opened,color_ok,accepted;
static CHOOSECOLORA ansi;

static UINT_PTR CALLBACK hook(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    if (msg==color_ok && color_ok) {
        accepted++;
        if (wp || (void *)lp!=(mode==4 ? (void *)&ansi : (void *)&cc)) ExitProcess(25);
        if (mode==4) {
            if (ansi.rgbResult!=RGB(42,77,193)) ExitProcess(26);
            PostMessageW(w,WM_COMMAND,IDCANCEL,0);
            return 1;
        }
        return 0;
    }
    if (msg!=WM_INITDIALOG) return 0;
    if (mode==4) {
        if ((void *)lp!=&ansi || ansi.lCustData!=199) ExitProcess(27);
        SendMessageW(w,RegisterWindowMessageW(SETRGBSTRINGW),0,RGB(42,77,193));
        PostMessageW(w,WM_COMMAND,IDOK,0);
        return 0;
    }
    if ((void *)lp!=&cc || cc.lCustData!=77) ExitProcess(11);
    opened++;
    if (mode==1) {
        if (IsWindowEnabled(GetDlgItem(w,719)) || !IsWindowEnabled(GetDlgItem(w,712))) ExitProcess(12);
        UINT expected[]={191,94,99,128,64,147};
        for (unsigned i=0;i<6;i++)
            if (GetDlgItemInt(w,703+i,NULL,FALSE)!=expected[i]) ExitProcess(13+i);
        if (!SetDlgItemInt(w,706,42,FALSE) || !SetDlgItemInt(w,707,77,FALSE) ||
            !SetDlgItemInt(w,708,193,FALSE)) ExitProcess(20);
        SendMessageW(w,WM_COMMAND,712,(LPARAM)GetDlgItem(w,712));
        PostMessageW(w,WM_COMMAND,IDCANCEL,0);
    } else if (mode==2) {
        if (IsWindowEnabled(GetDlgItem(w,719)) || IsWindowEnabled(GetDlgItem(w,712))) ExitProcess(21);
        PostMessageW(w,WM_COMMAND,IDOK,0);
    } else if (mode==3) {
        if (!IsWindowEnabled(GetDlgItem(w,719))) ExitProcess(22);
        SendMessageW(w,WM_COMMAND,719,(LPARAM)GetDlgItem(w,719));
        if (!IsWindowEnabled(GetDlgItem(w,712))) ExitProcess(23);
        SendMessageW(w,RegisterWindowMessageW(SETRGBSTRINGW),0,RGB(12,34,56));
        if (GetDlgItemInt(w,706,NULL,FALSE)!=12 || GetDlgItemInt(w,708,NULL,FALSE)!=56) ExitProcess(24);
        PostMessageW(w,WM_COMMAND,IDOK,0);
    }
    return 0;
}

void start(void)
{
    color_ok=RegisterWindowMessageW(COLOROKSTRINGW);
    for (int i=0;i<16;i++) custom[i]=RGB(120,120,120);
    cc.lpCustColors=custom;
    cc.Flags=CC_ENABLEHOOK|CC_FULLOPEN|CC_RGBINIT;
    cc.lCustData=77;
    cc.rgbResult=RGB(128,64,147);
    if (ChooseColorW(&cc) || CommDlgExtendedError()!=CDERR_STRUCTSIZE) ExitProcess(1);
    cc.lStructSize=sizeof(cc);
    if (ChooseColorW(&cc) || CommDlgExtendedError()!=CDERR_NOHOOK) ExitProcess(2);
    cc.Flags=CC_ENABLETEMPLATE;
    if (ChooseColorW(&cc) || CommDlgExtendedError()!=CDERR_FINDRESFAILURE) ExitProcess(28);
    cc.Flags=CC_ENABLETEMPLATEHANDLE;
    if (ChooseColorW(&cc) || CommDlgExtendedError()!=CDERR_LOCKRESFAILURE) ExitProcess(29);
    cc.Flags=CC_ENABLEHOOK|CC_FULLOPEN|CC_RGBINIT;
    cc.lpfnHook=hook;
    mode=1;
    if (ChooseColorW(&cc) || CommDlgExtendedError() || cc.rgbResult!=RGB(128,64,147)) ExitProcess(3);
    if (custom[0]!=RGB(42,77,193)) ExitProcess(4);
    mode=2;
    cc.Flags=CC_ENABLEHOOK|CC_PREVENTFULLOPEN;
    if (!ChooseColorW(&cc) || cc.rgbResult!=0 || CommDlgExtendedError()) ExitProcess(5);
    mode=3;
    cc.Flags=CC_ENABLEHOOK|CC_RGBINIT;
    if (!ChooseColorW(&cc) || cc.rgbResult!=RGB(12,34,56) || opened!=3) ExitProcess(6);
    mode=4;
    ansi=(CHOOSECOLORA){sizeof(ansi),NULL,NULL,0,custom,CC_ENABLEHOOK|CC_FULLOPEN,199,hook,NULL};
    if (ChooseColorA(&ansi) || CommDlgExtendedError() || ansi.rgbResult!=RGB(42,77,193) || accepted!=3)
        ExitProcess(9);
    cc.Flags=CC_RGBINIT|CC_FULLOPEN;
    cc.rgbResult=RGB(128,64,147);
    if (!ChooseColorW(&cc) || cc.rgbResult!=RGB(255,0,0)) ExitProcess(7);
    if (ChooseColorW(&cc) || cc.rgbResult!=RGB(255,0,0) || CommDlgExtendedError()) ExitProcess(8);
    ExitProcess(42);
}
