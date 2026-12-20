/*
 * Unicode Edit for ordinary guest children. Use Wine's selection and limit
 * entry points and the desktop USER/GDI input, focus and paint paths.
 */
/* Windows 10 edit messages missing from the bundled MinGW commctrl.h. */
#ifndef EM_SETCARETINDEX
#define EM_SETCARETINDEX  0x1511
#define EM_GETCARETINDEX  0x1512
#define EM_FILELINEFROMCHAR 0x1513
#define EM_FILELINEINDEX  0x1514
#define EM_FILELINELENGTH 0x1515
#define EM_GETFILELINE    0x1516
#define EM_GETFILELINECOUNT 0x1517
#endif

typedef struct compact_edit_state {
    HWND hwnd;
    DWORD style, ex_style;
    HLOCAL buffer;
    BOOL app_owned;
    WCHAR *text, *undo;
    UINT length, capacity, buffer_limit;
    UINT selection_start, selection_end;
    UINT undo_first, undo_last, undo_length;
    UINT first_line;
    HFONT font;
    WCHAR password_char;
    BOOL modified, dragging;
} EDITSTATE;

#define ORDER_UINT(a,b) do { if ((a)>(b)) { UINT t=(a); (a)=(b); (b)=t; } } while (0)
#include "wine-user32-edit.inc"
#undef ORDER_UINT

static const WCHAR edit_property[]=L"ExecuteUnicodeEdit";
static RTL_CRITICAL_SECTION edit_class_lock={.LockCount=-1};
static ATOM production_edit_atom;
static HFONT edit_default_font;
__declspec(dllimport) WCHAR NTAPI RtlDowncaseUnicodeChar(WCHAR);
__declspec(dllimport) WCHAR NTAPI RtlUpcaseUnicodeChar(WCHAR);

static EDITSTATE *edit_state(HWND hwnd)
{
    if (GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId()) return NULL;
    return GetPropW(hwnd,edit_property);
}

static void edit_notify(HWND hwnd, UINT code)
{
    HWND parent=GetParent(hwnd);
    if (!parent || IsWindowInDestroy(hwnd) || IsWindowInDestroy(parent)) return;
    SendMessageW(parent,WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(hwnd),code),(LPARAM)hwnd);
}

static UINT edit_length(const WCHAR *text)
{
    UINT length=0;
    if (text) while (length<INT_MAX-1 && text[length]) ++length;
    return length;
}

static BOOL edit_reserve(EDITSTATE *es, UINT length)
{
    if (length<es->capacity) return TRUE;
    UINT current=es->capacity ? es->capacity : 32;
    UINT required=length+1;
    while (current<required && current<INT_MAX/2) current*=2;
    if (current<required) current=required;
    SIZE_T bytes=(SIZE_T)current*sizeof(WCHAR);
    if (es->buffer) {
        LocalUnlock(es->buffer);
        HLOCAL grown=LocalReAlloc(es->buffer,bytes,LMEM_MOVEABLE|LMEM_ZEROINIT);
        if (grown) es->buffer=grown;
        es->text=LocalLock(es->buffer);
        if (!grown || !es->text) return FALSE;
    } else {
        es->buffer=LocalAlloc(LMEM_MOVEABLE|LMEM_ZEROINIT,bytes);
        if (!es->buffer || !(es->text=LocalLock(es->buffer))) return FALSE;
    }
    es->capacity=current;
    return TRUE;
}

static void edit_unlock(EDITSTATE *es)
{
    if (es->text) LocalUnlock(es->buffer);
    es->text=NULL;
}

static void edit_free_buffer(EDITSTATE *es)
{
    edit_unlock(es);
    if (es->buffer && !es->app_owned) LocalFree(es->buffer);
}

static void edit_clear_undo(EDITSTATE *es)
{
    if (es->undo) HeapFree(GetProcessHeap(),0,es->undo);
    es->undo=NULL;
    es->undo_first=es->undo_last=es->undo_length=0;
}

static BOOL edit_line_break(WCHAR ch) { return ch==L'\r' || ch==L'\n'; }
static BOOL edit_pair(WCHAR left, WCHAR right)
{
    return (left==L'\r' && right==L'\n') ||
           (left>=0xd800 && left<=0xdbff && right>=0xdc00 && right<=0xdfff);
}

static UINT edit_right(const EDITSTATE *es, UINT index)
{
    if (index>=es->length) return es->length;
    return index+1+(index+1<es->length && edit_pair(es->text[index],es->text[index+1]));
}

static UINT edit_left(const EDITSTATE *es, UINT index)
{
    if (!index) return 0;
    return index-1-(index>1 && edit_pair(es->text[index-2],es->text[index-1]));
}

static UINT edit_line_end(const EDITSTATE *es, UINT index)
{
    while (index<es->length && !edit_line_break(es->text[index])) ++index;
    return index;
}

static UINT edit_line_index(const EDITSTATE *es, UINT line)
{
    UINT index=0;
    while (line) {
        index=edit_line_end(es,index);
        if (index==es->length) return UINT_MAX;
        index=edit_right(es,index);
        --line;
    }
    return index;
}

static UINT edit_index_line(const EDITSTATE *es, UINT index)
{
    UINT line=0;
    for (UINT next=0; next<index;) {
        next=edit_line_end(es,next);
        if (next>=index || next==es->length) break;
        next=edit_right(es,next);
        if (next<=index) ++line;
    }
    return line;
}

static HFONT edit_stock_font(void)
{
    EnterCriticalSection(&edit_class_lock);
    if (!edit_default_font) {
        LOGFONTW request={.lfHeight=-14,.lfWeight=FW_NORMAL,.lfCharSet=DEFAULT_CHARSET,
                          .lfFaceName=L"Tahoma"};
        edit_default_font=CreateFontIndirectW(&request);
    }
    HFONT font=edit_default_font;
    LeaveCriticalSection(&edit_class_lock);
    return font;
}

static HGDIOBJ edit_select_font(HDC dc, const EDITSTATE *es, INT *height)
{
    HFONT font=es->font ? es->font : edit_stock_font();
    HGDIOBJ old=font ? SelectObject(dc,font) : NULL;
    TEXTMETRICW metrics;
    if ((!old || old==HGDI_ERROR || !GetTextMetricsW(dc,&metrics)) && es->font) {
        if (old && old!=HGDI_ERROR) SelectObject(dc,old);
        font=edit_stock_font();
        old=font ? SelectObject(dc,font) : NULL;
    }
    if (!old || old==HGDI_ERROR) return NULL;
    if (!GetTextMetricsW(dc,&metrics) || metrics.tmHeight<=0) {
        SelectObject(dc,old);
        return NULL;
    }
    *height=metrics.tmHeight;
    return old;
}

/* Use the same glyphs for hit testing, the caret and both paint passes.
 * If the mask allocation fails, leave the field blank. */
static WCHAR *edit_display_text(const EDITSTATE *es)
{
    if (!es->password_char || !es->length) return es->text;
    WCHAR *mask=HeapAlloc(GetProcessHeap(),0,(SIZE_T)es->length*sizeof(*mask));
    if (mask) for (UINT i=0;i<es->length;++i) mask[i]=es->password_char;
    return mask;
}

static INT edit_extent(HDC dc, const WCHAR *text, UINT start, UINT end)
{
    SIZE size={0};
    if (end>start) GetTextExtentPoint32W(dc,text+start,end-start,&size);
    return size.cx;
}

static void edit_scroll_caret(EDITSTATE *es)
{
    if (!(es->style&ES_MULTILINE)) return;
    UINT line=edit_index_line(es,es->selection_end);
    RECT rect;
    HDC dc=DisplayWindowDC(es->hwnd);
    INT height=0;
    HGDIOBJ saved=dc ? edit_select_font(dc,es,&height) : NULL;
    if (saved) SelectObject(dc,saved);
    UINT visible=height && GetClientRect(es->hwnd,&rect) && rect.bottom>4 ?
        (rect.bottom-4)/height : 1;
    if (!visible) visible=1;
    if (line<es->first_line) es->first_line=line;
    else if (line-es->first_line>=visible) es->first_line=line-visible+1;
}

/* Compact Edit paints its own insertion point, so it must also deliver
 * the location event normally emitted by the system caret. */
static void edit_caret_changed(EDITSTATE *es, UINT previous)
{
    if (previous!=es->selection_end && GetFocus()==es->hwnd)
        NotifyWinEvent(EVENT_OBJECT_LOCATIONCHANGE,es->hwnd,OBJID_CARET,CHILDID_SELF);
}

static void edit_select(EDITSTATE *es, UINT start, UINT end)
{
    UINT previous=es->selection_end;
    if (start==UINT_MAX) start=end=es->selection_end;
    es->selection_start=min(start,es->length);
    es->selection_end=min(end,es->length);
    edit_scroll_caret(es);
    InvalidateRect(es->hwnd,NULL,FALSE);
    edit_caret_changed(es,previous);
}

static BOOL edit_replace(EDITSTATE *es, UINT first, UINT last, const WCHAR *text, UINT inserted,
                         BOOL undo, BOOL notify, BOOL honor_limit)
{
    const HWND hwnd=es->hwnd;
    UINT retained=es->length-(last-first);
    if (inserted>INT_MAX-1-retained || (honor_limit && inserted &&
        (retained>=es->buffer_limit || inserted>es->buffer_limit-retained))) {
        edit_notify(hwnd,EN_MAXTEXT);
        return FALSE;
    }
    UINT length=retained+inserted;
    WCHAR *saved=NULL;
    if (undo) {
        saved=HeapAlloc(GetProcessHeap(),0,((SIZE_T)(last-first)+1)*sizeof(WCHAR));
        if (!saved) goto no_memory;
        for (UINT i=first;i<last;++i) saved[i-first]=es->text[i];
    }
    if (!edit_reserve(es,length)) goto no_memory;
    if (first+inserted>last) {
        for (UINT i=es->length;i>last;--i) es->text[first+inserted+i-last-1]=es->text[i-1];
    } else {
        for (UINT i=last;i<es->length;++i) es->text[first+inserted+i-last]=es->text[i];
    }
    for (UINT i=0;i<inserted;++i) es->text[first+i]=text[i];
    es->text[length]=0;
    es->length=length;
    edit_clear_undo(es);
    if (saved) {
        es->undo=saved;
        es->undo_first=first;
        es->undo_last=first+inserted;
        es->undo_length=last-first;
    }
    UINT previous=es->selection_end;
    es->modified=notify;
    es->selection_start=es->selection_end=notify ? first+inserted : 0;
    if (!notify) es->first_line=0;
    edit_scroll_caret(es);
    InvalidateRect(hwnd,NULL,FALSE);
    edit_caret_changed(es,previous);
    if (notify) {
        edit_notify(hwnd,EN_UPDATE);
        if (edit_state(hwnd)==es) edit_notify(hwnd,EN_CHANGE);
    }
    return TRUE;
no_memory:
    if (saved) HeapFree(GetProcessHeap(),0,saved);
    edit_notify(hwnd,EN_ERRSPACE);
    return FALSE;
}

static BOOL edit_replace_selection(EDITSTATE *es, const WCHAR *text, UINT length, BOOL undo)
{
    UINT start=es->selection_start,end=es->selection_end;
    if (start>end) { UINT swap=start; start=end; end=swap; }
    return edit_replace(es,start,end,text,length,undo,TRUE,TRUE);
}

static void edit_copy(EDITSTATE *es, BOOL cut)
{
    UINT start=min(es->selection_start,es->selection_end),end=max(es->selection_start,es->selection_end);
    if (start==end || (es->style&ES_PASSWORD) || !OpenClipboard(es->hwnd)) return;
    HGLOBAL handle=GlobalAlloc(GMEM_MOVEABLE,((SIZE_T)(end-start)+1)*sizeof(WCHAR));
    WCHAR *buffer=handle ? GlobalLock(handle) : NULL;
    BOOL copied=FALSE;
    if (buffer) {
        for (UINT i=start;i<end;++i) buffer[i-start]=es->text[i];
        buffer[end-start]=0;
        GlobalUnlock(handle);
        copied=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,handle);
    }
    if (handle && !copied) GlobalFree(handle);
    CloseClipboard();
    if (copied && cut && !(es->style&ES_READONLY)) edit_replace_selection(es,NULL,0,TRUE);
}

static void edit_paste(EDITSTATE *es)
{
    if ((es->style&ES_READONLY) || !OpenClipboard(es->hwnd)) return;
    HGLOBAL handle=GetClipboardData(CF_UNICODETEXT);
    const WCHAR *text=handle ? GlobalLock(handle) : NULL;
    WCHAR *copy=NULL;
    UINT length=0;
    if (text) {
        SIZE_T size=GlobalSize(handle)/sizeof(WCHAR);
        while (length<size && text[length] && ((es->style&ES_MULTILINE) || !edit_line_break(text[length])))
            ++length;
        if (length) {
            copy=HeapAlloc(GetProcessHeap(),0,(SIZE_T)length*sizeof(WCHAR));
            if (copy) for (UINT i=0;i<length;++i) copy[i]=text[i];
        }
        GlobalUnlock(handle);
    }
    CloseClipboard();
    if (copy) {
        edit_replace_selection(es,copy,length,TRUE);
        HeapFree(GetProcessHeap(),0,copy);
    }
}

/* A borderless, single-line edit (including the child of a combo)
 * already receives its text rectangle. Use the same origin for input. */
static BOOL edit_inset(const EDITSTATE *es)
{
    return (es->style&(WS_BORDER|ES_MULTILINE)) || (es->ex_style&WS_EX_CLIENTEDGE);
}

static UINT edit_hit(const EDITSTATE *es, INT x, INT y)
{
    const HDC dc=DisplayWindowDC(es->hwnd);
    INT height=0;
    const HGDIOBJ saved=dc ? edit_select_font(dc,es,&height) : NULL;
    if (!saved) return es->selection_end;
    if (edit_inset(es)) { x-=3; y-=2; }
    UINT line=es->first_line+(y>0 ? y/height : 0);
    UINT left=edit_line_index(es,line);
    if (left==UINT_MAX) left=es->length;
    UINT index=left,end=edit_line_end(es,left);
    INT previous=0;
    WCHAR *text=edit_display_text(es);
    while (text && index<end && x>0) {
        UINT right=edit_right(es,index);
        INT next=edit_extent(dc,text,left,right);
        if (x<previous+(next-previous)/2) break;
        previous=next;
        index=right;
    }
    if (text && text!=es->text) HeapFree(GetProcessHeap(),0,text);
    SelectObject(dc,saved);
    return index;
}

static LRESULT edit_paint(HWND hwnd, const EDITSTATE *es)
{
    PAINTSTRUCT paint;
    HDC dc=BeginPaint(hwnd,&paint);
    if (!dc) return 0;
    RECT rect;
    if (!GetClientRect(hwnd,&rect)) rect=paint.rcPaint;
    FillRect(dc,&rect,GetSysColorBrush(COLOR_WINDOW));
    if ((es->style&WS_BORDER) || (es->ex_style&WS_EX_CLIENTEDGE))
        FrameRect(dc,&rect,GetSysColorBrush(COLOR_WINDOWFRAME));
    if (edit_inset(es)) InflateRect(&rect,-3,-2);
    INT height=0;
    HGDIOBJ old=edit_select_font(dc,es,&height);
    if (old && rect.left<rect.right && rect.top<rect.bottom) {
        BOOL focused=GetFocus()==hwnd;
        UINT first=min(es->selection_start,es->selection_end),last=max(es->selection_start,es->selection_end);
        UINT start=edit_line_index(es,es->first_line);
        WCHAR *text=edit_display_text(es);
        INT mode=SetBkMode(dc,TRANSPARENT);
        COLORREF color=SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));
        for (INT y=rect.top;start<=es->length && y<rect.bottom;y+=height) {
            UINT end=edit_line_end(es,start);
            INT x=rect.left;
            if (text) {
                if (end>start) ExtTextOutW(dc,x,y,ETO_CLIPPED,&rect,text+start,end-start,NULL);
                if ((focused || es->style&ES_NOHIDESEL) && first!=last && first<=end && last>start) {
                    UINT left=max(first,start),right=min(last,end);
                    INT from=x+edit_extent(dc,text,start,left),to=x+edit_extent(dc,text,start,right);
                    if (last>end && end<es->length) to+=4;
                    RECT selected={from,y,to,y+height},clip;
                    if (IntersectRect(&clip,&selected,&rect)) {
                        FillRect(dc,&clip,GetSysColorBrush(COLOR_HIGHLIGHT));
                        SetTextColor(dc,GetSysColor(COLOR_HIGHLIGHTTEXT));
                        if (right>left) ExtTextOutW(dc,from,y,ETO_CLIPPED,&clip,text+left,right-left,NULL);
                        SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));
                    }
                }
                if (focused && es->selection_end>=start && es->selection_end<=end) {
                    INT caret=x+edit_extent(dc,text,start,es->selection_end);
                    RECT insertion={caret,y,caret+1,y+height},clip;
                    if (IntersectRect(&clip,&insertion,&rect))
                        FillRect(dc,&clip,GetSysColorBrush(COLOR_WINDOWTEXT));
                }
            }
            if (end==es->length || !(es->style&ES_MULTILINE)) break;
            start=edit_right(es,end);
        }
        if (text && text!=es->text) HeapFree(GetProcessHeap(),0,text);
        SetTextColor(dc,color);
        if (mode) SetBkMode(dc,mode);
        SelectObject(dc,old);
    }
    EndPaint(hwnd,&paint);
    return 0;
}
static BOOL edit_word_char(WCHAR ch)
{
    return ch>=0x80 || (ch>=L'0' && ch<=L'9') ||
        (ch>=L'A' && ch<=L'Z') || (ch>=L'a' && ch<=L'z') || ch==L'_';
}

static UINT edit_word_move(const EDITSTATE *es, UINT index, BOOL forward)
{
    if (forward) {
        while (index<es->length && edit_word_char(es->text[index])) index=edit_right(es,index);
        while (index<es->length && !edit_word_char(es->text[index])) index=edit_right(es,index);
    } else {
        while (index && !edit_word_char(es->text[edit_left(es,index)])) index=edit_left(es,index);
        while (index && edit_word_char(es->text[edit_left(es,index)])) index=edit_left(es,index);
    }
    return index;
}

static BOOL edit_undo(EDITSTATE *es)
{
    if ((es->style&ES_READONLY) || !es->undo) return FALSE;
    return edit_replace(es,es->undo_first,es->undo_last,es->undo,es->undo_length,TRUE,TRUE,FALSE);
}

static BOOL edit_keydown(EDITSTATE *es, UINT key)
{
    BOOL shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
    BOOL control=(GetKeyState(VK_CONTROL)&0x8000)!=0;
    if (GetKeyState(VK_MENU)&0x8000) return FALSE;
    UINT index=es->selection_end,anchor=es->selection_start;
    UINT first=min(index,anchor),last=max(index,anchor);
    switch (key) {
    case 'A': if (control) { edit_select(es,0,es->length); return TRUE; } return FALSE;
    case 'C': if (control) { edit_copy(es,FALSE); return TRUE; } return FALSE;
    case 'X': if (control) { edit_copy(es,TRUE); return TRUE; } return FALSE;
    case 'V': if (control) { edit_paste(es); return TRUE; } return FALSE;
    case 'Z': if (control) { edit_undo(es); return TRUE; } return FALSE;
    case VK_LEFT:
        index=!shift && first!=last ? first : control ? edit_word_move(es,index,FALSE) : edit_left(es,index);
        break;
    case VK_RIGHT:
        index=!shift && first!=last ? last : control ? edit_word_move(es,index,TRUE) : edit_right(es,index);
        break;
    case VK_HOME:
        index=control ? 0 : edit_line_index(es,edit_index_line(es,index));
        break;
    case VK_END:
        index=control ? es->length : edit_line_end(es,index);
        break;
    case VK_UP:
    case VK_DOWN: {
        if (!(es->style&ES_MULTILINE)) return FALSE;
        UINT line=edit_index_line(es,index);
        if (key==VK_UP && !line) index=0;
        else {
            UINT start=edit_line_index(es,line);
            UINT target=edit_line_index(es,key==VK_UP ? line-1 : line+1);
            if (target==UINT_MAX) index=es->length;
            else {
                UINT column=index-start;
                index=min(target+column,edit_line_end(es,target));
                if (index>target && index<es->length && edit_pair(es->text[index-1],es->text[index]))
                    --index;
            }
        }
        break;
    }
    case VK_BACK:
    case VK_DELETE:
        if (es->style&ES_READONLY) return TRUE;
        if (first==last) {
            if (key==VK_BACK) first=control ? edit_word_move(es,first,FALSE) : edit_left(es,first);
            else last=control ? edit_word_move(es,last,TRUE) : edit_right(es,last);
        }
        if (first!=last) edit_replace(es,first,last,NULL,0,TRUE,TRUE,TRUE);
        return TRUE;
    case VK_RETURN:
        if (!(es->style&ES_MULTILINE)) return FALSE;
        if (!(es->style&ES_READONLY)) edit_replace_selection(es,L"\r\n",2,TRUE);
        return TRUE;
    default:
        return FALSE;
    }
    edit_select(es,shift ? anchor : index,index);
    return TRUE;
}

static LRESULT edit_dispatch(HWND hwnd, EDITSTATE *es, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_GETTEXTLENGTH: return es->length;
    case WM_GETTEXT: {
        if (!wp || !lp) return 0;
        UINT length=min(wp-1,es->length);
        WCHAR *out=(void *)lp;
        for (UINT i=0;i<length;++i) out[i]=es->text[i];
        out[length]=0;
        return length;
    }
    case WM_SETTEXT: {
        const WCHAR *text=(const WCHAR *)lp;
        BOOL single=!(es->style&ES_MULTILINE);
        BOOL result=edit_replace(es,0,es->length,text,edit_length(text),FALSE,FALSE,FALSE);
        if (result && single) {
            edit_notify(hwnd,EN_UPDATE);
            if (edit_state(hwnd)==es) edit_notify(hwnd,EN_CHANGE);
        }
        return result;
    }
    case EM_GETCARETINDEX: return es->selection_end;
    case EM_SETCARETINDEX: edit_select(es,min(wp,es->length),min(wp,es->length)); return TRUE;
    case EM_GETSEL: return EDIT_EM_GetSel(es,(UINT *)wp,(UINT *)lp);
    case EM_SETSEL: edit_select(es,(UINT)wp,(UINT)lp); return 0;
    case EM_REPLACESEL:
        if (!(es->style&ES_READONLY)) edit_replace_selection(es,(const WCHAR *)lp,edit_length((const WCHAR *)lp),!!wp);
        return 0;
    case EM_GETMODIFY: return es->modified;
    case EM_SETMODIFY: es->modified=!!wp; return 0;
    case EM_GETLIMITTEXT: return es->buffer_limit;
    case EM_GETPASSWORDCHAR: return es->password_char;
    case EM_SETPASSWORDCHAR: {
        WCHAR ch=(WCHAR)wp;
        if (es->password_char==ch) return TRUE;
        LONG style=GetWindowLongW(hwnd,GWL_STYLE);
        es->password_char=ch;
        if (ch) es->style|=ES_PASSWORD;
        else es->style&=~ES_PASSWORD;
        SetWindowLongW(hwnd,GWL_STYLE,ch ? style|ES_PASSWORD : style&~ES_PASSWORD);
        InvalidateRect(hwnd,NULL,TRUE);
        return TRUE;
    }
    case EM_LIMITTEXT: EDIT_EM_SetLimitText(es,(UINT)wp); return 0;
    case EM_SETREADONLY:
        if (wp) es->style|=ES_READONLY;
        else es->style&=~ES_READONLY;
        return TRUE;
    case EM_CANUNDO: return es->undo!=NULL;
    case EM_EMPTYUNDOBUFFER: edit_clear_undo(es); return 0;
    case EM_UNDO:
    case WM_UNDO: return edit_undo(es);
    /* This control currently stores physical lines without soft wrapping. */
    case EM_GETFILELINECOUNT:
    case EM_GETLINECOUNT: return es->style&ES_MULTILINE ? edit_index_line(es,es->length)+1 : 1;
    case EM_FILELINEINDEX:
    case EM_LINEINDEX: {
        UINT line=(INT)wp<0 ? edit_index_line(es,es->selection_end) : (UINT)wp;
        UINT index=edit_line_index(es,line);
        return index==UINT_MAX ? -1 : (LRESULT)index;
    }
    case EM_FILELINEFROMCHAR:
    case EM_LINEFROMCHAR:
        return edit_index_line(es,(INT)wp<0 ? min(es->selection_start,es->selection_end) : min(wp,es->length));
    case EM_FILELINELENGTH:
    case EM_LINELENGTH: {
        UINT line=(INT)wp<0 ? edit_index_line(es,es->selection_end) : edit_index_line(es,min(wp,es->length));
        UINT start=edit_line_index(es,line);
        return edit_line_end(es,start)-start;
    }
    case EM_GETFILELINE:
    case EM_GETLINE: {
        UINT start=edit_line_index(es,(UINT)wp);
        if (start==UINT_MAX || !lp) return 0;
        WCHAR *out=(WCHAR *)lp;
        UINT length=min(*out,edit_line_end(es,start)-start);
        for (UINT i=0;i<length;++i) out[i]=es->text[start+i];
        return length;
    }
    case EM_GETFIRSTVISIBLELINE: return es->first_line;
    case EM_SCROLLCARET: edit_scroll_caret(es); InvalidateRect(hwnd,NULL,FALSE); return 0;
    case EM_LINESCROLL:
    case WM_MOUSEWHEEL: {
        INT step=message==EM_LINESCROLL ? (INT)lp : -3*GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA;
        INT64 line=(INT64)es->first_line+step;
        es->first_line=min(max(line,0),edit_index_line(es,es->length));
        InvalidateRect(hwnd,NULL,FALSE);
        return message==EM_LINESCROLL;
    }
    case WM_COPY: edit_copy(es,FALSE); return 0;
    case WM_CUT: edit_copy(es,TRUE); return 0;
    case WM_PASTE: edit_paste(es); return 0;
    case WM_CLEAR:
        if (!(es->style&ES_READONLY)) edit_replace_selection(es,NULL,0,TRUE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTCHARS|DLGC_HASSETSEL|DLGC_WANTARROWS|
            ((es->style&ES_WANTRETURN) ? DLGC_WANTALLKEYS : 0);
    case WM_GETFONT: return (LRESULT)es->font;
    case WM_SETFONT:
        es->font=(HFONT)wp;
        if (LOWORD(lp)) InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        es->dragging=FALSE;
        InvalidateRect(hwnd,NULL,FALSE);
        edit_notify(hwnd,message==WM_SETFOCUS ? EN_SETFOCUS : EN_KILLFOCUS);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp)==HTCLIENT) {
            HCURSOR cursor=LoadCursorW(NULL,MAKEINTRESOURCEW(32513));
            if (cursor) {
                SetCursor(cursor);
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        if (edit_state(hwnd)!=es) return 0;
        UINT index=edit_hit(es,(SHORT)LOWORD(lp),(SHORT)HIWORD(lp));
        edit_select(es,(wp&MK_SHIFT) ? es->selection_start : index,index);
        es->dragging=TRUE;
        return 0;
    }
    case WM_MOUSEMOVE:
        if (es->dragging && wp&MK_LBUTTON)
            edit_select(es,es->selection_start,edit_hit(es,(SHORT)LOWORD(lp),(SHORT)HIWORD(lp)));
        return 0;
    case WM_LBUTTONUP:
        es->dragging=FALSE;
        return 0;
    case WM_PAINT: return edit_paint(hwnd,es);
    case WM_KEYDOWN:
        if (edit_keydown(es,(UINT)wp)) return 0;
        break;
    case WM_CHAR: {
        WCHAR ch=(WCHAR)wp;
        if (wp<=0xffff && ch>=0x20 && ch!=0x7f && !(es->style&ES_READONLY) &&
            (!(es->style&ES_NUMBER) || (ch>=L'0' && ch<=L'9'))) {
            if (es->style&ES_UPPERCASE) ch=RtlUpcaseUnicodeChar(ch);
            if (es->style&ES_LOWERCASE) ch=RtlDowncaseUnicodeChar(ch);
            edit_replace_selection(es,&ch,1,TRUE);
        }
        return 0;
    }
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}

/* Like Wine's Unicode Edit, expose the movable local allocation itself.
 * EM_GETHANDLE transfers ownership to the application. The control must
 * remain usable while the caller reallocates or replaces that handle. */
static void edit_set_handle(EDITSTATE *es,HLOCAL handle)
{
    if (!handle || !(es->style&ES_MULTILINE)) return;
    SIZE_T capacity=LocalSize(handle)/sizeof(WCHAR);
    if (!capacity || capacity>INT_MAX) return;
    WCHAR *text=LocalLock(handle);
    if (!text) return;
    UINT length=0;
    while (length<capacity && text[length]) ++length;
    if (length==capacity) {
        LocalUnlock(handle);
        return;
    }
    BOOL nested=es->text!=NULL;
    edit_unlock(es);
    if (es->buffer!=handle && !es->app_owned) LocalFree(es->buffer);
    es->buffer=handle;
    es->app_owned=FALSE;
    es->text=text;
    es->length=length;
    es->capacity=(UINT)capacity;
    es->selection_start=es->selection_end=es->first_line=0;
    es->modified=FALSE;
    edit_clear_undo(es);
    if (!nested) edit_unlock(es);
    InvalidateRect(es->hwnd,NULL,TRUE);
}

static LRESULT CALLBACK production_edit_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    EDITSTATE *es=edit_state(hwnd);
    if (message==WM_NCCREATE) {
        const CREATESTRUCTW *create=(const void *)lp;
        if (!create || !create->hwndParent || !(create->style&WS_CHILD) ||
            !IsWindowUnicode(hwnd)) return FALSE;
        es=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*es));
        if (!es) return FALSE;
        es->hwnd=hwnd;
        es->style=create->style;
        if (es->style&ES_MULTILINE) es->style&=~ES_PASSWORD;
        else if (es->style&ES_PASSWORD) es->password_char=L'*';
        es->ex_style=create->dwExStyle;
        es->buffer_limit=30000;
        UINT length=edit_length(create->lpszName);
        if (!edit_reserve(es,length) || !SetPropW(hwnd,edit_property,es)) {
            edit_free_buffer(es);
            HeapFree(GetProcessHeap(),0,es);
            return FALSE;
        }
        for (UINT i=0;i<length;++i) es->text[i]=create->lpszName[i];
        es->text[length]=0;
        es->length=length;
        edit_unlock(es);
        return TRUE;
    }
    if (!es) return DefWindowProcW(hwnd,message,wp,lp);
    switch (message) {
    case WM_NCDESTROY:
        RemovePropW(hwnd,edit_property);
        edit_clear_undo(es);
        edit_free_buffer(es);
        HeapFree(GetProcessHeap(),0,es);
        return DefWindowProcW(hwnd,message,wp,lp);
    case EM_GETHANDLE:
        if (!(es->style&ES_MULTILINE)) return 0;
        es->app_owned=TRUE;
        return (LRESULT)es->buffer;
    case EM_SETHANDLE:
        edit_set_handle(es,(HLOCAL)wp);
        return 0;
    }
    /* Nested callbacks share the outer lock. Never retain the address
     * across a return to a caller which may use LocalReAlloc. */
    if (es->text) return edit_dispatch(hwnd,es,message,wp,lp);
    if (!(es->text=LocalLock(es->buffer))) return 0;
    if (es->app_owned) {
        es->capacity=(UINT)min(LocalSize(es->buffer)/sizeof(WCHAR),INT_MAX);
        if (!es->capacity || es->length>=es->capacity) {
            edit_unlock(es);
            return 0;
        }
    }
    LRESULT result=edit_dispatch(hwnd,es,message,wp,lp);
    if (edit_state(hwnd)==es) edit_unlock(es);
    return result;
}

static LPCWSTR production_edit_class(LPCWSTR name)
{
    if (!name || IS_INTRESOURCE(name) || CompareStringOrdinal(name,-1,L"Edit",-1,TRUE)!=CSTR_EQUAL)
        return name;
    EnterCriticalSection(&edit_class_lock);
    if (!production_edit_atom) {
        const WNDCLASSEXW info={.cbSize=sizeof(info),.lpfnWndProc=production_edit_proc,
            .style=CS_DBLCLKS|CS_PARENTDC|CS_GLOBALCLASS,
            /* Wine win32u/class.c keeps the legacy 6-byte Edit layout on PE32. */
            .cbWndExtra=sizeof(void *)==4 ? 6 : 8,
            .hInstance=GetModuleHandleW(L"user32.dll"),.lpszClassName=L"Edit"};
        production_edit_atom=register_class_ex_w(&info);
    }
    const ATOM atom=production_edit_atom;
    LeaveCriticalSection(&edit_class_lock);
    return atom ? MAKEINTRESOURCEW(atom) : name;
}
