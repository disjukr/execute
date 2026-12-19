/* Test both callback delivery and header ownership with real 64-bit
 * handles and buffer addresses. Submit silent PCM to the guest mixer. */
static void check_wave_output(HMODULE mm)
{
#define LOAD_WAVE(name) __typeof__(&name) p##name=(void *)GetProcAddress(mm,#name); if (!p##name) ExitProcess(288)
    LOAD_WAVE(waveOutGetNumDevs);
    LOAD_WAVE(waveInGetNumDevs);
    LOAD_WAVE(waveOutOpen);
    LOAD_WAVE(waveOutPrepareHeader);
    LOAD_WAVE(waveOutWrite);
    LOAD_WAVE(waveOutPause);
    LOAD_WAVE(waveOutRestart);
    LOAD_WAVE(waveOutGetPosition);
    LOAD_WAVE(waveOutReset);
    LOAD_WAVE(waveOutUnprepareHeader);
    LOAD_WAVE(waveOutClose);
#undef LOAD_WAVE
    static short silence[16000];
    WAVEFORMATEX format={WAVE_FORMAT_PCM,2,8000,32000,4,16,0};
    HANDLE event=CreateEventW(NULL,FALSE,FALSE,NULL);
    HWAVEOUT wave;
    if (!event || pwaveOutGetNumDevs()!=1 || pwaveInGetNumDevs()!=0 ||
        pwaveOutOpen(NULL,0,&format,0,0,WAVE_FORMAT_QUERY) ||
        pwaveOutOpen(&wave,WAVE_MAPPER,&format,(DWORD_PTR)event,0,CALLBACK_EVENT) ||
        WaitForSingleObject(event,0)!=WAIT_OBJECT_0) ExitProcess(289);
    WAVEHDR header={(LPSTR)silence,1600};
    MMTIME position={TIME_SAMPLES};
    if (pwaveOutGetPosition(wave,NULL,sizeof(position))!=MMSYSERR_INVALPARAM ||
        pwaveOutGetPosition(wave,&position,sizeof(position)-1)!=MMSYSERR_ERROR ||
        pwaveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample) ExitProcess(293);
    if (pwaveOutPause(wave) || pwaveOutPause(wave) ||
        pwaveOutPrepareHeader(wave,&header,sizeof(header)) ||
        pwaveOutWrite(wave,&header,sizeof(header)) ||
        WaitForSingleObject(event,100)!=WAIT_TIMEOUT || !(header.dwFlags&WHDR_INQUEUE) ||
        pwaveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample ||
        pwaveOutClose(wave)!=WAVERR_STILLPLAYING) ExitProcess(290);
    if (pwaveOutRestart(wave) || pwaveOutRestart(wave) ||
        WaitForSingleObject(event,5000)!=WAIT_OBJECT_0 ||
        header.dwFlags!=(WHDR_PREPARED|WHDR_DONE) ||
        pwaveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample!=400) ExitProcess(291);
    position.wType=TIME_SMPTE;
    if (pwaveOutGetPosition(wave,&position,sizeof(position)) || position.wType!=TIME_BYTES ||
        position.u.cb!=1600) ExitProcess(294);
    header.dwBufferLength=sizeof(silence);
    if (pwaveOutWrite(wave,&header,sizeof(header))) ExitProcess(295);
    Sleep(30);
    position.wType=TIME_SAMPLES;
    if (pwaveOutPause(wave) || pwaveOutGetPosition(wave,&position,sizeof(position)) ||
        position.u.sample<=400 || position.u.sample>=8400) ExitProcess(296);
    DWORD stopped=position.u.sample;
    Sleep(25);
    if (pwaveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample!=stopped ||
        pwaveOutReset(wave) || WaitForSingleObject(event,0)!=WAIT_OBJECT_0 ||
        pwaveOutGetPosition(wave,&position,sizeof(position)) || position.u.sample ||
        pwaveOutUnprepareHeader(wave,&header,sizeof(header)) || header.dwFlags!=WHDR_DONE ||
        pwaveOutClose(wave) || WaitForSingleObject(event,0)!=WAIT_OBJECT_0 ||
        pwaveOutGetPosition(wave,&position,sizeof(position))!=MMSYSERR_INVALHANDLE ||
        pwaveOutRestart(wave)!=MMSYSERR_INVALHANDLE || !CloseHandle(event)) ExitProcess(292);
}
