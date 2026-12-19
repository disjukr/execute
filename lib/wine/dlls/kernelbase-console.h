/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Wine's console entry points use a stream for standalone CONOUT$ and
 * the OpenConsole message protocol for pseudoconsole clients. */
static BOOL is_console_output(HANDLE handle)
{
    return ((ULONG_PTR)handle & ~(ULONG_PTR)0x0ffffffc)==0x40000003;
}

static BOOL console_error(DWORD status)
{
    SetLastError((LONG)status<0 ? RtlNtStatusToDosErrorNoTeb(status) : status);
    return FALSE;
}

/* Guard the process parameter update with the same PEB lock used by
 * the Wine standard handle and current directory APIs. */
static BOOL change_console(unsigned operation,DWORD target)
{
    BYTE *peb=RtlGetCurrentPeb();
    BYTE *params=*(BYTE **)(peb+GUEST_PEB_PROCESS_PARAMETERS);
    RTL_CRITICAL_SECTION *lock=*(RTL_CRITICAL_SECTION **)(peb+GUEST_PEB_FAST_LOCK);
    HANDLE handles[4]={0};
    if (!params || !lock || RtlEnterCriticalSection(lock)) return console_error(ERROR_INVALID_HANDLE);
    DWORD error=GuiRequest((HWND)(ULONG_PTR)target,GUI_CONSOLE_ATTACH,operation,(unsigned *)handles);
    if (!error) {
        *(HANDLE *)(params+0x10)=handles[0]; /* ConsoleHandle */
        HANDLE *std=(HANDLE *)(params+0x20);
        for (int i=0;i<3;i++)
            if (operation || is_console_output(std[i])) std[i]=handles[i+1];
    }
    RtlLeaveCriticalSection(lock);
    return !error || console_error(error);
}

BOOL WINAPI AllocConsole(void) { return change_console(1,0); }
BOOL WINAPI FreeConsole(void) { return change_console(0,0); }
BOOL WINAPI AttachConsole(DWORD pid) { return change_console(2,pid); }

/* The browser copies only the declared buffers between guest address
 * spaces. The same transport carries a server IOCTL or a client API. */
static BOOL console_request(HANDLE handle,DWORD code,void *args,DWORD size,
                            const void *extra,DWORD bytes,void *out,DWORD capacity,DWORD *returned)
{
    struct {
        void *args;
        DWORD size,bytes;
        void *output;
        DWORD capacity,returned;
        const void *extra;
    } packet={args,size,bytes,out,capacity,0,extra};
    if ((size && !args) || (bytes && !extra) || (capacity && !out))
        return console_error(ERROR_INVALID_ACCESS);
    DWORD error=GuiRequest((HWND)handle,GUI_CONDRV,code,(unsigned *)&packet);
    if (error) return console_error(error);
    if (returned) *returned=packet.returned;
    return TRUE;
}

static BOOL console_call(HANDLE handle,DWORD code,void *args,DWORD size)
{
    return console_request(handle,code,args,size,NULL,0,NULL,0,NULL);
}

static UINT console_cp(BOOL output)
{
    struct { DWORD page; BYTE output; } msg={0,output};
    DWORD saved=GetLastError();
    if (console_call(NULL,0x01000000,&msg,sizeof(msg))) return msg.page;
    if (GetLastError()!=ERROR_INVALID_HANDLE) return 0;
    SetLastError(saved);
    return CP_UTF8;
}

UINT WINAPI GetConsoleOutputCP(void) { return console_cp(TRUE); }
UINT WINAPI GetConsoleCP(void) { return console_cp(FALSE); }
__declspec(dllimport) NTSTATUS WINAPI RtlUnicodeToUTF8N(char *,DWORD,DWORD *,const WCHAR *,DWORD);

/* Input and output share a level-2 request. Send the selected channel
 * to OpenConsole so a page change is visible to every attached client. */
static BOOL set_console_cp(UINT page,BOOL output)
{
    struct { DWORD page; BYTE output; } msg={page,output};
    return console_call(NULL,0x02000004,&msg,sizeof(msg));
}

BOOL WINAPI SetConsoleCP(UINT page) { return set_console_cp(page,FALSE); }
BOOL WINAPI SetConsoleOutputCP(UINT page) { return set_console_cp(page,TRUE); }

#include "wine-console-params.inc"
enum { IOCTL_CONDRV_GET_MODE, IOCTL_CONDRV_WRITE_CONSOLE, IOCTL_CONDRV_READ_OUTPUT, IOCTL_CONDRV_WRITE_OUTPUT };

/* Wine packs a rectangle into contiguous CHAR_INFO rows. OpenConsole
 * carries its inclusive bounds in the fixed message, with the array in the
 * extra buffer. Keep the returned bounds and byte count consistent before
 * copying the selected rows back to the caller. */
static BOOL console_rectangle(HANDLE handle,BOOL write,struct condrv_output_params *p,DWORD size,
                              SMALL_RECT *result,DWORD capacity,DWORD *read)
{
    DWORD bytes=write ? size-sizeof(*p) : capacity-sizeof(*result);
    DWORD cells=bytes/sizeof(CHAR_INFO);
    if (!p->width || !cells || cells%p->width || p->mode!=CHAR_INFO_MODE_TEXTATTR)
        return console_error(ERROR_INVALID_PARAMETER);
    DWORD height=cells/p->width;
    struct { SMALL_RECT region; BYTE unicode; } msg={
        {(SHORT)p->x,(SHORT)p->y,(SHORT)(p->x+p->width-1),(SHORT)(p->y+height-1)},TRUE};
    DWORD returned=0;
    if (!console_request(handle,write ? 0x02000011 : 0x02000013,&msg,sizeof(msg),
                         write ? p+1 : NULL,write ? bytes : 0,
                         write ? NULL : result+1,write ? 0 : bytes,&returned)) return FALSE;
    int width=msg.region.Right-msg.region.Left+1, rows=msg.region.Bottom-msg.region.Top+1;
    if (width>0 && rows>0 && ((DWORD)width>p->width || (DWORD)rows>height ||
        (!write && (DWORD)width*rows>returned/sizeof(CHAR_INFO)))) return console_error(ERROR_INVALID_DATA);
    if (width<=0 || rows<=0) {
        /* Leave an empty rectangle even when the origin is SHRT_MIN. */
        msg.region=(SMALL_RECT){0,0,-1,-1};
    }
    *result=msg.region;
    if (read) *read=sizeof(*result)+returned;
    return TRUE;
}
static BOOL console_ioctl(HANDLE handle, DWORD code, void *in, DWORD units,
                          void *out, DWORD capacity, DWORD *read)
{
    if (!is_console_output(handle)) return console_error(ERROR_INVALID_HANDLE);
    DWORD channel=0;
    DWORD status=GuiRequest((HWND)(ULONG_PTR)(code==IOCTL_CONDRV_WRITE_CONSOLE || code==IOCTL_CONDRV_WRITE_OUTPUT),
                            GUI_CONSOLE_OUTPUT,(ULONG_PTR)handle,(unsigned *)&channel);
    if (status) return console_error(status);
    if (code==IOCTL_CONDRV_READ_OUTPUT || code==IOCTL_CONDRV_WRITE_OUTPUT) {
        if (!channel) return console_error(ERROR_NOT_SUPPORTED);
        return console_rectangle(handle,code==IOCTL_CONDRV_WRITE_OUTPUT,in,units,out,capacity,read);
    }
    if (code==IOCTL_CONDRV_GET_MODE) {
        if (!out) return console_error(ERROR_INVALID_ACCESS);
        if (channel) {
            DWORD mode=0;
            if (!console_call(handle,0x01000001,&mode,sizeof(mode))) return FALSE;
            *(DWORD *)out=mode;
        } else *(DWORD *)out=ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT;
        return TRUE;
    }
    if (units>INT_MAX || (units && !in)) return console_error(ERROR_INVALID_PARAMETER);
    if (channel) {
        struct { DWORD count; BYTE unicode; } msg={0,1};
        return console_request(handle,0x01000006,&msg,sizeof(msg),in,units*2,NULL,0,NULL);
    }
    DWORD written;
    if (!units) return WriteFile(handle,"",0,&written,NULL);
    const WCHAR *text=in;
    while (units) {
        char bytes[3*512];
        DWORD count=units>512 ? 512 : units, size;
        if (count<units && IS_HIGH_SURROGATE(text[count-1])) --count;
        NTSTATUS status=RtlUnicodeToUTF8N(bytes,sizeof(bytes),&size,text,count*sizeof(WCHAR));
        if (status<0) {
            SetLastError(RtlNtStatusToDosErrorNoTeb(status));
            return FALSE;
        }
        if (!WriteFile(handle,bytes,size,&written,NULL) || written!=size) return FALSE;
        text+=count;
        units-=count;
    }
    return TRUE;
}

/* CONSOLE_GETCONSOLEINPUT_MSG from the ConDrv level-one API. Keep
 * peek/nonblocking and ANSI conversion on the OpenConsole side. */
enum { CONSOLE_READ_NOREMOVE=1, CONSOLE_READ_NOWAIT=2 };
static BOOL console_input(HANDLE handle,INPUT_RECORD *buffer,DWORD length,DWORD *count,USHORT flags,BYTE unicode)
{
    struct { DWORD records; USHORT flags; BYTE unicode; } msg={0,flags,unicode};
    DWORD bytes=0;
    if (count) *count=0;
    if (!count || (length && !buffer) || length>MAXDWORD/sizeof(*buffer) || (flags&~3))
        return console_error(ERROR_INVALID_PARAMETER);
    if (!console_request(handle,0x01000004,&msg,sizeof(msg),NULL,0,buffer,
                         length*sizeof(*buffer),&bytes)) return FALSE;
    if (msg.records>length || bytes!=msg.records*sizeof(*buffer)) return console_error(ERROR_INVALID_DATA);
    *count=msg.records;
    return TRUE;
}

BOOL WINAPI ReadConsoleInputExW(HANDLE handle,INPUT_RECORD *buffer,DWORD length,DWORD *count,USHORT flags)
{
    return console_input(handle,buffer,length,count,flags,TRUE);
}

BOOL WINAPI ReadConsoleInputExA(HANDLE handle,INPUT_RECORD *buffer,DWORD length,DWORD *count,USHORT flags)
{
    return console_input(handle,buffer,length,count,flags,FALSE);
}

BOOL WINAPI GetNumberOfConsoleInputEvents(HANDLE handle,DWORD *count)
{
    if (!count) return console_error(ERROR_INVALID_PARAMETER);
    *count=0;
    return console_call(handle,0x01000003,count,sizeof(*count));
}

#include "wine-console-output.inc"

BOOL WINAPI SetConsoleMode(HANDLE handle,DWORD mode)
{
    return console_call(handle,0x01000002,&mode,sizeof(mode));
}

/* Declared by Wine wincon.h in kernelbase-apis.c, absent in MinGW. */
BOOL WINAPI GetConsoleInputExeNameW(DWORD,WCHAR *);

BOOL WINAPI ReadConsoleW(HANDLE handle,void *buf,DWORD length,DWORD *count,CONSOLE_READCONSOLE_CONTROL *control)
{
    struct {
        BYTE unicode,ctrlZ;
        WORD nameLength;
        DWORD initial,wakeup,keys,bytes;
    } msg={1};
    if (count) *count=0;
    if (length>INT_MAX || (length && !buf)) return console_error(ERROR_INVALID_PARAMETER);
    if (control) {
        if (control->nLength!=sizeof(*control) || control->nInitialChars>length)
            return console_error(ERROR_INVALID_PARAMETER);
        msg.initial=control->nInitialChars*2;
        msg.wakeup=control->dwCtrlWakeupMask;
    }
    WCHAR name[MAX_PATH+1];
    if (!GetConsoleInputExeNameW(ARRAY_SIZE(name),name)) return FALSE;
    while (name[msg.nameLength]) ++msg.nameLength;
    DWORD prefix=msg.nameLength*2;
    void *extra=name;
    if (msg.initial) {
        if (msg.initial>16*1024*1024) return console_error(ERROR_INVALID_PARAMETER);
        extra=HeapAlloc(GetProcessHeap(),0,prefix+msg.initial);
        if (!extra) return console_error(ERROR_OUTOFMEMORY);
        memcpy(extra,name,prefix);
        memcpy((BYTE *)extra+prefix,buf,msg.initial);
    }
    DWORD returned=0;
    BOOL ok=console_request(handle,0x01000005,&msg,sizeof(msg),extra,prefix+msg.initial,
                            buf,length*2,&returned);
    if (extra!=name) HeapFree(GetProcessHeap(),0,extra);
    if (!ok) return FALSE;
    if (count) *count=min(returned,msg.bytes)/2;
    if (control) control->dwControlKeyState=msg.keys;
    return TRUE;
}

static BOOL console_screen(HANDLE handle,BOOL write,DWORD code,void *args,DWORD size)
{
    if (!is_console_output(handle)) return console_error(ERROR_INVALID_HANDLE);
    DWORD channel=0;
    DWORD error=GuiRequest((HWND)(ULONG_PTR)write,GUI_CONSOLE_OUTPUT,(ULONG_PTR)handle,(unsigned *)&channel);
    if (error || !channel) return console_error(error ? error : ERROR_NOT_SUPPORTED);
    return console_call(handle,code,args,size);
}

/* Level 3 ConDrv uses the same layout as CONSOLE_FONT_INFOEX, with
 * bMaximumWindow and padding occupying the cbSize slot on the wire. */
static BOOL current_console_font(HANDLE handle,BOOL maximum,CONSOLE_FONT_INFOEX *font,BOOL set)
{
    if (!font || font->cbSize!=sizeof(*font)) return console_error(ERROR_INVALID_PARAMETER);
    CONSOLE_FONT_INFOEX msg={0};
    if (set) {
        msg=*font;
        msg.FaceName[LF_FACESIZE-1]=0;
    }
    msg.cbSize=!!maximum;
    if (!console_screen(handle,set,set ? 0x0300002c : 0x03000004,&msg,sizeof(msg))) return FALSE;
    if (!set) {
        msg.cbSize=sizeof(msg);
        msg.FaceName[LF_FACESIZE-1]=0;
        *font=msg;
    }
    return TRUE;
}

BOOL WINAPI GetCurrentConsoleFontEx(HANDLE handle,BOOL maximum,CONSOLE_FONT_INFOEX *font)
{
    return current_console_font(handle,maximum,font,FALSE);
}

BOOL WINAPI SetCurrentConsoleFontEx(HANDLE handle,BOOL maximum,CONSOLE_FONT_INFOEX *font)
{
    return current_console_font(handle,maximum,font,TRUE);
}

BOOL WINAPI GetCurrentConsoleFont(HANDLE handle,BOOL maximum,CONSOLE_FONT_INFO *font)
{
    CONSOLE_FONT_INFOEX extended={.cbSize=sizeof(extended)};
    if (!font) return console_error(ERROR_INVALID_ACCESS);
    if (!GetCurrentConsoleFontEx(handle,maximum,&extended)) return FALSE;
    font->nFont=extended.nFont;
    font->dwFontSize=extended.dwFontSize;
    return TRUE;
}

COORD WINAPI GetConsoleFontSize(HANDLE handle,DWORD index)
{
    struct { DWORD index; COORD size; } msg={index};
    if (!console_screen(handle,FALSE,0x03000003,&msg,sizeof(msg))) return (COORD){0};
    return msg.size;
}

/* CONSOLE_{GET,SET}CURSORINFO_MSG uses a single-byte BOOLEAN. */
static BOOL console_cursor(HANDLE handle,CONSOLE_CURSOR_INFO *info,BOOL set)
{
    if (!info) return console_error(ERROR_INVALID_ACCESS);
    struct { DWORD size; BYTE visible; } msg={0};
    if (set) {
        msg.size=info->dwSize;
        msg.visible=!!info->bVisible;
    }
    if (!console_screen(handle,set,set ? 0x02000006 : 0x02000005,&msg,sizeof(msg))) return FALSE;
    if (!set) {
        info->dwSize=msg.size;
        info->bVisible=!!msg.visible;
    }
    return TRUE;
}

BOOL WINAPI GetConsoleCursorInfo(HANDLE handle,CONSOLE_CURSOR_INFO *info)
{
    return console_cursor(handle,info,FALSE);
}

BOOL WINAPI SetConsoleCursorInfo(HANDLE handle,const CONSOLE_CURSOR_INFO *info)
{
    if (!info) return console_error(ERROR_INVALID_ACCESS);
    CONSOLE_CURSOR_INFO copy=*info;
    return console_cursor(handle,&copy,TRUE);
}

BOOL WINAPI GetConsoleScreenBufferInfoEx(HANDLE handle,CONSOLE_SCREEN_BUFFER_INFOEX *info)
{
    if (!info || info->cbSize!=sizeof(*info)) return console_error(ERROR_INVALID_PARAMETER);
    struct {
        COORD size,cursor,origin;
        WORD attributes;
        COORD window,maximum;
        WORD popup;
        BYTE fullscreen;
        COLORREF colors[16];
    } msg={0};
    if (!console_screen(handle,FALSE,0x02000007,&msg,sizeof(msg))) return FALSE;
    info->dwSize=msg.size;
    info->dwCursorPosition=msg.cursor;
    info->wAttributes=msg.attributes;
    info->srWindow=(SMALL_RECT){msg.origin.X,msg.origin.Y,msg.origin.X+msg.window.X,msg.origin.Y+msg.window.Y};
    info->dwMaximumWindowSize=msg.maximum;
    info->wPopupAttributes=msg.popup;
    info->bFullscreenSupported=!!msg.fullscreen;
    memcpy(info->ColorTable,msg.colors,sizeof(msg.colors));
    return TRUE;
}

BOOL WINAPI GetConsoleScreenBufferInfo(HANDLE handle,CONSOLE_SCREEN_BUFFER_INFO *info)
{
    CONSOLE_SCREEN_BUFFER_INFOEX extended={.cbSize=sizeof(extended)};
    if (!GetConsoleScreenBufferInfoEx(handle,&extended)) return FALSE;
    if (!info) return console_error(ERROR_INVALID_ACCESS);
    info->dwSize=extended.dwSize;
    info->dwCursorPosition=extended.dwCursorPosition;
    info->wAttributes=extended.wAttributes;
    info->srWindow=extended.srWindow;
    info->dwMaximumWindowSize=extended.dwMaximumWindowSize;
    return TRUE;
}

BOOL WINAPI SetConsoleTextAttribute(HANDLE handle,WORD attributes)
{
    return console_screen(handle,TRUE,0x0200000d,&attributes,sizeof(attributes));
}

BOOL WINAPI SetConsoleCursorPosition(HANDLE handle,COORD position)
{
    return console_screen(handle,TRUE,0x0200000a,&position,sizeof(position));
}

BOOL WINAPI FlushConsoleInputBuffer(HANDLE handle)
{
    return console_call(handle,0x02000003,NULL,0);
}

static BOOL fill_console(HANDLE handle,WORD value,DWORD type,DWORD length,COORD position,DWORD *count)
{
    struct { COORD position; DWORD type; WORD value; DWORD length; } msg={position,type,value,length};
    BOOL ok=console_screen(handle,TRUE,0x02000000,&msg,sizeof(msg));
    if (count) *count=ok ? msg.length : 0;
    return ok;
}

BOOL WINAPI FillConsoleOutputCharacterW(HANDLE handle,WCHAR c,DWORD length,COORD position,DWORD *count)
{
    return fill_console(handle,c,2,length,position,count);
}

BOOL WINAPI FillConsoleOutputAttribute(HANDLE handle,WORD attr,DWORD length,COORD position,DWORD *count)
{
    return fill_console(handle,attr,3,length,position,count);
}

BOOL WINAPI ScrollConsoleScreenBufferW(HANDLE handle,const SMALL_RECT *rect,const SMALL_RECT *clip,
                                       COORD destination,const CHAR_INFO *fill)
{
    if (!rect || !fill) return console_error(ERROR_INVALID_PARAMETER);
    struct { SMALL_RECT area,clip; BYTE hasClip,unicode; COORD dest; CHAR_INFO fill; } msg={0};
    msg.area=*rect;
    if (clip) { msg.clip=*clip; msg.hasClip=1; }
    msg.unicode=1;
    msg.dest=destination;
    msg.fill=*fill;
    return console_screen(handle,TRUE,0x0200000c,&msg,sizeof(msg));
}

DWORD WINAPI GetConsoleTitleW(WCHAR *title,DWORD length)
{
    struct { DWORD length; BYTE unicode,original; } msg={0,1,0};
    DWORD returned=0;
    if (!title || !length || length>INT_MAX) return console_error(ERROR_INVALID_PARAMETER);
    if (!console_request(NULL,0x02000014,&msg,sizeof(msg),NULL,0,title,length*2,&returned)) return 0;
    DWORD n=min(length-1,returned/2);
    if (n && !title[n-1]) --n;
    title[n]=0;
    return n;
}

BOOL WINAPI SetConsoleTitleW(LPCWSTR title)
{
    BYTE unicode=1;
    if (!title) return console_error(ERROR_INVALID_PARAMETER);
    return console_request(NULL,0x02000015,&unicode,1,title,wide_length(title)*2,NULL,0,NULL);
}

BOOL WINAPI GetConsoleDisplayMode(DWORD *flags)
{
    DWORD mode=0;
    if (!flags) return console_error(ERROR_INVALID_ACCESS);
    if (!console_call(NULL,0x03000011,&mode,sizeof(mode))) return FALSE;
    *flags=mode;
    return TRUE;
}

HWND WINAPI GetConsoleWindow(void)
{
    HWND hwnd=NULL;
    if (!console_call(NULL,0x0300001f,&hwnd,sizeof(hwnd))) return NULL;
    return hwnd;
}
