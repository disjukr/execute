/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <imm.h>
#include <immdev.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

/* TEB.Win32ClientInfo[0] is shared with the guest text services.
 * Keep the thread-manager bit separate from the legacy input context. */
static ULONG_PTR *client_flags(void)
{
    return (ULONG_PTR *)((BYTE *)NtCurrentTeb()+(sizeof(void *)==8 ? 0x800 : 0x6cc));
}

void WINAPI CtfImmCoUninitialize(void)
{
    /* Clear only the thread's IMM COM initialization bit. The browser
     * input path owns no CoInitialize reference to release. */
    *client_flags() &= ~(ULONG_PTR)0x80;
}

DWORD WINAPI CtfImmGetTMAEFlags(void)
{
    /* No legacy IME profile, remote keyboard or protected text service is
     * installed by the browser. Preserve the per-thread activation flag. */
    return (*client_flags() & 0x2000) ? 8 : 0;
}

BOOL WINAPI CtfImmIsCiceroStartedInThread(void)
{
    return !!(*client_flags() & 0x200);
}

HRESULT WINAPI CtfImmSetCiceroStartInThread(BOOL started)
{
    if (started) *client_flags() |= 0x200;
    else *client_flags() &= ~(ULONG_PTR)0x200;
    return S_OK;
}

/* The browser owns the native IME. Applications can still create and
 * associate legacy input contexts and query their own composition data.
 * Keep the handles opaque, thread-owned and independent of the TSF queue. */
struct imc {
    struct imc *next;
    HIMC handle;
    DWORD dwLock;
    UINT vkey;
    INPUTCONTEXT IMC;
};
struct input_thread {
    struct imc *contexts;
    HIMC default_context;
    HWND ime_window;
    BOOL disabled;
};
static DWORD input_slot=TLS_OUT_OF_INDEXES;
static LONG next_context;
static LONG disabled;
static const WCHAR context_prop[]=L"Execute.Imm.InputContext";
#define DETACHED ((HIMC)(ULONG_PTR)-1)

static struct input_thread *input_thread(BOOL create)
{
    if (input_slot==TLS_OUT_OF_INDEXES) return NULL;
    struct input_thread *thread=TlsGetValue(input_slot);
    if (!thread && create) {
        thread=calloc(1,sizeof(*thread));
        if (thread && !TlsSetValue(input_slot,thread)) {
            free(thread);
            return NULL;
        }
    }
    return thread;
}

/* ImmLockIMC exposes the buffer to the application. Check it again before
 * Wine converts character counts and clause offsets into byte ranges. */
static BOOL valid_string(const COMPOSITIONSTRING *s,DWORD off,DWORD chars,DWORD clause,DWORD bytes)
{
    if ((off%sizeof(WCHAR)) || off>s->dwSize || chars>(s->dwSize-off)/sizeof(WCHAR)) return FALSE;
    if (clause%sizeof(DWORD) || clause>s->dwSize || bytes>s->dwSize-clause || bytes%sizeof(DWORD)) return FALSE;
    const DWORD *bounds=(const DWORD *)((const BYTE *)s+clause);
    for (DWORD i=0;i<bytes/sizeof(DWORD);++i)
        if (bounds[i]>chars || (i && bounds[i]<bounds[i-1])) return FALSE;
    return TRUE;
}

static BOOL valid_attributes(const COMPOSITIONSTRING *s,DWORD off,DWORD bytes,DWORD chars)
{
    return off<=s->dwSize && bytes<=s->dwSize-off && bytes>=chars;
}

static COMPOSITIONSTRING *lock_composition(HIMCC block)
{
    DWORD size=ImmGetIMCCSize(block);
    if (size<sizeof(COMPOSITIONSTRING)) return NULL;
    COMPOSITIONSTRING *s=ImmLockIMCC(block);
    if (!s) return NULL;
#define CHECK_STRING(name) valid_string(s,s->dw##name##StrOffset,s->dw##name##StrLen, \
                                        s->dw##name##ClauseOffset,s->dw##name##ClauseLen)
    if (s->dwSize>=sizeof(*s) && s->dwSize<=size && s->dwSize<=INT_MAX &&
        CHECK_STRING(Comp) && CHECK_STRING(CompRead) && CHECK_STRING(Result) && CHECK_STRING(ResultRead) &&
        valid_attributes(s,s->dwCompAttrOffset,s->dwCompAttrLen,s->dwCompStrLen) &&
        valid_attributes(s,s->dwCompReadAttrOffset,s->dwCompReadAttrLen,s->dwCompReadStrLen) &&
        s->dwCursorPos<=s->dwCompStrLen && s->dwDeltaStart<=s->dwCompStrLen) return s;
#undef CHECK_STRING
    ImmUnlockIMCC(block);
    return NULL;
}

static BOOL composition_locked(const struct imc *data)
{
    return data->IMC.hCompStr && ImmGetIMCCLockCount(data->IMC.hCompStr);
}

static void free_context(struct imc *data)
{
    if (data->IMC.hCompStr) ImmDestroyIMCC(data->IMC.hCompStr);
    free(data);
}

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,void *reserved)
{
    if (reason==DLL_PROCESS_ATTACH) return (input_slot=TlsAlloc())!=TLS_OUT_OF_INDEXES;
    if (reason==DLL_THREAD_DETACH || (reason==DLL_PROCESS_DETACH && !reserved)) {
        struct input_thread *thread=input_thread(FALSE);
        if (thread) {
            TlsSetValue(input_slot,NULL);
            while (thread->contexts) {
                struct imc *data=thread->contexts;
                thread->contexts=data->next;
                free_context(data);
            }
            free(thread);
        }
        if (reason==DLL_PROCESS_DETACH && input_slot!=TLS_OUT_OF_INDEXES) TlsFree(input_slot);
    }
    return TRUE;
}

static struct imc *get_imc_data(HIMC handle)
{
    struct input_thread *thread=input_thread(FALSE);
    if (thread && handle)
        for (struct imc *data=thread->contexts;data;data=data->next)
            if (data->handle==handle) return data;
    return NULL;
}

HIMC WINAPI ImmCreateContext(void)
{
    struct input_thread *thread=input_thread(TRUE);
    if (!thread) return NULL;
    struct imc *data=calloc(1,sizeof(*data));
    if (!data) return NULL;
    data->vkey=VK_PROCESSKEY;
    for (unsigned i=0;i<4;i++) data->IMC.cfCandForm[i].dwIndex=~0u;
    do data->handle=(HIMC)(ULONG_PTR)(DWORD)InterlockedIncrement(&next_context);
    while (!data->handle || get_imc_data(data->handle));
    data->next=thread->contexts;
    thread->contexts=data;
    return data->handle;
}

BOOL WINAPI ImmDestroyContext(HIMC handle)
{
    struct input_thread *thread=input_thread(FALSE);
    if (!thread || thread->default_context==handle) return FALSE;
    for (struct imc **p=&thread->contexts;*p;p=&(*p)->next) {
        struct imc *data=*p;
        if (data->handle!=handle) continue;
        if (data->dwLock || composition_locked(data)) return FALSE;
        *p=data->next;
        free_context(data);
        return TRUE;
    }
    return FALSE;
}

BOOL WINAPI ImmDisableIME(DWORD id)
{
    if (id==MAXDWORD) {
        InterlockedExchange(&disabled,TRUE);
        return TRUE;
    }
    if (id && id!=GetCurrentThreadId()) return FALSE;
    struct input_thread *thread=input_thread(TRUE);
    if (!thread) return FALSE;
    thread->disabled=TRUE;
    return TRUE;
}

static HIMC default_context(void)
{
    struct input_thread *thread=input_thread(TRUE);
    if (!thread || thread->disabled || InterlockedCompareExchange(&disabled,0,0)) return NULL;
    if (!thread->default_context) thread->default_context=ImmCreateContext();
    return thread->default_context;
}

static HIMC NtUserGetWindowInputContext(HWND hwnd)
{
    if (!hwnd || GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId()) return NULL;
    HIMC handle=GetPropW(hwnd,context_prop);
    if (handle==DETACHED) return NULL;
    if (!handle) handle=default_context();
    struct imc *data=get_imc_data(handle);
    if (!data) return NULL;
    if (!data->IMC.hWnd || hwnd==GetFocus()) data->IMC.hWnd=hwnd;
    return handle;
}

enum { AICR_FAILED, AICR_OK, AICR_FOCUS_CHANGED, NtUserInputContextThreadId };
static DWORD NtUserQueryInputContext(HIMC handle,UINT what)
{
    return get_imc_data(handle) ? GetCurrentThreadId() : 0;
}

static UINT NtUserAssociateInputContext(HWND hwnd,HIMC handle,DWORD flags)
{
    if (!hwnd || GetWindowThreadProcessId(hwnd,NULL)!=GetCurrentThreadId()) return AICR_FAILED;
    if (flags && flags!=IACE_DEFAULT && flags!=IACE_IGNORENOCONTEXT) return AICR_FAILED;
    HIMC old=NtUserGetWindowInputContext(hwnd);
    if (flags==IACE_DEFAULT) handle=default_context();
    if (handle && !get_imc_data(handle)) return AICR_FAILED;
    if (flags==IACE_IGNORENOCONTEXT && !old) return AICR_OK;
    if (flags==IACE_DEFAULT) RemovePropW(hwnd,context_prop);
    else if (!SetPropW(hwnd,context_prop,handle ? handle : DETACHED)) return AICR_FAILED;
    if (old==handle) return AICR_OK;
    struct imc *data=get_imc_data(old);
    if (data && data->IMC.hWnd==hwnd) data->IMC.hWnd=NULL;
    if ((data=get_imc_data(handle))) data->IMC.hWnd=hwnd;
    return GetFocus()==hwnd ? AICR_FOCUS_CHANGED : AICR_OK;
}

static BOOL ImmSetActiveContext(HWND hwnd,HIMC handle,BOOL active)
{
    if (!get_imc_data(handle)) return FALSE;
    SendMessageW(hwnd,WM_IME_SETCONTEXT,active,ISC_SHOWUIALL);
    return TRUE;
}
static void set_ime_ui_window_himc(HIMC handle)
{
    struct imc *data=get_imc_data(handle);
    if (data) data->IMC.hWnd=GetFocus();
}

/* COMPOSITIONSTRING uses character counts for strings, byte offsets for
 * their storage and character indices for Unicode clause boundaries. */
static BOOL set_strings(HIMC handle,const void *text,DWORD bytes,const void *reading,DWORD read_bytes)
{
    struct imc *data=get_imc_data(handle);
    if (!data || composition_locked(data) || ((bytes|read_bytes)&1) || (!text && bytes) || (!reading && read_bytes)) return FALSE;
    SIZE_T chars=bytes/2,read_chars=read_bytes/2;
    SIZE_T size=sizeof(COMPOSITIONSTRING)+4*sizeof(DWORD)+3*(chars+read_chars);
    if (size>INT_MAX) return FALSE;
    HIMCC storage=ImmCreateIMCC(size);
    if (!storage) return FALSE;
    COMPOSITIONSTRING *comp=ImmLockIMCC(storage);
    if (!comp) {
        ImmDestroyIMCC(storage);
        return FALSE;
    }
    comp->dwSize=size;
    DWORD *clauses=(DWORD *)(comp+1);
    comp->dwCompClauseOffset=sizeof(*comp);
    comp->dwCompReadClauseOffset=sizeof(*comp)+2*sizeof(DWORD);
    if (chars) {
        comp->dwCompClauseLen=2*sizeof(DWORD);
        clauses[1]=chars;
    }
    if (read_chars) {
        comp->dwCompReadClauseLen=2*sizeof(DWORD);
        clauses[3]=read_chars;
    }
    comp->dwCompStrOffset=sizeof(*comp)+4*sizeof(DWORD);
    comp->dwCursorPos=comp->dwCompStrLen=chars;
    comp->dwCompReadStrOffset=comp->dwCompStrOffset+bytes;
    comp->dwCompReadStrLen=read_chars;
    comp->dwCompAttrOffset=comp->dwCompReadStrOffset+read_bytes;
    comp->dwCompAttrLen=chars;
    comp->dwCompReadAttrOffset=comp->dwCompAttrOffset+chars;
    comp->dwCompReadAttrLen=read_chars;
    if (bytes) memcpy((BYTE *)comp+comp->dwCompStrOffset,text,bytes);
    if (read_bytes) memcpy((BYTE *)comp+comp->dwCompReadStrOffset,reading,read_bytes);
    ImmUnlockIMCC(storage);
    HIMCC old=data->IMC.hCompStr;
    data->IMC.hCompStr=storage;
    if (old) ImmDestroyIMCC(old);
    return TRUE;
}

BOOL WINAPI ImmSetCompositionStringW(HIMC handle,DWORD index,void *text,DWORD bytes,void *reading,DWORD read_bytes)
{
    if (index!=SCS_SETSTR) return FALSE;
    return set_strings(handle,text,bytes,reading,read_bytes);
}

static BOOL decode_ansi(const char *s,DWORD bytes,WCHAR **buffer,DWORD *length)
{
    *length=0;
    if (!bytes) return TRUE;
    if (!s || bytes>INT_MAX) return FALSE;
    int n=MultiByteToWideChar(CP_ACP,0,s,bytes,NULL,0);
    if (n<=0 || n>INT_MAX/2 || !(*buffer=malloc(n*sizeof(WCHAR)))) return FALSE;
    if (MultiByteToWideChar(CP_ACP,0,s,bytes,*buffer,n)!=n) return FALSE;
    *length=n*sizeof(WCHAR);
    return TRUE;
}

BOOL WINAPI ImmSetCompositionStringA(HIMC handle,DWORD index,void *text,DWORD bytes,void *reading,DWORD read_bytes)
{
    WCHAR *wide=NULL,*read=NULL;
    DWORD wbytes,rbytes;
    BOOL result=index==SCS_SETSTR && get_imc_data(handle) &&
        decode_ansi(text,bytes,&wide,&wbytes) && decode_ansi(reading,read_bytes,&read,&rbytes) &&
        set_strings(handle,wide,wbytes,read,rbytes);
    free(wide);
    free(read);
    return result;
}

BOOL WINAPI ImmNotifyIME(HIMC handle,DWORD action,DWORD index,DWORD value)
{
    struct imc *data=get_imc_data(handle);
    if (!data) return FALSE;
    if (action==NI_CONTEXTUPDATED) return TRUE;
    if (action!=NI_COMPOSITIONSTR || (index!=CPS_CANCEL && index!=CPS_COMPLETE)) return FALSE;
    if (composition_locked(data)) return FALSE;
    if (index==CPS_CANCEL) {
        HIMCC old=data->IMC.hCompStr;
        data->IMC.hCompStr=NULL;
        if (old) ImmDestroyIMCC(old);
        return TRUE;
    }
    if (!data->IMC.hCompStr) return FALSE;
    COMPOSITIONSTRING *c=lock_composition(data->IMC.hCompStr);
    if (!c) return FALSE;
    if (!c->dwCompStrLen && !c->dwCompReadStrLen) {
        ImmUnlockIMCC(data->IMC.hCompStr);
        return FALSE;
    }
    c->dwResultStrOffset=c->dwCompStrOffset;
    c->dwResultStrLen=c->dwCompStrLen;
    c->dwResultReadStrOffset=c->dwCompReadStrOffset;
    c->dwResultReadStrLen=c->dwCompReadStrLen;
    c->dwResultClauseOffset=c->dwCompClauseOffset;
    c->dwResultClauseLen=c->dwCompClauseLen;
    c->dwResultReadClauseOffset=c->dwCompReadClauseOffset;
    c->dwResultReadClauseLen=c->dwCompReadClauseLen;
    c->dwCompStrLen=c->dwCompReadStrLen=c->dwCompAttrLen=c->dwCompReadAttrLen=0;
    c->dwCompClauseLen=c->dwCompReadClauseLen=c->dwCursorPos=c->dwDeltaStart=0;
    ImmUnlockIMCC(data->IMC.hCompStr);
    return TRUE;
}

HRESULT WINAPI CtfImmLastEnabledWndDestroy(HWND hwnd)
{
    struct input_thread *thread=input_thread(FALSE);
    if (thread)
        for (struct imc *data=thread->contexts;data;data=data->next)
            if (data->IMC.hWnd==hwnd) data->IMC.hWnd=NULL;
    return S_OK;
}

#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#include "wine-imm32.inc"
#include "imm32-ui.h"
