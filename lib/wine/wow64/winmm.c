#define _WINMM_
#include <windows.h>
#include <stdio.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <mmreg.h>
#include <assert.h>
DWORD DisplayTicks(void);
#include "midi.h"
#include "wave.h"
DWORD WINAPI timeGetTime(void){DWORD now=DisplayTicks();pump_midi(now);return now;}
MMRESULT WINAPI joyGetDevCapsA(UINT_PTR id,LPJOYCAPSA caps,UINT size){return JOYERR_UNPLUGGED;}
MMRESULT WINAPI joyGetPosEx(UINT id,LPJOYINFOEX info){return JOYERR_UNPLUGGED;}
/* MMIO owns its read buffer even when the file is shared for writing.
 * A shared file handle cannot use the kernel's immutable read window. */
typedef struct mmio_file {
    HANDLE ioProc;
    MMIOINFO info;
    BOOL bBufferLoaded;
    BYTE *data;
    DWORD len,pos,flags;
} *LPWINE_MMIO;
static LPWINE_MMIO MMIO_Get(HMMIO handle) { return (LPWINE_MMIO)handle; }
static LONG send_message(HANDLE file,MMIOINFO *info,UINT msg,LPARAM out,LPARAM len,BOOL unicode)
{
    DWORD n;
    if (msg!=MMIOM_READ || !ReadFile(file,(void *)out,len,&n,NULL)) {
        info->wErrorRet=MMIOERR_CANNOTREAD;
        return -1;
    }
    info->lDiskOffset+=n;
    return n;
}
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#define memcpy(dst,src,n) __movsb((BYTE *)(dst),(const BYTE *)(src),(n))
#include "wine-mmio.inc"
#undef memcpy

static HMMIO open_mmio(const void *name,BOOL wide,LPMMIOINFO info,DWORD flags)
{
    if (info) info->wErrorRet=0;
    if ((flags&(MMIO_PARSE|MMIO_EXIST|MMIO_DELETE)) || (info && info->pIOProc)) {
        if (info) info->wErrorRet=MMIOERR_CANNOTOPEN;
        return NULL;
    }
    LONG size=0;
    char *buffer=NULL;
    if (!(flags&(MMIO_WRITE|MMIO_READWRITE|MMIO_CREATE)) && (!info || info->fccIOProc!=FOURCC_MEM)) {
        if (info) { size=info->cchBuffer; buffer=info->pchBuffer; }
        if (size<0) { info->wErrorRet=MMIOERR_CANNOTOPEN; return NULL; }
        if (!size && (flags&MMIO_ALLOCBUF)) size=MMIO_DEFAULTBUFFER;
    }
    struct mmio_file *f=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*f)+(buffer ? 0 : size));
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
        if (name) f->ioProc=create_file_OF(name,flags,wide);
        else if (info && info->adwInfo[0]) f->ioProc=(HANDLE)info->adwInfo[0];
        if (!f->ioProc || f->ioProc==INVALID_HANDLE_VALUE) {
            if (info) info->wErrorRet=MMIOERR_FILENOTFOUND;
            HeapFree(GetProcessHeap(),0,f);
            return NULL;
        }
        if (size) {
            MMIOINFO *m=&f->info;
            m->fccIOProc=FOURCC_DOS;
            m->cchBuffer=size;
            m->pchBuffer=m->pchNext=m->pchEndRead=buffer ? buffer : (char *)(f+1);
            m->pchEndWrite=m->pchBuffer+size;
            if (!name) m->lDiskOffset=m->lBufOffset=SetFilePointer(f->ioProc,0,NULL,FILE_CURRENT);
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
    if (f->ioProc && !(flags&MMIO_FHOPEN) && !CloseHandle(f->ioProc)) return MMIOERR_CANNOTCLOSE;
    HeapFree(GetProcessHeap(),0,f);
    return MMSYSERR_NOERROR;
}
LONG WINAPI mmioRead(HMMIO handle,HPSTR out,LONG len)
{
    struct mmio_file *f=(void *)handle;
    if (!f || len<0 || (len && !out)) return -1;
    DWORD n;
    if (!len) return 0;
    if (f->ioProc) {
        if (!f->info.pchBuffer) return ReadFile(f->ioProc,out,len,&n,NULL) ? (LONG)n : -1;
        MMIOINFO *m=&f->info;
        m->wErrorRet=0;
        /* Consume any prefetched prefix, then transfer bulk reads straight
         * into the caller's buffer. An 8 KiB refill per block would split a
         * single large request into hundreds of synchronous host calls. */
        LONG avail=m->pchEndRead-m->pchNext;
        if (len-avail>=m->cchBuffer && m->pchBuffer==(char *)(f+1)) {
            if (avail) __movsb((BYTE *)out,(const BYTE *)m->pchNext,avail);
            m->pchNext=m->pchEndRead=m->pchBuffer;
            f->bBufferLoaded=FALSE;
            LONG got=send_message(f->ioProc,m,MMIOM_READ,(LPARAM)(out+avail),len-avail,FALSE);
            m->lBufOffset=m->lDiskOffset;
            return got<0 ? (avail ? avail : -1) : avail+got;
        }
        LONG count=read_mmio(handle,out,len);
        return !count && f->info.wErrorRet ? -1 : count;
    }
    n=min((DWORD)len,f->len-f->pos);
    for (DWORD i=0;i<n;i++) out[i]=f->data[f->pos+i];
    f->pos+=n;
    return n;
}
LONG WINAPI mmioSeek(HMMIO handle,LONG offset,int origin)
{
    struct mmio_file *f=(void *)handle;
    if (!f || (UINT)origin>SEEK_END) return -1;
    if (f->ioProc) {
        MMIOINFO *m=&f->info;
        if (!m->pchBuffer) return SetFilePointer(f->ioProc,offset,NULL,origin);
        /* Keep WinMM's logical position independent of the file pointer
         * advanced by a refill. RIFF traversal often seeks within a header. */
        LONGLONG pos=offset;
        if (origin==SEEK_CUR) pos+=(LONGLONG)m->lBufOffset+(m->pchNext-m->pchBuffer);
        if (origin!=SEEK_END) {
            if (pos<0 || pos>MAXLONG) return -1;
            if (pos>=m->lBufOffset && pos-m->lBufOffset<=m->pchEndRead-m->pchBuffer) {
                m->pchNext=m->pchBuffer+(pos-m->lBufOffset);
                return pos;
            }
        }
        DWORD next=SetFilePointer(f->ioProc,origin==SEEK_END ? 0u-(DWORD)offset : (DWORD)pos,NULL,
                                  origin==SEEK_END ? FILE_END : FILE_BEGIN);
        if (next==INVALID_SET_FILE_POINTER) return -1;
        m->pchNext=m->pchEndRead=m->pchBuffer;
        f->bBufferLoaded=FALSE;
        return m->lBufOffset=m->lDiskOffset=next;
    }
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
    if (f->ioProc) return WriteFile(f->ioProc,src,len,&n,NULL) ? (LONG)n : -1;
    if (!(f->flags&(MMIO_WRITE|MMIO_READWRITE|MMIO_CREATE))) return -1;
    n=min((DWORD)len,f->len-f->pos);
    for (DWORD i=0;i<n;i++) f->data[f->pos+i]=src[i];
    f->pos+=n;
    return n;
}
#include "wine-time32.inc"
#include "mm-timer.h"
#include "wave-output.h"
