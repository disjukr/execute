/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Browser EditContext owns the actual input method. The guest retains
 * per-HIMC position, font and candidate state for legacy IMM callers. */
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#ifndef IMC_GETOPENSTATUS
#define IMC_GETOPENSTATUS 0x0005
#endif

static BOOL input_context_is_unicode(INPUTCONTEXT *ctx)
{
    return TRUE; /* Both ANSI and wide entry points share Unicode storage. */
}

BOOL WINAPI ImmIsIME(HKL layout)
{
    /* Legacy IME handles have an E prefix. Modern East Asian text
     * services also run on ordinary, language-based keyboard layouts. */
    if (!layout) return FALSE;
    if ((HIWORD(layout)&0xf000)==0xe000) return TRUE;
    switch (PRIMARYLANGID(LOWORD(layout))) {
    case LANG_KOREAN:
    case LANG_CHINESE:
    case LANG_JAPANESE:
        return TRUE;
    default:
        return FALSE;
    }
}

static void format_layout_path(WCHAR *path,HKL layout)
{
    static const WCHAR base[]=L"System\\CurrentControlSet\\Control\\Keyboard Layouts\\";
    DWORD id=(DWORD)(UINT_PTR)layout;
    memcpy(path,base,sizeof(base)-sizeof(WCHAR));
    path+=ARRAY_SIZE(base)-1;
    path[8]=0;
    for (int i=7;i>=0;i--,id>>=4) path[i]=L"0123456789abcdef"[id&15];
}

static void set_composition_rect(HWND hwnd,const RECT *rect)
{
    RECT empty={0};
    if (hwnd) GuiRequest(hwnd,GUI_TSF_INPUT,GUEST_TSF_SET_RECT,(unsigned *)(rect ? rect : &empty));
}

/* ImmIsUIMessage only forwards composition state and IME notifications.
 * None carry ANSI text. AMD64 USER32 exposes the Unicode dispatch path. */
#ifdef _WIN64
#define SendMessageA SendMessageW
#endif
#include "wine-imm32-ui.inc"
#ifdef _WIN64
#undef SendMessageA
#endif

static LRESULT CALLBACK ime_window_proc(HWND hwnd,UINT msg,WPARAM command,LPARAM param)
{
    if (msg!=WM_IME_CONTROL) return DefWindowProcW(hwnd,msg,command,param);
    HWND focus=GetFocus();
    HIMC context=focus ? ImmGetContext(focus) : default_context();
    if (!context) return 1;
    LRESULT result=1;
    switch (command) {
    case IMC_GETOPENSTATUS: result=ImmGetOpenStatus(context); break;
    case IMC_SETOPENSTATUS: result=!ImmSetOpenStatus(context,!!param); break;
    case IMC_GETCOMPOSITIONWINDOW:
        result=!param || !ImmGetCompositionWindow(context,(COMPOSITIONFORM *)param); break;
    case IMC_SETCOMPOSITIONWINDOW:
        result=!param || !ImmSetCompositionWindow(context,(COMPOSITIONFORM *)param); break;
    case IMC_GETCOMPOSITIONFONT:
        result=!param || !ImmGetCompositionFontW(context,(LOGFONTW *)param); break;
    case IMC_SETCOMPOSITIONFONT:
        result=!param || !ImmSetCompositionFontW(context,(LOGFONTW *)param); break;
    case IMC_GETCANDIDATEPOS:
        result=!param || !ImmGetCandidateWindow(context,((CANDIDATEFORM *)param)->dwIndex,
                                               (CANDIDATEFORM *)param); break;
    case IMC_SETCANDIDATEPOS:
        result=!param || !ImmSetCandidateWindow(context,(CANDIDATEFORM *)param); break;
    }
    if (focus) ImmReleaseContext(focus,context);
    return result;
}

HWND WINAPI ImmGetDefaultIMEWnd(HWND hwnd)
{
    if (hwnd && GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId()) return NULL;
    struct input_thread *thread=input_thread(!!hwnd);
    if (!thread || thread->disabled || InterlockedCompareExchange(&disabled,0,0)) return NULL;
    if (thread->ime_window && IsWindow(thread->ime_window)) return thread->ime_window;
    if (!hwnd && !thread->default_context) return NULL;
    WNDCLASSW wc={.lpfnWndProc=ime_window_proc,.hInstance=GetModuleHandleW(L"imm32.dll"),
                  .lpszClassName=L"IME"};
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return NULL;
    thread->ime_window=CreateWindowExW(0,wc.lpszClassName,L"Default IME",0,0,0,0,0,
                                       HWND_MESSAGE,NULL,wc.hInstance,NULL);
    return thread->ime_window;
}
