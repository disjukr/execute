/* Wine win32u/input.c's locale fallback and calling-thread layout state.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static LONG keyboard_layout_tls;

static HKL locale_keyboard_layout(void)
{
    DWORD language;
    if (!GetLocaleInfoW(LOCALE_USER_DEFAULT,LOCALE_ILANGUAGE|LOCALE_RETURN_NUMBER,
                        (WCHAR *)&language,sizeof(language)/sizeof(WCHAR))) return NULL;
    return (HKL)(UINT_PTR)(DWORD)MAKELONG(language,language);
}

HKL WINAPI GetKeyboardLayout(DWORD thread)
{
    if (!thread || thread==GetCurrentThreadId()) {
        const LONG slot=InterlockedCompareExchange(&keyboard_layout_tls,0,0);
        if (slot) {
            DWORD error=GetLastError();
            HKL layout=TlsGetValue(slot-1);
            SetLastError(error);
            if (layout) return layout;
        }
    }
    return locale_keyboard_layout();
}

/* The compact driver exposes only the current layout. */
INT WINAPI GetKeyboardLayoutList(INT count,HKL *layouts)
{
    if (count<0 || (count && !layouts)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    HKL layout=GetKeyboardLayout(0);
    if (!layout) return 0;
    if (count) *layouts=layout;
    return 1;
}

BOOL WINAPI GetKeyboardLayoutNameW(WCHAR *name)
{
    if (!name) {
        SetLastError(ERROR_NOACCESS);
        return FALSE;
    }
    HKL layout=GetKeyboardLayout(0);
    if (!layout) return FALSE;
    DWORD id=(DWORD)(UINT_PTR)layout;
    if (!(HIWORD(id)&0xf000)) id=HIWORD(id);
    static const WCHAR digits[]=L"0123456789ABCDEF";
    name[KL_NAMELENGTH-1]=0;
    for (unsigned i=KL_NAMELENGTH-1;i;--i,id>>=4)
        name[i-1]=digits[id&15];
    return TRUE;
}

BOOL WINAPI GetKeyboardLayoutNameA(char *name)
{
    WCHAR id[KL_NAMELENGTH];
    if (!name) { SetLastError(ERROR_NOACCESS); return FALSE; }
    if (!GetKeyboardLayoutNameW(id)) return FALSE;
    return WideCharToMultiByte(CP_ACP,0,id,-1,name,KL_NAMELENGTH,NULL,NULL)!=0;
}

HKL WINAPI ActivateKeyboardLayout(HKL layout,UINT flags)
{
    const HKL fallback=locale_keyboard_layout();
    if (!fallback) return NULL;
    if (layout==(HKL)HKL_NEXT || layout==(HKL)HKL_PREV ||
        (flags&~(KLF_ACTIVATE|KLF_REORDER)) ||
        (LOWORD(layout)!=LOWORD(fallback) &&
         LOWORD(layout)!=MAKELANGID(LANG_INVARIANT,SUBLANG_DEFAULT))) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return NULL;
    }

    HKL previous=GetKeyboardLayout(0);
    if (previous==layout) return previous;
    DWORD error=GetLastError();
    LONG slot=InterlockedCompareExchange(&keyboard_layout_tls,0,0);
    if (!slot) {
        DWORD index=TlsAlloc();
        if (index==TLS_OUT_OF_INDEXES) return NULL;
        slot=InterlockedCompareExchange(&keyboard_layout_tls,index+1,0);
        if (slot) TlsFree(index);
        else slot=index+1;
    }
    if (!TlsSetValue(slot-1,layout)) return NULL;

    HWND focus=GetFocus();
    if (focus && GetWindowThreadProcessId(focus,NULL)==GetCurrentThreadId()) {
        DWORD codepage;
        CHARSETINFO charset={0};
        if (!(HIWORD(layout)&0x8000) &&
            GetLocaleInfoW(MAKELCID(HIWORD(layout),SORT_DEFAULT),LOCALE_IDEFAULTANSICODEPAGE|LOCALE_RETURN_NUMBER,
                           (WCHAR *)&codepage,sizeof(codepage)/sizeof(WCHAR)))
            TranslateCharsetInfo((DWORD *)(UINT_PTR)codepage,&charset,TCI_SRCCODEPAGE);
        SendMessageW(focus,WM_INPUTLANGCHANGE,charset.ciCharset,(LPARAM)layout);
    }
    SetLastError(error);
    return previous;
}
