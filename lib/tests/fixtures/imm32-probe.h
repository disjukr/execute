#include <imm.h>
#include <immdev.h>

/* Polling an empty composition on mouse-down must be safe with either
 * a detached context or a live window. Test both names and ordinals. */
static void check_imm_context(HWND parent,HWND child)
{
    HMODULE imm=LoadLibraryW(L"imm32.dll");
#define IMM_PROC(name,ordinal) \
    __typeof__(&name) p##name=(void *)required(imm,#name); \
    if (GetProcAddress(imm,MAKEINTRESOURCEA(ordinal))!=(FARPROC)p##name) ExitProcess(46000+ordinal)
    IMM_PROC(ImmAssociateContext,43);
    IMM_PROC(ImmAssociateContextEx,44);
    IMM_PROC(ImmCreateContext,47);
    IMM_PROC(ImmDestroyContext,50);
    IMM_PROC(ImmGetCompositionStringA,72);
    IMM_PROC(ImmGetCompositionStringW,73);
    IMM_PROC(ImmGetContext,75);
    IMM_PROC(ImmGetConversionStatus,78);
    IMM_PROC(ImmGetIMCCLockCount,85);
    IMM_PROC(ImmGetIMCLockCount,87);
    IMM_PROC(ImmGetOpenStatus,93);
    IMM_PROC(ImmLockIMC,107);
    IMM_PROC(ImmLockIMCC,108);
    IMM_PROC(ImmNotifyIME,110);
    IMM_PROC(ImmReleaseContext,115);
    IMM_PROC(ImmSetCompositionStringA,122);
    IMM_PROC(ImmSetCompositionStringW,123);
    IMM_PROC(ImmSetConversionStatus,125);
    IMM_PROC(ImmSetOpenStatus,127);
    IMM_PROC(ImmUnlockIMC,133);
    IMM_PROC(ImmUnlockIMCC,134);
#undef IMM_PROC
    HIMC original=pImmGetContext(parent),custom=pImmCreateContext();
    if (!original || !custom || original==custom || pImmGetContext(child)!=original ||
        pImmDestroyContext(original) || pImmGetCompositionStringW(original,GCS_COMPSTR,NULL,0) ||
        pImmAssociateContext(parent,NULL)!=original || pImmGetContext(parent) ||
        pImmGetCompositionStringW(NULL,GCS_COMPSTR,NULL,0) ||
        !pImmAssociateContextEx(parent,custom,IACE_IGNORENOCONTEXT) || pImmGetContext(parent) ||
        pImmAssociateContextEx(parent,custom,0x4000) || pImmAssociateContext(parent,custom) ||
        pImmGetContext(parent)!=custom || pImmGetContext(child)!=original) ExitProcess(46201);
    DWORD conversion=0,sentence=0;
    if (!pImmSetOpenStatus(custom,TRUE) || !pImmGetOpenStatus(custom) ||
        pImmGetOpenStatus(original) || !pImmSetConversionStatus(custom,IME_CMODE_NATIVE,IME_SMODE_SINGLECONVERT) ||
        !pImmGetConversionStatus(custom,&conversion,&sentence) ||
        conversion!=IME_CMODE_NATIVE || sentence!=IME_SMODE_SINGLECONVERT) ExitProcess(46202);
    WCHAR text[]={0xd55c,0xae00},reading[]={L'a'},buf[3]={0,0,0x55aa};
    if (!pImmSetCompositionStringW(custom,SCS_SETSTR,text,sizeof(text),reading,sizeof(reading)) ||
        pImmGetCompositionStringW(custom,GCS_COMPSTR,NULL,0)!=sizeof(text) ||
        pImmGetCompositionStringW(custom,GCS_COMPSTR,buf,sizeof(buf))!=sizeof(text) ||
        buf[0]!=text[0] || buf[1]!=text[1] || buf[2]!=0x55aa ||
        pImmGetCompositionStringW(custom,GCS_COMPREADSTR,buf,sizeof(WCHAR))!=sizeof(reading) ||
        buf[0]!=L'a' || pImmGetCompositionStringW(custom,GCS_CURSORPOS,NULL,0)!=2 ||
        pImmGetCompositionStringW(original,GCS_COMPSTR,NULL,0)) ExitProcess(46203);
    DWORD clause[2]={9,9};
    if (pImmGetCompositionStringA(custom,GCS_COMPREADCLAUSE,clause,sizeof(clause))!=sizeof(clause) ||
        clause[0] || clause[1]!=1 || pImmGetCompositionStringW(custom,GCS_COMPSTR,NULL,4)!=IMM_ERROR_GENERAL ||
        pImmSetCompositionStringW(custom,SCS_SETSTR,text,3,NULL,0)) ExitProcess(46207);
    INPUTCONTEXT *ctx=pImmLockIMC(custom);
    if (!ctx || !ctx->hCompStr || pImmGetIMCLockCount(custom)!=1 || pImmDestroyContext(custom)) ExitProcess(46208);
    HIMCC block=ctx->hCompStr;
    COMPOSITIONSTRING *s=pImmLockIMCC(block);
    if (!s || pImmGetIMCCLockCount(block)!=1 || !pImmUnlockIMC(custom) || pImmDestroyContext(custom) ||
        pImmSetCompositionStringW(custom,SCS_SETSTR,text,4,NULL,0) ||
        pImmNotifyIME(custom,NI_COMPOSITIONSTR,CPS_CANCEL,0)) ExitProcess(46209);
    DWORD old=s->dwCompStrOffset;
    s->dwCompStrOffset=MAXDWORD;
    if (pImmGetCompositionStringW(custom,GCS_COMPSTR,buf,sizeof(buf))!=IMM_ERROR_GENERAL ||
        pImmGetIMCCLockCount(block)!=1) ExitProcess(46210);
    s->dwCompStrOffset=old;
    pImmUnlockIMCC(block);
    if (!pImmNotifyIME(custom,NI_COMPOSITIONSTR,CPS_COMPLETE,0) ||
        pImmNotifyIME(custom,NI_COMPOSITIONSTR,CPS_COMPLETE,0) ||
        pImmGetCompositionStringW(custom,GCS_COMPSTR,NULL,0) ||
        pImmGetCompositionStringW(custom,GCS_RESULTSTR,buf,sizeof(buf))!=sizeof(text) ||
        buf[0]!=text[0] || buf[1]!=text[1]) ExitProcess(46204);
    char ansi[]="edit",result[5]={0};
    if (!pImmSetCompositionStringA(custom,SCS_SETSTR,ansi,4,NULL,0) ||
        pImmGetCompositionStringA(custom,GCS_COMPSTR,result,4)!=4 || lstrcmpA(result,ansi) ||
        !pImmNotifyIME(custom,NI_COMPOSITIONSTR,CPS_CANCEL,0) ||
        pImmGetCompositionStringW(custom,GCS_COMPSTR,NULL,0)) ExitProcess(46205);
    if (!pImmAssociateContextEx(parent,custom,IACE_CHILDREN) || pImmGetContext(child)!=custom ||
        !pImmAssociateContextEx(child,NULL,IACE_DEFAULT) || pImmGetContext(child)!=original) ExitProcess(46211);
    if (!pImmReleaseContext(parent,custom) || !pImmAssociateContextEx(parent,NULL,IACE_DEFAULT) ||
        pImmGetContext(parent)!=original || !pImmDestroyContext(custom) || pImmDestroyContext(custom) ||
        pImmGetConversionStatus(custom,NULL,NULL) || pImmSetOpenStatus(custom,TRUE) ||
        !pImmReleaseContext(parent,original)) ExitProcess(46206);
    FreeLibrary(imm);
}
