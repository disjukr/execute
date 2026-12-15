#define _WINMM_
#include <windows.h>
#include <stdio.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <mmreg.h>
DWORD DisplayTicks(void);
#include "midi.h"
#include "wave.h"
DWORD WINAPI timeGetTime(void){DWORD now=DisplayTicks();pump_midi(now);return now;}
MMRESULT WINAPI joyGetDevCapsA(UINT_PTR id,LPJOYCAPSA caps,UINT size){return JOYERR_UNPLUGGED;}
MMRESULT WINAPI joyGetPosEx(UINT id,LPJOYINFOEX info){return JOYERR_UNPLUGGED;}
/* Stream disk MMIO through the guest kernel. The file backend already
 * buffers reads, so MMIO_ALLOCBUF needs no second copy of a disk file. */
struct mmio_file {
    HANDLE file;
    BYTE *data;
    DWORD len,pos,flags;
};
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#include "wine-mmio.inc"

static HMMIO open_mmio(const void *name,BOOL wide,LPMMIOINFO info,DWORD flags)
{
    if (info) info->wErrorRet=0;
    if ((flags&(MMIO_PARSE|MMIO_EXIST|MMIO_DELETE)) || (info && info->pIOProc)) {
        if (info) info->wErrorRet=MMIOERR_CANNOTOPEN;
        return NULL;
    }
    struct mmio_file *f=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*f));
    if (!f) {
        if (info) info->wErrorRet=MMIOERR_OUTOFMEMORY;
        return NULL;
    }
    f->flags=flags;
    if (info && info->fccIOProc==FOURCC_MEM) {
        if (info->cchBuffer<0 || !info->pchBuffer) goto invalid;
        f->data=(BYTE *)info->pchBuffer;
        f->len=info->cchBuffer;
    } else {
        if (info && info->fccIOProc && info->fccIOProc!=FOURCC_DOS) goto invalid;
        if (name) f->file=create_file_OF(name,flags,wide);
        else if (info && info->adwInfo[0]) f->file=(HANDLE)info->adwInfo[0];
        if (!f->file || f->file==INVALID_HANDLE_VALUE) {
            if (info) info->wErrorRet=MMIOERR_FILENOTFOUND;
            HeapFree(GetProcessHeap(),0,f);
            return NULL;
        }
    }
    return (HMMIO)f;
invalid:
    if (info) info->wErrorRet=MMIOERR_CANNOTOPEN;
    HeapFree(GetProcessHeap(),0,f);
    return NULL;
}
HMMIO WINAPI mmioOpenA(LPSTR name,LPMMIOINFO info,DWORD flags) {return open_mmio(name,FALSE,info,flags);}
HMMIO WINAPI mmioOpenW(LPWSTR name,LPMMIOINFO info,DWORD flags) {return open_mmio(name,TRUE,info,flags);}
MMRESULT WINAPI mmioClose(HMMIO handle,UINT flags)
{
    struct mmio_file *f=(void *)handle;
    if (!f) return MMSYSERR_INVALHANDLE;
    if (f->file && !(flags&MMIO_FHOPEN) && !CloseHandle(f->file)) return MMIOERR_CANNOTCLOSE;
    HeapFree(GetProcessHeap(),0,f);
    return MMSYSERR_NOERROR;
}
LONG WINAPI mmioRead(HMMIO handle,HPSTR out,LONG len)
{
    struct mmio_file *f=(void *)handle;
    if (!f || len<0 || (len && !out)) return -1;
    DWORD n;
    if (f->file) return ReadFile(f->file,out,len,&n,NULL) ? (LONG)n : -1;
    n=min((DWORD)len,f->len-f->pos);
    for (DWORD i=0;i<n;i++) out[i]=f->data[f->pos+i];
    f->pos+=n;
    return n;
}
LONG WINAPI mmioSeek(HMMIO handle,LONG offset,int origin)
{
    struct mmio_file *f=(void *)handle;
    if (!f || (UINT)origin>SEEK_END) return -1;
    if (f->file) return SetFilePointer(f->file,offset,NULL,origin);
    LONGLONG pos=offset;
    if (origin==SEEK_CUR) pos+=f->pos;
    else if (origin==SEEK_END) pos+=f->len;
    if (pos<0 || pos>f->len) return -1;
    return f->pos=pos;
}
LONG WINAPI mmioWrite(HMMIO handle,const char *src,LONG len)
{
    struct mmio_file *f=(void *)handle;
    if (!f || len<0 || (len && !src)) return -1;
    DWORD n;
    if (f->file) return WriteFile(f->file,src,len,&n,NULL) ? (LONG)n : -1;
    if (!(f->flags&(MMIO_WRITE|MMIO_READWRITE|MMIO_CREATE))) return -1;
    n=min((DWORD)len,f->len-f->pos);
    for (DWORD i=0;i<n;i++) f->data[f->pos+i]=src[i];
    f->pos+=n;
    return n;
}
#include "wine-time32.inc"
#include "mm-timer.h"
#include "wave-output.h"
