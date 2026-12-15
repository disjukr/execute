/* One PCM output backed by the same Web Audio endpoint as DirectSound.
 * No recording device is exposed to the guest. */
UINT WINAPI waveOutGetNumDevs(void) {return 1;}
UINT WINAPI waveInGetNumDevs(void) {return 0;}
MMRESULT WINAPI waveInGetDevCapsA(UINT_PTR id,LPWAVEINCAPSA caps,UINT size)
{
    return MMSYSERR_BADDEVICEID;
}
MMRESULT WINAPI waveInMessage(HWAVEIN dev,UINT msg,DWORD_PTR a,DWORD_PTR b)
{
    return MMSYSERR_BADDEVICEID;
}
MMRESULT WINAPI waveOutMessage(HWAVEOUT dev,UINT msg,DWORD_PTR a,DWORD_PTR b)
{
    return dev && (UINT_PTR)dev!=(UINT_PTR)WAVE_MAPPER ? MMSYSERR_BADDEVICEID : MMSYSERR_NOTSUPPORTED;
}
#define OUTPUT_CAPS .wMid=1,.wPid=1,.vDriverVersion=0x0100,.wChannels=2, \
    .dwFormats=0xfff|WAVE_FORMAT_48M08|WAVE_FORMAT_48S08|WAVE_FORMAT_48M16|WAVE_FORMAT_48S16
MMRESULT WINAPI waveOutGetDevCapsA(UINT_PTR id,LPWAVEOUTCAPSA caps,UINT size)
{
    static const WAVEOUTCAPSA output={OUTPUT_CAPS,.szPname="Web Audio"};
    if (id && id!=WAVE_MAPPER) return MMSYSERR_BADDEVICEID;
    if (!caps) return MMSYSERR_INVALPARAM;
    for (UINT i=0;i<min(size,sizeof(output));i++) ((BYTE *)caps)[i]=((const BYTE *)&output)[i];
    return MMSYSERR_NOERROR;
}
MMRESULT WINAPI waveOutGetDevCapsW(UINT_PTR id,LPWAVEOUTCAPSW caps,UINT size)
{
    static const WAVEOUTCAPSW output={OUTPUT_CAPS,.szPname=L"Web Audio"};
    if (id && id!=WAVE_MAPPER) return MMSYSERR_BADDEVICEID;
    if (!caps) return MMSYSERR_INVALPARAM;
    for (UINT i=0;i<min(size,sizeof(output));i++) ((BYTE *)caps)[i]=((const BYTE *)&output)[i];
    return MMSYSERR_NOERROR;
}
#undef OUTPUT_CAPS
