#define _WINMM_
#include <windows.h>
#include <stdio.h>
#include <mmsystem.h>
DWORD DisplayTicks(void);
#include "midi.h"
#include "wave.h"
DWORD WINAPI timeGetTime(void){DWORD now=DisplayTicks();pump_midi(now);return now;}
MMRESULT WINAPI joyGetDevCapsA(UINT_PTR id,LPJOYCAPSA caps,UINT size){return JOYERR_UNPLUGGED;}
MMRESULT WINAPI joyGetPosEx(UINT id,LPJOYINFOEX info){return JOYERR_UNPLUGGED;}
struct mem_file { const BYTE *data;DWORD len,pos; };
HMMIO WINAPI mmioOpenA(LPSTR name,LPMMIOINFO info,DWORD flags){
    if(name || !info || info->fccIOProc!=FOURCC_MEM || info->cchBuffer<0 || !info->pchBuffer)return NULL;
    struct mem_file *f=HeapAlloc(GetProcessHeap(),0,sizeof(*f));
    if(f)*f=(struct mem_file){(BYTE *)info->pchBuffer,info->cchBuffer,0};
    return (HMMIO)f;
}
LONG WINAPI mmioRead(HMMIO handle,HPSTR out,LONG len){
    struct mem_file *f=(void *)handle;if(!f || len<0)return -1;
    DWORD n=min((DWORD)len,f->len-f->pos);
    for(DWORD i=0;i<n;i++)out[i]=f->data[f->pos+i];
    f->pos+=n;return n;
}

LONG WINAPI mmioSeek(HMMIO handle,LONG offset,int origin) {
    struct mem_file *f=(void *)handle;if(!f)return -1;
    LONGLONG pos=offset;
    if(origin==SEEK_CUR)pos+=f->pos;else if(origin==SEEK_END)pos+=f->len;else if(origin!=SEEK_SET)return -1;
    if(pos<0 || pos>f->len)return -1;
    return f->pos=pos;
}
LONG WINAPI mmioWrite(HMMIO h,const char *src,LONG n) {return -1;}
#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#include "wine-mmio.inc"
#include "wine-time32.inc"
