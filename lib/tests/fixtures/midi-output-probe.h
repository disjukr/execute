/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Exercise the software synthesizer only. No physical devices or recording. */
static unsigned midi_events;
static MIDIHDR *current_header;
static void CALLBACK on_midi(HMIDIOUT handle,UINT message,DWORD_PTR user,DWORD_PTR first,DWORD_PTR second)
{
    if (!handle || user!=0x1122334455667788ULL || second) ExitProcess(35);
    if (!midi_events && message==MOM_OPEN) midi_events++;
    else if (midi_events==1 && message==MOM_DONE && first==(DWORD_PTR)current_header &&
             current_header->dwFlags==(MHDR_PREPARED|MHDR_DONE)) midi_events++;
    else if (midi_events==2 && message==MOM_CLOSE) midi_events++;
    else ExitProcess(36);
}
static void check_midi_output(void)
{
    HMODULE mm=LoadLibraryW(L"winmm.dll");
#define LOAD_MIDI(name) __typeof__(&name) p##name=(void *)GetProcAddress(mm,#name); if (!p##name) ExitProcess(19)
    LOAD_MIDI(midiOutGetNumDevs);
    LOAD_MIDI(midiInGetNumDevs);
    LOAD_MIDI(midiOutGetDevCapsW);
    LOAD_MIDI(midiInGetDevCapsW);
    LOAD_MIDI(midiOutOpen);
    LOAD_MIDI(midiInOpen);
    LOAD_MIDI(midiInStart);
    LOAD_MIDI(midiOutGetID);
    LOAD_MIDI(midiOutShortMsg);
    LOAD_MIDI(midiOutPrepareHeader);
    LOAD_MIDI(midiOutLongMsg);
    LOAD_MIDI(midiOutUnprepareHeader);
    LOAD_MIDI(midiOutReset);
    LOAD_MIDI(midiOutClose);
#undef LOAD_MIDI
    FARPROC sound=GetProcAddress(mm,"PlaySoundA");
    if (!sound || sound!=GetProcAddress(mm,"PlaySound") || sound!=GetProcAddress(mm,(LPCSTR)2) ||
        GetProcAddress(mm,(LPCSTR)3) || GetProcAddress(mm,(LPCSTR)4)) ExitProcess(20);
    MIDIINCAPSW input;
    MIDIOUTCAPSW output;
    HMIDIIN in=(HMIDIIN)1;
    HMIDIOUT out;
    if (pmidiInGetNumDevs() || pmidiInGetDevCapsW(0,&input,sizeof(input))!=MMSYSERR_BADDEVICEID ||
        pmidiInOpen(&in,0,0,0,CALLBACK_NULL)!=MMSYSERR_BADDEVICEID || in ||
        pmidiInStart(in)!=MMSYSERR_INVALHANDLE) ExitProcess(21);
    if (pmidiOutGetNumDevs()!=1 || pmidiOutGetDevCapsW(1,&output,sizeof(output))!=MMSYSERR_BADDEVICEID ||
        pmidiOutGetDevCapsW(0,&output,sizeof(output)) || output.wTechnology!=MOD_SWSYNTH ||
        !output.szPname[0] || output.wChannelMask!=0xffff) ExitProcess(22);
    UINT id=99;
    if (pmidiOutOpen(&out,MIDI_MAPPER,(DWORD_PTR)on_midi,0x1122334455667788ULL,CALLBACK_FUNCTION) ||
        midi_events!=1 || pmidiOutGetID(out,&id) || id ||
        pmidiOutGetDevCapsW((UINT_PTR)out,&output,sizeof(output)) ||
        pmidiOutShortMsg(out,0x003c80)) ExitProcess(23);
    BYTE bytes[]={0xf0,0x7e,0x7f,0x09,0x01,0xf7};
    MIDIHDR header={(char *)bytes,sizeof(bytes)};
    current_header=&header;
    if (pmidiOutLongMsg(out,&header,sizeof(header))!=MIDIERR_UNPREPARED ||
        pmidiOutPrepareHeader(out,&header,0)!=MMSYSERR_INVALPARAM ||
        pmidiOutPrepareHeader(out,&header,sizeof(header)) || !(header.dwFlags&MHDR_PREPARED) ||
        pmidiOutLongMsg(out,&header,sizeof(header)) || midi_events!=2 ||
        pmidiOutUnprepareHeader(out,&header,sizeof(header)) || header.dwFlags!=MHDR_DONE)
        ExitProcess(24);
    if (pmidiOutReset(out) || pmidiOutClose(out) || midi_events!=3 ||
        pmidiOutShortMsg(out,0x003c80)!=MMSYSERR_INVALHANDLE ||
        pmidiOutClose(out)!=MMSYSERR_INVALHANDLE) ExitProcess(25);
    FreeLibrary(mm);
}
