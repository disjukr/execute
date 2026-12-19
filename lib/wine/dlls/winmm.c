/* WinMM wave playback through the desktop's per-process audio mixer.
 * Alias lookup follows Wine dlls/winmm/playsound.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _WINMM_
#include <windows.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <mmreg.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include "../../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,unsigned *);

static DWORD dword_at(const BYTE *p)
{
    return p[0] | (DWORD)p[1]<<8 | (DWORD)p[2]<<16 | (DWORD)p[3]<<24;
}

static WORD word_at(const BYTE *p)
{
    return p[0] | p[1]<<8;
}

/* Keep only PCM bytes on the wire. Resource and file storage may go away
 * as soon as the driver copies the samples, even for async playback. */
static BOOL play_wave(const BYTE *wave, DWORD size, DWORD flags)
{
    if (size<12 || dword_at(wave)!=0x46464952 || dword_at(wave+8)!=0x45564157) return FALSE;
    DWORD riff=dword_at(wave+4);
    if (riff<4 || riff>size-8) return FALSE;
    const BYTE *format=NULL, *data=NULL;
    DWORD length=0;
    for (DWORD i=12; i<=riff;) {
        DWORD id=dword_at(wave+i), n=dword_at(wave+i+4);
        if (n>riff-i) return FALSE;
        if (id==0x20746d66 && n>=16) format=wave+i+8;
        if (id==0x61746164) { data=wave+i+8; length=n; }
        i+=8+n+(n&1);
    }
    if (!format || !data || !length || word_at(format)!=WAVE_FORMAT_PCM) return FALSE;
    DWORD channels=word_at(format+2), rate=dword_at(format+4), bits=word_at(format+14);
    if ((channels!=1 && channels!=2) || (bits!=8 && bits!=16) ||
        rate<3000 || rate>192000 || length%(channels*bits/8)) return FALSE;
    struct { const BYTE *samples; DWORD size, rate, channels, bits; } request =
        { data, length, rate, channels, bits };
    if (!GuiRequest(NULL,GUI_WAVE_SOUND,flags&SND_LOOP ? 4 : 1,(unsigned *)&request)) return FALSE;
    if (!(flags&SND_ASYNC)) Sleep(((ULONGLONG)length*1000)/(rate*channels*(bits/8)));
    return TRUE;
}

static BOOL play_file(LPCWSTR path,DWORD flags)
{
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    LARGE_INTEGER size;
    BOOL result=FALSE;
    if (GetFileSizeEx(file,&size) && size.QuadPart>=12 && size.QuadPart<=0x10000000) {
        BYTE *buffer=HeapAlloc(GetProcessHeap(),0,size.LowPart);
        if (buffer) {
            DWORD read;
            if (ReadFile(file,buffer,size.LowPart,&read,NULL) && read==size.LowPart)
                result=play_wave(buffer,read,flags);
            HeapFree(GetProcessHeap(),0,buffer);
        }
    }
    CloseHandle(file);
    return result;
}

static LPCWSTR sound_alias(LPCWSTR name)
{
    switch ((ULONG_PTR)name) {
    case SND_ALIAS_SYSTEMASTERISK: return L"SystemAsterisk";
    case SND_ALIAS_SYSTEMDEFAULT: return L".Default";
    case SND_ALIAS_SYSTEMEXCLAMATION: return L"SystemExclamation";
    case SND_ALIAS_SYSTEMEXIT: return L"SystemExit";
    case SND_ALIAS_SYSTEMHAND: return L"SystemHand";
    case SND_ALIAS_SYSTEMQUESTION: return L"SystemQuestion";
    case SND_ALIAS_SYSTEMSTART: return L"SystemStart";
    case SND_ALIAS_SYSTEMWELCOME: return L"SystemWelcome";
    default: return NULL;
    }
}

static BOOL play_alias(LPCWSTR name,DWORD flags)
{
    WCHAR key[MAX_PATH]=L"AppEvents\\Schemes\\Apps\\.Default\\", path[MAX_PATH];
    const WCHAR suffix[]=L"\\.Current";
    unsigned i=0;
    while (key[i]) ++i;
    while (*name) {
        if (i>=MAX_PATH-ARRAYSIZE(suffix)) return FALSE;
        key[i++]=*name++;
    }
    for (unsigned j=0;j<ARRAYSIZE(suffix);++j) key[i++]=suffix[j];
    DWORD bytes=sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER,key,NULL,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,
                     NULL,path,&bytes) || !path[0]) return FALSE;
    return play_file(path,flags);
}

static BOOL MULTIMEDIA_PlaySound(const void *sound,HMODULE module,DWORD flags,BOOL unicode)
{
    LPCWSTR name=sound;
    if (!name || (flags&SND_PURGE)) return GuiRequest(NULL,GUI_WAVE_SOUND,2,NULL);
    if ((flags&SND_LOOP) && !(flags&SND_ASYNC)) return FALSE;
    /* Only named resources, aliases and filenames need conversion. */
    WCHAR wide[MAX_PATH];
    if (!unicode && !IS_INTRESOURCE(name) && (flags&SND_ALIAS_ID)!=SND_ALIAS_ID &&
        (!(flags&SND_MEMORY) || (flags&SND_RESOURCE)==SND_RESOURCE)) {
        if (!MultiByteToWideChar(CP_ACP,0,sound,-1,wide,ARRAYSIZE(wide))) return FALSE;
        name=wide;
    }
    if ((flags&SND_RESOURCE)==SND_RESOURCE) {
        HRSRC resource=FindResourceW(module,name,L"WAVE");
        HGLOBAL handle=resource ? LoadResource(module,resource) : NULL;
        const BYTE *wave=handle ? LockResource(handle) : NULL;
        return wave && play_wave(wave,SizeofResource(module,resource),flags);
    }
    if (flags&SND_MEMORY) return play_wave((const BYTE *)name,0x10000000,flags);
    if ((flags&SND_ALIAS_ID)==SND_ALIAS_ID) name=sound_alias(name);
    if (!name || IS_INTRESOURCE(name)) return FALSE;
    if (!(flags&SND_FILENAME) && play_alias(name,flags)) return TRUE;
    if (!(flags&SND_ALIAS) && play_file(name,flags)) return TRUE;
    return !(flags&SND_NODEFAULT) && play_alias(L".Default",flags);
}

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)
#include "wine-mm-limits.inc"
#include "wine-functions.inc"

unsigned DisplayAudio(unsigned,void *);
NTSYSAPI NTSTATUS WINAPI NtWaitForSingleObject(HANDLE,BOOLEAN,LARGE_INTEGER *);
DWORD GuestAudioWait(HANDLE handle,DWORD milliseconds)
{
    LARGE_INTEGER end;
    GetSystemTimeAsFileTime((FILETIME *)&end);
    end.QuadPart+=(LONGLONG)milliseconds*10000;
    return NtWaitForSingleObject(handle,FALSE,&end);
}
#include "../wow64/wave.h"
#include "../wow64/mm-timer.h"
#include "../wow64/wave-output.h"
#include "midi-output.h"
