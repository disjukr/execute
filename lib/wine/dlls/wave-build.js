import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

// The structures and callback pointers are native to the calling guest ABI.
export function writeWaveOutput(wine,work,wineFunction) {
  const waveform=join(wine,"dlls/winmm/waveform.c");
  writeFileSync(join(work,"wine-wave.inc"),[
    wineFunction(join(wine,"dlls/winmm/driver.c"),"DriverCallback"),
    wineFunction(join(wine,"dlls/winmm/winmm.c"),"WINMM_CheckCallback"),
    // PCM has an integral block alignment. Keep the full unsigned sample
    // counter, including the high bit that a signed MulDiv would lose.
    wineFunction(waveform,"WINMM_FramesToMMTime")
      .replace("MulDiv(played_frames, bytes_per_sec, sample_rate)",
               "played_frames * (bytes_per_sec / sample_rate)"),
    wineFunction(waveform,"waveOutGetPosition")
      .replace("WINMM_GetPosition((HWAVE)hWaveOut", "wave_position(hWaveOut"),
    ...["waveInPrepareHeader","waveInUnprepareHeader","waveOutPrepareHeader","waveOutUnprepareHeader"]
      .map(name=>wineFunction(waveform,name)
        .replace("WINMM_PrepareHeader((HWAVE)","prepare_wave_header("+Number(name.startsWith("waveOut"))+",TRUE, (HWAVE)")
        .replace("WINMM_UnprepareHeader((HWAVE)","prepare_wave_header("+Number(name.startsWith("waveOut"))+",FALSE, (HWAVE)")),
  ].join("\n"));
  const mmTime=readText(join(wine,"dlls/winmm/time.c"));
  const mmTimer=name=>wineFunction(join(wine,"dlls/winmm/time.c"),name)
    .replaceAll("timeGetTime()", "GetTickCount()")
    .replace("WakeConditionVariable(&TIME_cv);","");
  writeFileSync(join(work,"wine-mm-timer.inc"),[
    mmTime.slice(indexOf(mmTime,"typedef struct tagWINE_TIMERENTRY"),
                 indexOf(mmTime,"static CRITICAL_SECTION TIME_cbcrst;")),
    mmTimer("TIME_MMSysTimeCallback"),
    mmTimer("timeSetEvent").replace("TIME_MMTimeStart();",
      "if (!start_timer_thread()) new_id = timers[i].wTimerID = 0;"),
    mmTimer("timeKillEvent").replace("timer->wTimerID = 0;",
      "timer->wTimerID = 0;\n    if (timer_wake) SetEvent(timer_wake);"),
  ].join("\n"));
}
