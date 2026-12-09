/*
 * Isolated Unicode single-line Edit diagnostic. Behavior references:
 * Wine user32/edit.c EDIT_WM_GetText, EDIT_WM_SetText, EDIT_WM_Paint and
 * notify_parent. Do not route native/ANSI Edit or give this variant default
 * built-in priority: it doesn't implement regular Edit class parity.
 */
#define EDIT_FIXTURE_UNITS 256
#define EDIT_DEFAULT_LIMIT 30000
#define EDIT_ADVANCED_LIMIT 0x7ffffffeU
static const WCHAR edit_fixture_class_name[]=L"Edit";
static ATOM edit_fixture_atom;
static struct edit_fixture_state {
    struct edit_fixture_state *next;
    HWND hwnd;
    HFONT font; /* WM_SETFONT borrows the guest handle. */
    UINT length,caret,limit;
    BOOL modified;
    WCHAR text[EDIT_FIXTURE_UNITS+1];
} *edit_fixture_windows;

static BOOL edit_fixture_owned(HWND hwnd)
{
    DWORD pid=0;
    const DWORD tid=GetWindowThreadProcessId(hwnd,&pid);
    return tid && tid==GetCurrentThreadId() && pid==GetCurrentProcessId() && IsWindowUnicode(hwnd);
}

static struct edit_fixture_state *edit_fixture_find(HWND hwnd)
{
    for (struct edit_fixture_state *state=edit_fixture_windows;state;state=state->next)
        if (state->hwnd==hwnd && edit_fixture_owned(hwnd)) return state;
    return NULL;
}

static BOOL edit_fixture_name(LPCWSTR name)
{
    if (IS_INTRESOURCE(name)) return edit_fixture_atom && (UINT_PTR)name==edit_fixture_atom;
    for (UINT i=0;;i++) {
        WCHAR a=name[i],b=edit_fixture_class_name[i];
        if (a==b && !b) return TRUE;
        if ((a|0x20)!=(b|0x20) || !a || !b) return FALSE;
    }
}

static BOOL edit_fixture_put(struct edit_fixture_state *state,LPCWSTR text)
{
    UINT len=0;
    if (text) {
        while (len<=EDIT_FIXTURE_UNITS && text[len]) {
            if (text[len]==L'\r' || text[len]==L'\n' || text[len]==L'\t') return FALSE;
            len++;
        }
        if (len>EDIT_FIXTURE_UNITS) return FALSE;
    }
    for (UINT i=0;i<len;i++) state->text[i]=text[i];
    state->text[len]=0;
    state->length=len;
    state->caret=0;
    return TRUE;
}

static BOOL edit_fixture_notify(HWND hwnd,UINT code)
{
    if (!edit_fixture_find(hwnd) || IsWindowInDestroy(hwnd)) return FALSE;
    const HWND parent=GetParent(hwnd);
    if (!parent || !edit_fixture_owned(parent) || IsWindowInDestroy(parent)) return FALSE;
    const UINT_PTR id=(UINT_PTR)GetWindowLongPtrW(hwnd,GWLP_ID);
    const WNDPROC proc=window_procedure(parent);
    if (proc) proc(parent,WM_COMMAND,MAKEWPARAM((WORD)id,code),(LPARAM)hwnd);
    /* A real synchronous parent handler can destroy or mutate its child.
     * Never retain state or invoke another callback before a fresh lookup. */
    return proc && edit_fixture_find(hwnd) && !IsWindowInDestroy(hwnd);
}

static BOOL edit_fixture_font(HFONT font)
{
    LOGFONTW info;
    return font && GetObjectW(font,sizeof(info),&info)==sizeof(info);
}

static LRESULT edit_fixture_paint(HWND hwnd,const struct edit_fixture_state *state)
{
    PAINTSTRUCT paint;
    const HDC dc=BeginPaint(hwnd,&paint);
    if (!dc) return 0;
    const BOOL focused=GetFocus()==hwnd;
    const HBRUSH back=CreateSolidBrush(RGB(250,250,250));
    const HBRUSH edge=CreateSolidBrush(focused ? RGB(33,100,212) : RGB(98,106,119));
    const RECT whole=paint.rcPaint;
    if (edge) { FillRect(dc,&whole,edge); DeleteObject(edge); }
    const RECT text={whole.left+1,whole.top+1,whole.right-1,whole.bottom-1};
    if (text.left<text.right && text.top<text.bottom && back) FillRect(dc,&text,back);
    if (back) DeleteObject(back);
    if (edit_fixture_font(state->font) && state->length && text.left<text.right-3 && text.top<text.bottom-2) {
        const HGDIOBJ old=SelectObject(dc,state->font);
        if (old && old!=HGDI_ERROR) {
            const INT mode=SetBkMode(dc,TRANSPARENT);
            ExtTextOutW(dc,text.left+3,text.top+2,ETO_CLIPPED,&text,state->text,state->length,NULL);
            if (mode) SetBkMode(dc,mode);
            SelectObject(dc,old);
        }
    }
    EndPaint(hwnd,&paint);
    return 0;
}

static BOOL edit_fixture_surrogate(WCHAR high,WCHAR low)
{
    return high>=0xd800 && high<=0xdbff && low>=0xdc00 && low<=0xdfff;
}

static LRESULT CALLBACK edit_fixture_proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (!edit_fixture_owned(hwnd)) return 0;
    struct edit_fixture_state *state=edit_fixture_find(hwnd);
    if (msg==WM_NCCREATE) {
        const CREATESTRUCTW *cs=(const CREATESTRUCTW *)l;
        /* Name lookup alone isn't sufficient. The creation path actually
         * registered this WndProc and supplied its authenticated atom. */
        if (state || !cs || cs->hwndParent!=GetParent(hwnd) ||
            !edit_fixture_owned(cs->hwndParent) || !(cs->style&WS_CHILD) ||
            (cs->style&~(WS_CHILD|WS_VISIBLE)) || cs->dwExStyle) return FALSE;
        state=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*state));
        if (!state) return FALSE;
        if (!edit_fixture_put(state,cs->lpszName)) {
            HeapFree(GetProcessHeap(),0,state);
            return FALSE;
        }
        state->hwnd=hwnd;
        state->limit=EDIT_DEFAULT_LIMIT;
        state->next=edit_fixture_windows;
        edit_fixture_windows=state;
        return TRUE;
    }
    if (!state) return 0;
    switch (msg) {
    case WM_CREATE:
        return 0;
    case WM_NCDESTROY: {
        struct edit_fixture_state **link=&edit_fixture_windows;
        while (*link && *link!=state) link=&(*link)->next;
        if (*link) *link=state->next;
        HeapFree(GetProcessHeap(),0,state);
        return 0;
    }
    case WM_GETTEXTLENGTH:
        return state->length;
    case WM_GETTEXT: {
        WCHAR *out=(WCHAR *)l;
        if (!out || !w || w>INT_MAX) return 0;
        const UINT count=state->length<w-1 ? state->length : w-1;
        for (UINT i=0;i<count;i++) out[i]=state->text[i];
        out[count]=0;
        return count;
    }
    case WM_SETTEXT:
        if (!edit_fixture_put(state,(LPCWSTR)l)) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        state->modified=FALSE;
        InvalidateRect(hwnd,NULL,FALSE);
        if (edit_fixture_notify(hwnd,EN_UPDATE)) edit_fixture_notify(hwnd,EN_CHANGE);
        return TRUE;
    case EM_LIMITTEXT:
        if (!l && w<=UINT32_MAX) {
            const UINT limit=(UINT)w;
            state->limit=!limit || limit>EDIT_ADVANCED_LIMIT ? EDIT_ADVANCED_LIMIT : limit;
        }
        return 0;
    case EM_GETLIMITTEXT:
        return state->limit;
    case EM_GETMODIFY:
        return state->modified;
    case EM_SETMODIFY:
        /* No pending asynchronous EN_UPDATE flag in this fixture. */
        state->modified=!!w;
        return 0;
    case WM_CHAR:
        if (GetFocus()==hwnd && w>=0x20 && w<=0xfffd && !(w>=0x7f && w<=0x9f) &&
            !(w>=0xd800 && w<=0xdfff)) {
            if (state->length>=state->limit || state->length>=EDIT_FIXTURE_UNITS) {
                edit_fixture_notify(hwnd,EN_MAXTEXT);
                return 0;
            }
            for (UINT i=state->length+1;i>state->caret;i--) state->text[i]=state->text[i-1];
            state->text[state->caret++]=(WCHAR)w;
            ++state->length;
            state->modified=TRUE;
            InvalidateRect(hwnd,NULL,FALSE);
            if (edit_fixture_notify(hwnd,EN_UPDATE)) edit_fixture_notify(hwnd,EN_CHANGE);
        }
        return 0;
    case WM_GETFONT:
        return (LRESULT)state->font;
    case WM_SETFONT:
        if (w && !edit_fixture_font((HFONT)w)) return 0;
        state->font=(HFONT)w;
        if (LOWORD(l)) InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd,NULL,FALSE);
        edit_fixture_notify(hwnd,msg==WM_SETFOCUS ? EN_SETFOCUS : EN_KILLFOCUS);
        return 0;
    case WM_PAINT:
        return edit_fixture_paint(hwnd,state);
    case WM_KEYDOWN:
        if (GetFocus()==hwnd && !((GetKeyState(VK_MENU)|GetKeyState(VK_CONTROL)|GetKeyState(VK_SHIFT))&0x8000)) {
            UINT left=state->caret,right=left;
            if (left) {
                left--;
                if (left && edit_fixture_surrogate(state->text[left-1],state->text[left])) left--;
            }
            if (right<state->length) {
                right++;
                if (right<state->length && edit_fixture_surrogate(state->text[right-1],state->text[right])) right++;
            }
            if (w==VK_LEFT) state->caret=left;
            else if (w==VK_RIGHT) state->caret=right;
            else if (w==VK_HOME) state->caret=0;
            else if (w==VK_END) state->caret=state->length;
            else if ((w==VK_BACK && left!=state->caret) || (w==VK_DELETE && right!=state->caret)) {
                const UINT first=w==VK_BACK ? left : state->caret;
                const UINT last=w==VK_BACK ? state->caret : right;
                for (UINT i=last;i<=state->length;i++) state->text[first+i-last]=state->text[i];
                state->length-=last-first;
                state->caret=first;
                state->modified=TRUE;
                InvalidateRect(hwnd,NULL,FALSE);
                if (edit_fixture_notify(hwnd,EN_UPDATE)) edit_fixture_notify(hwnd,EN_CHANGE);
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

/* Explicit opt-in lane for Edit limit and modify messages, not general
 * synchronous USER32 sending. The checked current owner/Unicode HWND and
 * real WndProc are prerequisites. */
LRESULT WINAPI SendMessageW(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if (!edit_fixture_find(hwnd) || IsWindowInDestroy(hwnd)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    if (l || !((msg==EM_LIMITTEXT && w<=UINT32_MAX) ||
        ((msg==EM_GETLIMITTEXT || msg==EM_GETMODIFY) && !w) || msg==EM_SETMODIFY)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0;
    }
    const WNDPROC proc=window_procedure(hwnd);
    if (proc) return proc(hwnd,msg,w,l);
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return 0;
}

/* Wine win32u's VK_PACKET branch extracts the Unicode code unit from
 * HIWORD and posts WM_CHAR. The server checks and consumes the exact
 * previously dequeued hardware packet; a fabricated MSG cannot insert. */
BOOL WINAPI TranslateMessage(const MSG *message)
{
    if (!message || message->message!=WM_KEYDOWN || message->wParam!=VK_PACKET ||
        !edit_fixture_find(message->hwnd) || IsWindowInDestroy(message->hwnd) ||
        (UINT_PTR)message->hwnd>UINT32_MAX ||
        ((LPARAM)(DWORD)message->lParam!=message->lParam &&
         (LPARAM)(LONG)message->lParam!=message->lParam))
        return FALSE;
    return GuiRequest(message->hwnd,GUI_EDIT_PACKET_FIXTURE,(DWORD)message->lParam,NULL)!=0;
}
