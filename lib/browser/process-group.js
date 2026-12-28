import {ALCommand,createOpenAL,createOpenALUpdates} from "./openal.js";

// The compositor is the only writer. Never wait on a partially published
// sample or extrapolate a frame while the page is paused or hidden.
export function readCompositionTiming(shared,clock=globalThis.performance) {
  if (!shared) return;
  const version=Atomics.load(shared,0);
  if (version&1) return;
  const words=[Atomics.load(shared,1),Atomics.load(shared,2),Atomics.load(shared,3),Atomics.load(shared,4)];
  if (!words[0] || !words[3]) return;
  const age=(clock.timeOrigin+clock.now())*1000-(words[2]*2**32+words[1]);
  if (age<0 || age>=250000 || version!==Atomics.load(shared,0)) return;
  Atomics.store(shared,5,1);
  return words;
}

// Sample browser composition opportunities while an application is using
// them. Only the first caller waits for five frames. Polling the cached
// estimate must not stop the compositor for another five frames every 250 ms.
export function createCompositionTiming(host=globalThis) {
  // A sequence counter guards the four DWORDs. The last word tells the
  // sampler that the broker consumed a frame since the previous tick.
  const shared=new Uint32Array(new SharedArrayBuffer(6*4));
  const times=[];
  let frame,timeout,pending,finish,words,frames=0,until=0;
  function publish(result) {
    if (pending) {
      host.clearTimeout(timeout);
      finish(result);
      pending=finish=timeout=undefined;
    }
    words=result;
    Atomics.add(shared,0,1);
    for (let i=0;i<4;i++) Atomics.store(shared,i+1,words?.[i]??0);
    if (!words) Atomics.store(shared,5,0);
    Atomics.add(shared,0,1);
  }
  function cancel() {
    if (frame!==undefined) host.cancelAnimationFrame(frame);
    frame=undefined;
    times.length=0;
    publish(null);
    until=0;
  }
  function tick(stamp) {
    frame=undefined;
    const now=host.performance.now();
    if (Atomics.exchange(shared,5,0) && words) until=now+250;
    if (host.document.hidden || now>=until) return cancel();
    if (times.length && stamp-times.at(-1)>=250) {
      cancel();
      return;
    }
    if (!times.length || stamp>times.at(-1)) {
      times.push(stamp);
      frames=Math.min(frames+1,0xffff_ffff);
      if (times.length>5) times.shift();
      if (times.length===5) {
        const deltas=times.slice(1).map((time,i)=>time-times[i]).sort((a,b)=>a-b);
        const period=Math.round((deltas[1]+deltas[2])*500);
        // Same microsecond epoch as the guest QPC implementation in run.js.
        const qpc=Math.floor((host.performance.timeOrigin+stamp)*1000);
        publish([period,qpc>>>0,Math.floor(qpc/2**32),frames]);
      }
    }
    frame=host.requestAnimationFrame(tick);
  }
  function read() {
    if (host.document.hidden) { cancel(); return Promise.resolve(null); }
    const now=host.performance.now();
    if (now>=until || (words && now-times.at(-1)>=250)) cancel();
    if (pending) return pending;
    until=now+250;
    if (words) return Promise.resolve(words);
    pending=new Promise(resolve=>{ finish=resolve; });
    timeout=host.setTimeout(cancel,250);
    frame=host.requestAnimationFrame(tick);
    return pending;
  }
  return {read,cancel,shared};
}

// A DirectSound play replaces its source. A WinMM write appends another
// header to the same device. Schedule adjacent headers on the audio clock,
// even when several arrive in the same turn of the browser event loop.
export function createPcmPlayer(volume,create=()=>new AudioContext(),base,now=()=>performance.now()/1000) {
  const sources=new Map();
  const waves=new Map();
  const audioPorts=new Map();
  const updates=new Map();
  function drain(pid,wake=false) {
    updates.get(pid)?.drain((...args)=>al.updateSpatial(pid,...args),wake);
  }
  function beforeAudioRequest(pid,{command,object,param}) {
    const queue=updates.get(pid);
    if (!queue) return;
    if (command===ALCommand.destroy || command===ALCommand.deleteSources ||
        (command===ALCommand.setGlobal && param===0xd000))
      queue.revoke();
    if (command===ALCommand.queue ||
        (command===ALCommand.setSource && (param===0x1009 || param===0x1003)))
      queue.revoke({object});
    drain(pid);
  }
  function disconnect(pid,tid) {
    for (const [port,owner] of audioPorts) {
      if ((pid!==undefined && owner.pid!==pid) || (tid!==undefined && owner.tid!==tid)) continue;
      drain(owner.pid,true);
      audioPorts.delete(port);
      port.onmessage=null;
      port.close();
      Atomics.store(owner.status,0,-2);
      Atomics.notify(owner.status,0);
    }
  }
  let audio,outputGain,al,streamRate=1;
  function initialize() {
    if(!audio) {
      audio=create();
      outputGain=audio.createGain();
      outputGain.gain.value=volume();
      outputGain.connect(audio.destination);
      audio.addEventListener?.("statechange",flushWaves);
    }
  }
  function decode(bytes,channels,bits,rate) {
    const frames=Math.floor(bytes.length/(channels*bits/8));
    // DirectSound accepts pitches outside Web Audio's sample-rate range.
    // A pitched source keeps its PCM frame offsets on the original clock.
    const sampleRate=rate<3000 || rate>192000 ? 48000 : rate;
    const buffer=audio.createBuffer(channels,frames,sampleRate);
    const pcm=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    for(let ch=0;ch<channels;ch++){
      const out=buffer.getChannelData(ch);
      for(let i=0;i<frames;i++) {
        const index=i*channels+ch;
        out[i]=bits===8 ? (bytes[index]-128)/128 : pcm.getInt16(index*2,true)/32768;
      }
    }
    return buffer;
  }
  function stop(key) {
    waves.delete(key);
    const entry=sources.get(key);
    if (!entry) return;
    sources.delete(key);
    for(const source of entry.active) source.stop();
    if(entry.mixer) {
      Atomics.store(entry.clock,3,1);
      entry.mixer.disconnect();
      entry.gain.disconnect();
      entry.pan.disconnect();
    }
  }
  let loopModule,loopUnavailable=false;
  async function startMixer(key,entry) {
    try {
      loopModule??=audio.audioWorklet.addModule(new URL('pcm-loop.js',base));
      await loopModule;
      if (sources.get(key)!==entry) return;
      const {channels,bits}=entry;
      const node=new AudioWorkletNode(audio,'execute-dsound-loop',{
        numberOfInputs:0,numberOfOutputs:1,outputChannelCount:[channels],
        processorOptions:{channels,bits,memory:entry.clock.buffer},
      });
      node.connect(entry.gain);
      entry.mixer=node;
      entry.lastPatch=undefined;
      for(const source of entry.active) source.stop();
    } catch {
      // Embedders can disallow worklets. Keep using buffer sources there.
      if (sources.get(key)!==entry) return;
      loopUnavailable=true;
      sound({...entry.lastPatch,op:4,bytes:entry.loop});
    }
  }
  function patchLoop(key,event) {
    const entry=sources.get(key);
    const {channels,bits,rate,size,offset,position,bytes}=event;
    const align=channels*bits/8;
    if (!entry?.loop || entry.loop.length!==size || entry.channels!==channels || entry.bits!==bits ||
        size%align || position>=size || offset>=size || !bytes?.length || bytes.length>size ||
        rate<100 || rate>200000) return;
    const first=Math.min(bytes.length,size-offset);
    entry.loop.set(bytes.subarray(0,first),offset);
    if (first<bytes.length) entry.loop.set(bytes.subarray(first),0);
    if (!base || !audio.audioWorklet || loopUnavailable) {
      sound({...event,op:4,bytes:entry.loop});
      return;
    }
    // Only promote a looping source once a guest actually changes it.
    // Static effects keep Web Audio's native playback and resampling.
    const start=!entry.clock;
    if (start) {
      const memory=new SharedArrayBuffer(16+size);
      entry.clock=new Int32Array(memory,0,4);
      const shared=new Uint8Array(memory,16);
      shared.set(entry.loop);
      entry.loop=shared;
    }
    Atomics.store(entry.clock,0,rate);
    Atomics.store(entry.clock,1,Math.floor(position/align));
    Atomics.add(entry.clock,2,1);
    if (!entry.mixer) entry.lastPatch=event;
    if (start) void startMixer(key,entry);
  }
  // WinMM advances even when autoplay has suspended the Web Audio clock.
  // Keep unexpired samples on the guest timeline until the device runs.
  // Stopping a scheduled node cannot free it until Web Audio processes it.
  function flushWaves() {
    if (audio.state!=="running") return;
    const wall=now(),device=audio.currentTime;
    for (const [key,wave] of waves) {
      if (!wave.pending) continue;
      const packets=wave.pending;
      wave.pending=undefined;
      wave.end=device+Math.max(0,wave.end-wall);
      for (const {event,start,end} of packets) {
        if (end<=wall) continue;
        const skip=Math.floor(Math.max(0,wall-start)*event.rate);
        play(key,event,device+Math.max(0,start-wall),skip);
      }
    }
  }
  function queueWave(key,event,frames) {
    let wave=waves.get(key);
    if (!wave) waves.set(key,wave={end:0});
    const blocked=audio.state==="suspended" || audio.state==="interrupted";
    const time=blocked ? now() : audio.currentTime;
    if (blocked) {
      if (!wave.pending) {
        wave.pending=[];
        wave.end=time+Math.max(0,wave.end-audio.currentTime);
      }
      while (wave.pending.length && wave.pending[0].end<=time) wave.pending.shift();
    } else if (wave.pending) flushWaves();
    const start=Math.max(time,wave.end);
    wave.end=start+frames/event.rate;
    // WASAPI engines can submit hundreds of tiny silent buffers per second.
    // Their duration still separates adjacent sounds on the same device.
    const silence=event.bits===8 ? 128 : 0;
    if (event.bytes.every(byte=>byte===silence)) return;
    if (blocked) wave.pending.push({event,start,end:wave.end});
    else play(key,event,start);
  }
  function sound(event) {
    const queue=event.op===6;
    const key=event.pid+'/'+(queue || event.op===7 ? 'wave/' : '')+event.id;
    if(event.op===2 || event.op===7) { stop(key);return; }
    if(event.op===10) { patchLoop(key,event);return; }
    if(event.bytes) {
      if(!queue) stop(key);
      const {rate,channels,bits,bytes}=event;
      if(![8,16].includes(bits) || ![1,2].includes(channels) ||
          rate<(queue ? 3000 : 100) || rate>(queue ? 192000 : 200000)) return;
      const frames=Math.floor(bytes.length/(channels*bits/8));
      if(!frames) return;
      initialize();
      if (queue) return queueWave(key,event,frames);
    }
    play(key,event,0);
  }
  function play(key,event,when,skip=0) {
    if(event.bytes) {
      const {rate,channels,bits,bytes}=event;
      let entry=sources.get(key);
      const buffer=decode(bytes,channels,bits,rate),sampleRate=buffer.sampleRate;
      if(!entry) {
        const gain=audio.createGain(),pan=audio.createStereoPanner();
        gain.connect(pan).connect(outputGain);
        entry={gain,pan,active:new Set()};
        sources.set(key,entry);
      }
      if(event.op===4) Object.assign(entry,{loop:bytes,channels,bits});
      const source=audio.createBufferSource();
      source.buffer=buffer;source.loop=event.op===4;
      source.playbackRate.value=rate/sampleRate;
      source.connect(entry.gain);
      entry.active.add(source);
      source.onended=()=>{
        source.disconnect();
        entry.active.delete(source);
        if(entry.active.size || entry.mixer) return;
        entry.gain.disconnect();entry.pan.disconnect();
        if(sources.get(key)===entry) sources.delete(key);
      };
      source.start(when,(event.position/(channels*bits/8)+skip)/sampleRate);
    }
    const entry=sources.get(key);
    if(entry) {
      if(event.op===3 && event.rate>=100 && event.rate<=200000) {
        if(entry.clock) Atomics.store(entry.clock,0,event.rate);
        for(const source of entry.active) source.playbackRate.value=event.rate/source.buffer.sampleRate;
      }
      entry.pan.pan.value=Math.max(-1,Math.min(1,event.pan/10000));
      entry.gain.gain.value=10**(Math.min(0,event.volume)/2000);
    }
  }
  return {
    sound,
    paceStreams(rate) {
      for (const pid of updates.keys()) drain(pid);
      streamRate=rate;
      al?.paceStreams(rate);
    },
    openAL(data) {
      try {
        initialize();
        al??=createOpenAL(audio,outputGain,decode,streamRate);
        beforeAudioRequest(data.pid,data);
        const result=al.request(data);
        if (!result && (data.command===ALCommand.getSource || data.command===ALCommand.setSource) &&
            updates.has(data.pid) && al.canUpdate(data)) updates.get(data.pid).grant(data);
        return result;
      } catch (error) {
        updates.get(data.pid)?.revoke();
        // A host without an available audio device can still run a guest.
        if (!(error instanceof DOMException || error instanceof RangeError)) throw error;
        return 0xa005;
      }
    },
    connectOpenAL({pid,tid,port,status,queue}) {
      if (queue && !updates.has(pid)) updates.set(pid,createOpenALUpdates(queue));
      const pending=updates.get(pid);
      audioPorts.set(port,{pid,tid,status});
      port.onmessage=({data})=>{
        if (!audioPorts.has(port)) return;
        if (data===null && pending) {
          // One notification per process. A synchronous command on any
          // port drains immediately. Otherwise collect adjacent updates
          // until the next timer turn, including the last update at rest.
          setTimeout(()=>{ if (pending===updates.get(pid)) drain(pid,true); },0);
          return;
        }
        // The broker assigned the process identity. A command cannot
        // select another process's context or its completion word.
        let error=0xa005;
        const started=status.length>1 && performance.now();
        try { error=this.openAL({...data,pid}); }
        finally {
          if (status.length>1) status[1]=1+Math.round(1000*(performance.now()-started));
          Atomics.store(status,0,error);
          Atomics.notify(status,0);
        }
      };
    },
    disconnectOpenAL(pid,tid) { disconnect(pid,tid); },
    resume() { if(audio?.state==='suspended') void audio.resume(); },
    updateVolume() { if(outputGain) outputGain.gain.value=volume(); },
    stopProcess(pid) {
      updates.get(pid)?.revoke();
      disconnect(pid);
      updates.delete(pid);
      al?.release(pid);
      for(const key of waves.keys()) if(key.startsWith(pid+'/')) waves.delete(key);
      for(const key of sources.keys()) if(key.startsWith(pid+'/')) stop(key);
    },
    close() {
      for (const queue of updates.values()) queue.revoke();
      disconnect();
      updates.clear();
      al?.release();
      waves.clear();
      for(const key of sources.keys()) stop(key);
      if(audio) void audio.close();
    },
  };
}

// Four slots, each containing a sequence counter and XINPUT_STATE. A
// disconnected slot has packet number zero. Poll once per display frame
// when a guest uses XInput, never once per guest API call.
const standardGamepadButtons=[0x1000,0x2000,0x4000,0x8000,0x100,0x200,0,0,32,16,64,128,1,2,4,8,0x400];
export function publishGamepads(words,pads) {
  const axis=x=>Math.round(Math.max(-1,Math.min(1,x||0))*(x<0 ? 32768 : 32767))&65535;
  const trigger=button=>Math.round(Math.max(0,Math.min(1,button?.value||0))*255);
  for (let slot=0; slot<4; slot++) {
    const pad=pads[slot],base=slot*5;
    const present=!!pad?.connected && pad.mapping==='standard';
    let buttons=0,left=0,right=0;
    if (present) {
      for (let i=0;i<standardGamepadButtons.length;i++) if (pad.buttons[i]?.pressed) buttons|=standardGamepadButtons[i];
      buttons|=trigger(pad.buttons[6])<<16 | trigger(pad.buttons[7])<<24;
      left=axis(pad.axes[0]) | axis(-pad.axes[1])<<16;
      right=axis(pad.axes[2]) | axis(-pad.axes[3])<<16;
    }
    const old=Atomics.load(words,base+1);
    if (!!old===present && words[base+2]===buttons && words[base+3]===left && words[base+4]===right) continue;
    Atomics.add(words,base,1);
    Atomics.store(words,base+1,present ? ((old+1)|0)||1 : 0);
    Atomics.store(words,base+2,buttons);
    Atomics.store(words,base+3,left);
    Atomics.store(words,base+4,right);
    Atomics.add(words,base,1);
  }
}

// PC set 1 make codes. Bit 8 denotes an extended key.
const scanCodes=new Map();
function scanRow(first,codes) {
  codes.split(' ').forEach((code,index)=>scanCodes.set(code,first+index));
}
scanRow(1,'Escape Digit1 Digit2 Digit3 Digit4 Digit5 Digit6 Digit7 Digit8 Digit9 Digit0 Minus Equal Backspace Tab KeyQ KeyW KeyE KeyR KeyT KeyY KeyU KeyI KeyO KeyP BracketLeft BracketRight Enter ControlLeft KeyA KeyS KeyD KeyF KeyG KeyH KeyJ KeyK KeyL Semicolon Quote Backquote ShiftLeft Backslash KeyZ KeyX KeyC KeyV KeyB KeyN KeyM Comma Period Slash ShiftRight NumpadMultiply AltLeft Space CapsLock F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 NumLock ScrollLock Numpad7 Numpad8 Numpad9 NumpadSubtract Numpad4 Numpad5 Numpad6 NumpadAdd Numpad1 Numpad2 Numpad3 Numpad0 NumpadDecimal');
scanRow(0x56,'IntlBackslash F11 F12');
scanRow(0x11c,'NumpadEnter ControlRight');
scanRow(0x135,'NumpadDivide');
scanRow(0x138,'AltRight');
scanRow(0x147,'Home ArrowUp PageUp');
scanRow(0x14b,'ArrowLeft');
scanRow(0x14d,'ArrowRight');
scanRow(0x14f,'End ArrowDown PageDown Insert Delete');
scanRow(0x15b,'MetaLeft MetaRight ContextMenu');
// Leave physical keys to Wine. EditContext supplies complete UTF-16 runs;
// TSF owns provisional text and ordinary controls only receive commits.
// Chrome deactivates the EditContext after blur and focusout. Detaching
// it inside either event can leave a closed window receiving later DOM
// input. Keep one context per element and release the guest route on blur.
const textInputs = new WeakMap();
const compositionRects = new WeakMap();

function updateCompositionBounds(canvas) {
  const context=canvas.editContext;
  if (!context || !canvas.width || !canvas.height) return;
  const bounds=canvas.getBoundingClientRect();
  context.updateControlBounds(bounds);
  const rect=compositionRects.get(canvas);
  if (!context.updateSelectionBounds) return;
  if (!rect) return;
  const [left,top,right,bottom]=rect;
  const sx=bounds.width/canvas.width,sy=bounds.height/canvas.height;
  context.updateSelectionBounds(new DOMRect(bounds.left+left*sx,bounds.top+top*sy,
    Math.max(1,(right-left)*sx),Math.max(1,(bottom-top)*sy)));
}
function bindTextInput(element, send) {
  if (typeof EditContext !== "function") return;
  element.addEventListener("focusin", ({target}) => {
    // EditContext makes the target's DOM text a caret destination, even
    // when the title uses user-select:none. Only the guest raster takes
    // text input. The frame still delegates keys from native menu controls.
    if (!(target instanceof HTMLCanvasElement)) return;
    if (!target.editContext) installTextContext(target);
    // Reparented child canvases may now belong to another guest frame.
    const input = textInputs.get(target.editContext);
    if (input) input.route = {element, send};
  });
}

function installTextContext(target) {
  const context = new EditContext();
  const input = {route:null};
  textInputs.set(context, input);
  target.editContext = context;
  let composing = false, pending = false;
  function cancel() {
    if (pending) input.route?.send("", false, 0);
    pending = composing = false;
  }
  function clear() {
    context.updateText(0, context.text.length, "");
    context.updateSelection(0, 0);
  }
  target.addEventListener("blur", () => {
    cancel();
    input.route = null;
    if (context.text) clear();
  });
  context.addEventListener("compositionstart", event => {
    if (!event.isTrusted || !input.route) return;
    composing = true;
    updateCompositionBounds(target);
  });
  function update(event) {
    if (!event.isTrusted) return;
    if (event.type === "compositionend") composing = false;
    const text = context.text, caret = context.selectionEnd;
    if (!composing) clear();
    const route = input.route;
    // A text run must not synthesize control keys or incomplete surrogate pairs.
    if (!route || target.editContext !== context || document.activeElement !== target || !document.hasFocus() ||
        !route.element.contains(target) || route.element.hasAttribute("data-dwm-cloaked") ||
        /[\x00-\x1f\x7f-\x9f\ud800-\udfff\ufffe\uffff]/u.test(text)) {
      if (!composing) cancel();
      return;
    }
    if (text || pending) route.send(text, composing, caret);
    pending = composing && !!text;
  }
  context.addEventListener("textupdate", update);
  context.addEventListener("compositionend", update);
}

function animateWindow(element) {
  return !element.hasAttribute('data-dwm-no-transitions') &&
    !matchMedia('(prefers-reduced-motion: reduce)').matches;
}
// Win32 button IDs and ordering follow Wine's user32 message-box resources.
const buttons=[
  [[1,'OK']],
  [[1,'OK'],[2,'Cancel']],
  [[3,'Abort'],[4,'Retry'],[5,'Ignore']],
  [[6,'Yes'],[7,'No'],[2,'Cancel']],
  [[6,'Yes'],[7,'No']],
  [[4,'Retry'],[2,'Cancel']],
  [[2,'Cancel'],[10,'Try Again'],[11,'Continue']],
];

function createMessageBox(display) {
  const active=new Map();
  function closeProcess(pid) {
    for (const [key,box] of active) if (pid===undefined || box.pid===pid) box.done(0);
  }
  function open({id,pid,type,title,text,task},owner) {
    return new Promise(resolve=>{
      const choices=task?.choices ?? buttons[type&15];
      if (!choices || !display.isConnected) { resolve({result:0}); return; }
      const dialog=document.createElement('dialog');
      dialog.className='execute-message-box';
      dialog.setAttribute('aria-label',title || 'Message');
      dialog.style.maxWidth='min(56rem, 94vw)';
      if (task?.rtl || type&0x100000) dialog.dir='rtl';
      if (task?.width) dialog.style.width=`min(${task.width*1.75}px, 90vw)`;
      const heading=document.createElement('strong');
      heading.textContent=title;
      const body=document.createElement('p');
      body.textContent=text;
      body.style.whiteSpace='pre-wrap';
      if (type&0x80000) body.style.textAlign='right';
      const actions=document.createElement('div');
      const keys=new Map();
      function commandLabel(label,control) {
        return label.replace(/&(&|.)?/gu,(_,ch)=>{
          if (ch==='&') return '&';
          if (!ch) return '';
          const key=ch.toLowerCase();
          if (!keys.has(key)) {
            keys.set(key,control);
            control.setAttribute('aria-keyshortcuts','Alt+'+ch);
          }
          return ch;
        });
      }
      dialog.addEventListener('keydown',event=>{
        const control=keys.get(event.key.toLowerCase());
        if (!event.altKey || event.ctrlKey || event.metaKey || !control) return;
        event.preventDefault();
        control.click();
      });
      let verification;
      function done(result) {
        if (!active.delete(id)) return;
        dialog.close();
        dialog.remove();
        resolve({result,checked:verification?.checked});
      }
      active.set(id,{pid,done});
      const defaultIndex=task?.defaultIndex ?? ((type>>8&3)<choices.length ? type>>8&3 : 0);
      choices.forEach(([id,label],index)=>{
        const button=document.createElement('button');
        button.type='button';
        button.textContent=commandLabel(label,button);
        button.autofocus=index===defaultIndex;
        button.addEventListener('click',()=>done(id));
        actions.append(button);
      });
      const cancel=task?.cancel ?? (choices.find(([id])=>id===2)?.[0] ?? (choices.length===1 ? choices[0][0] : 0));
      dialog.addEventListener('cancel',event=>{
        event.preventDefault();
        if (cancel) done(cancel);
      });
      if (title) dialog.append(heading);
      const icon={16:['Error','⛔'],32:['Question','?'],48:['Warning','⚠'],64:['Information','ℹ']}[type&0xf0];
      if (icon) {
        const glyph=document.createElement('span');
        glyph.setAttribute('role','img');
        glyph.setAttribute('aria-label',icon[0]);
        glyph.textContent=icon[1];
        glyph.style.setProperty('margin-inline-start','.5rem');
        dialog.append(glyph);
      }
      if (task?.instruction) {
        const instruction=document.createElement('h2');
        instruction.textContent=task.instruction;
        dialog.append(instruction);
      }
      if (text) dialog.append(body);
      if (task?.verification) {
        const label=document.createElement('label');
        verification=document.createElement('input');
        verification.type='checkbox';
        verification.checked=task.checked;
        label.append(verification,commandLabel(task.verification,verification));
        dialog.append(label);
      }
      dialog.append(actions);
      display.append(dialog);
      try {
        dialog.showModal();
        if (task?.relative && owner?.isConnected) {
          const rect=owner.getBoundingClientRect();
          const center=(p,size,extent,viewport)=>Math.max(0,Math.min(viewport-extent,p+(size-extent)/2));
          Object.assign(dialog.style,{position:'fixed',margin:'0',inset:'auto',
            left:center(rect.left,rect.width,dialog.offsetWidth,innerWidth)+'px',
            top:center(rect.top,rect.height,dialog.offsetHeight,innerHeight)+'px'});
        }
      } catch { done(0); }
    });
  }
  return {open,closeProcess};
}

// Every COM callback must run on the thread blocked in Show. Each such
// callback completes one broker wait. Resuming it opens the next wait on
// the very same provider, retaining its view, focus and selection.
export function fileDialogSession(provider, request, signal, live, send, done) {
  const pending=[];
  let current, closed=false;
  function pump() {
    if (!send || !pending.length) return;
    const reply=send;
    send=undefined;
    current=pending.shift();
    reply({kind:"event",event:current.event});
  }
  function notify(event) {
    if (closed) return Promise.resolve("close");
    return new Promise(resolve=>{
      pending.push({event,resolve});
      pump();
    });
  }
  function finish(result) {
    if (closed) return;
    closed=true;
    signal.removeEventListener("abort",cancel);
    current?.resolve("close");
    for (const item of pending) item.resolve("close");
    pending.length=0;
    done();
    send?.(result);
  }
  function cancel() { finish({kind:"cancel"}); }
  if (signal.aborted) cancel();
  else {
    signal.addEventListener("abort",cancel,{once:true});
    Promise.resolve().then(()=>{
      if (!closed) return live ? provider(request,signal,notify) : provider(request,signal);
    }).then(result=>finish(result?.kind==="event" ? undefined : result),()=>finish());
  }
  return (response,reply)=>{
    if (closed || !current || send) return reply({kind:"cancel"});
    const event=current;
    current=undefined;
    send=reply;
    event.resolve(response);
    pump();
  };
}

// Each isolated Wine server can allocate the same guest PIDs and TIDs.
// Give traced launches a page-local identity, including concurrent ones.
let nextPulmuGroup = 0;

// Start one isolated Wine server session. File names are relative to the shared C:\ image catalog.
export async function runProcessGroup(module, files, path, write, options = {}) {
  if (!globalThis.crossOriginIsolated) throw Error('Process workers require a cross-origin isolated page');
  const pulmuGroup = options.onPulmu ? ++nextPulmuGroup : 0;
  const base = options.baseURL || document.baseURI;
  const broker = new Worker(new URL('server-worker.js', base));
  return new Promise((resolve, reject) => {
    const area = options.display ?? document.documentElement;
    const messageBoxes=createMessageBox(area);
    // A standalone display has no reserved work area. In ExecuteDesktop
    // only rcWork excludes the taskbar, not the monitor or display mode.
    const monitor=area.matches('.execute-desktop > .execute-workarea') ? area.parentElement : area;
    const screenSize = new BigInt64Array(new SharedArrayBuffer(3*BigInt64Array.BYTES_PER_ELEMENT));
    const gamepadState=new Int32Array(new SharedArrayBuffer(4*5*4));
    let gamepadFrame=0,gamepadsStarted=false;
    function pollGamepads() {
      if (timingClosed) return;
      let pads=[];
      try {
        if (!document.hidden && document.hasFocus()) pads=navigator.getGamepads?.() ?? [];
      } catch { /* Gamepads can be disabled by the embedding page. */ }
      publishGamepads(gamepadState,pads);
      gamepadFrame=pads.some(pad=>pad?.connected && pad.mapping==='standard') ? requestAnimationFrame(pollGamepads) : 0;
    }
    let guestStarted=false;
    let previousScreenSize;
    function updateScreenSize() {
      const width=monitor.clientWidth,height=monitor.clientHeight;
      // Collapsing a pane or hiding its tab isn't a 0x0 display mode.
      if ((!width || !height) && previousScreenSize!==undefined) return;
      const size=BigInt(width)|(BigInt(height)<<32n);
      Atomics.store(screenSize,2,BigInt(area.clientWidth)|(BigInt(area.clientHeight)<<32n));
      if (size===previousScreenSize) return;
      previousScreenSize=size;
      Atomics.store(screenSize,0,size);
      // Publish the changed settings before advancing the desktop serial.
      const generation=Atomics.add(screenSize,1,1n)+1n;
      if (guestStarted) broker.postMessage({kind:'displayChanged',generation,width,height});
    }
    updateScreenSize();
    const areaObserver = new ResizeObserver(updateScreenSize);
    areaObserver.observe(area);
    if (monitor!==area) areaObserver.observe(monitor);
    const surfaces = new Map();
    const cursorImages=new Map();
    const cursorStyle=shape=>typeof shape==='number' ? cursorImages.get(shape) ?? 'default' : shape;
    function cursorImage({id,width,height,x,y,mono,pixels}) {
      if (!pixels) { cursorImages.delete(id); return; }
      // The guest supplies top-down, word-aligned DDB planes. An AND mask
      // accompanies either a second monochrome XOR mask or BGRA pixels.
      const stride=2*Math.ceil(width/16),offset=stride*height;
      const canvas=document.createElement('canvas');
      canvas.width=width;canvas.height=height;
      const ctx=canvas.getContext('2d');
      if (!ctx) return;
      const image=ctx.createImageData(width,height),dst=image.data;
      let alpha=false;
      if (!mono) for (let i=offset+3;i<pixels.length;i+=4) if (pixels[i]) { alpha=true;break; }
      for (let row=0,i=0;row<height;row++) for (let col=0;col<width;col++,i+=4) {
        const pos=row*stride+Math.floor(col/8),bit=128>>(col&7);
        const masked=pixels[pos]&bit;
        if (mono) {
          const white=!!(pixels[offset+pos]&bit);
          dst[i]=dst[i+1]=dst[i+2]=white ? 255 : 0;
          // CSS has no destination XOR. Keep invert pixels visible.
          dst[i+3]=masked && !white ? 0 : 255;
        } else {
          dst[i]=pixels[offset+i+2];dst[i+1]=pixels[offset+i+1];dst[i+2]=pixels[offset+i];
          dst[i+3]=alpha ? pixels[offset+i+3] : masked ? 0 : 255;
        }
      }
      ctx.putImageData(image,0,0);
      cursorImages.set(id,'url("'+canvas.toDataURL()+'") '+x+' '+y+', default');
    }
    function setFullscreen(surface,mode) {
      const {element}=surface;
      if (mode?.fullscreen && !surface.child) {
        element.style.setProperty('--fullscreen-ratio',String(mode.width/mode.height));
        element.setAttribute('data-fullscreen','');
      } else if (element.hasAttribute('data-fullscreen')) {
        element.removeAttribute('data-fullscreen');
        element.style.removeProperty('--fullscreen-ratio');
      } else return;
      updateScreenSize();
    }
    const carets = new Map();
    const oleDropWindows = new Set();
    const fileDialogs=new Set();
    const panDirections = new Map();
    function updateCloaks() {
      for (const surface of surfaces.values()) {
        // Child visibility/clipping is inherited from the actual DOM parent.
        if (surface.child) continue;
        let owner=surface, cloaked=false;
        for (let depth=0; owner?.pid===surface.pid && depth<128; depth++) {
          if (owner.appCloak) { cloaked=true; break; }
          owner=surfaces.get(owner.owner);
        }
        // Keep layout and backing canvas alive for guest paint and composition.
        if (cloaked===surface.element.hasAttribute('data-dwm-cloaked')) continue;
        if (cloaked) {
          surface.releaseInput();
          if (surface.element.contains(document.activeElement)) document.activeElement.blur();
        }
        surface.element.toggleAttribute('data-dwm-cloaked',cloaked);
        shell({kind:'dwmCloak',hwnd:surface.hwnd,cloaked});
      }
    }
    const volume=()=>options.isMuted?.() ? 0 : 1;
    const pcm=createPcmPlayer(volume,undefined,base);
    let activatingByPointer=false;
    const send=message=>{
      // Wine applies WM_MOUSEACTIVATE when it dequeues the hardware click.
      if (activatingByPointer && message.kind==='activate') return;
      broker.postMessage(message);
    };
    const shell=(event)=>options.onShellEvent?.(event,send);
    const menuListeners=new AbortController();
    function dismissMenus(target) {
      for (const {element} of surfaces.values()) {
        const menu=element.querySelector('nav');
        if (menu && !menu.contains(target)) closeMenus(menu);
      }
    }
    const outside=e=>dismissMenus(e.target);
    document.addEventListener('pointerdown',outside,{capture:true,signal:menuListeners.signal});
    document.addEventListener('focusin',outside,{signal:menuListeners.signal});
    window.addEventListener('blur',()=>dismissMenus(null),{signal:menuListeners.signal});
    let timingClosed=false;
    const timing=createCompositionTiming();
    document.addEventListener('visibilitychange',()=>{
      if(document.hidden) {
        timing.cancel();
        dismissMenus(null);
      }
    },{signal:menuListeners.signal});
    let compositionGpu;
    function shutdown() {
      compositionGpu?.dispose();
      options.d3d11?.dispose();
      void vulkan?.then(v=>v.dispose(),()=>{});
      timingClosed=true;
      if (gamepadFrame) cancelAnimationFrame(gamepadFrame);
      timing.cancel();
      options.signal?.removeEventListener('abort',abort);
      areaObserver.disconnect();
      menuListeners.abort();
      messageBoxes.closeProcess();
      for (const dialog of fileDialogs) dialog.controller.abort();
      removeSurfaces();
      options.testGraphicsSnapshots?.dispose();
      options.guestFiles?.release();
      options.guestRegistry?.release();
      options.guestNetwork?.release();
      options.directoryWatchHost?.dispose();
      broker.terminate();
      pcm.close();
      if(midiReady) midiReady.then(s=>s.audioContext.close()).catch(console.error);
      midiFrame?.remove();
      shell({kind:'drained'});
    }
    function abort() { shutdown(); reject(new DOMException('Desktop closed','AbortError')); }
    if(options.signal?.aborted) {abort();return;}
    options.signal?.addEventListener('abort',abort,{once:true});
    let midiFrame, midiReady;
    options.audioState?.addEventListener('change',()=>{
      pcm.updateVolume();
      if(midiReady) midiReady.then(s=>s.setMasterVol(volume()*0.5)).catch(console.error);
    },{signal:menuListeners.signal});
    function midiMessage(word,bytes) {
      if(!midiReady) {
        midiFrame=document.createElement('iframe');
        midiFrame.hidden=true;
        document.body.append(midiFrame);
        const frame=midiFrame.contentWindow;
        const script=frame.document.createElement('script');
        script.src=new URL('webaudio-tinysynth.min.js',base);
        midiReady=new Promise((resolve,reject)=>{
          script.onload=()=>{
            const synth=new frame.WebAudioTinySynth({useReverb:0});
            synth.setMasterVol(volume()*0.5);
            resolve(synth);
          };
          script.onerror=()=>reject(Error('Could not load the MIDI synthesizer'));
        });
        frame.document.head.append(script);
      }
      midiReady.then(synth=>synth.send(bytes ?? [word&255,(word>>>8)&127,(word>>>16)&127])).catch(console.error);
    }
    function updatePopupGlass(surface) {
      const {element}=surface;
      const style=parseInt(element.dataset.windowStyle,16);
      // A frameless WS_POPUP extended over the entire client supplies its
      // own outline. It has no caption, sizing frame or opaque backplate.
      surface.popupGlass=element.dataset.dwmExtension==='sheet' && !surface.applicationFrame &&
        !!(style&0x80000000) && !(style&0xc40000);
      element.toggleAttribute('data-popup-glass',surface.popupGlass);
    }
    function applyWindowStyle(surface,style) {
      const {element}=surface;
      // The desktop supplies frame controls for a packaged root CoreWindow.
      // Keep its popup style and client rectangle intact inside the guest.
      const frame=surface.applicationFrame;
      const systemMenu=frame || !!(style&0x80000);
      const canMinimize=frame || (systemMenu && !!(style&0x20000));
      const canMaximize=frame || (systemMenu && !!(style&0x10000));
      const canResize=frame || !!(style&0x40000);
      element.dataset.windowStyle=style.toString(16);
      updatePopupGlass(surface);
      const caption=element.querySelector('.execute-caption');
      caption.hidden=!frame && (surface.clientCaption || (style & 0xc00000)!==0xc00000);
      element.toggleAttribute('data-client-caption',!!surface.clientCaption && !frame);
      // DS_MODALFRAME dialogs only show a caption icon if the class supplies one.
      const icon=caption.querySelector('.execute-app-icon');
      if(icon) icon.hidden=!systemMenu || (surface.dialog && (style & 0x80) && !surface.hasIcon);
      const minimize=element.querySelector('[data-control=minimize]');
      if(minimize) minimize.hidden=!canMinimize;
      element.querySelector('[data-control=close]').hidden=!systemMenu;
      if (!surface.disposeResize && (canResize || canMaximize)) {
        surface.disposeResize=installResize(surface, (width,height,maximized)=>
          send({kind:'resize',tid:surface.tid,hwnd:surface.hwnd,width,height,maximized}));
      }
      if(surface.disposeResize) {
        element.toggleAttribute('data-resizable',canResize);
        element.querySelector('.execute-zoom').hidden=!canMaximize;
      }
    }
    function showSurface(surface) {
      const {element}=surface;
      surface.visibilityMotion?.cancel();
      element.hidden=false;
      element.inert=!!surface.disabled;
      if (surface.initialPosition) {
        const {x,y}=surface.initialPosition;
        const area=element.parentElement;
        // Win32 uses x to select default placement for both coordinates.
        const center=x===-2147483648 || x===0x8000;
        element.style.left=(center ? (area.clientWidth-element.offsetWidth)/2 : x)+'px';
        element.style.top=(center ? (area.clientHeight-element.offsetHeight)/2 : y)+'px';
        surface.initialPosition=null;
      }
      if (!animateWindow(element)) return;
      surface.visibilityMotion=element.animate([
        {scale:'.95',opacity:0}, {scale:'1',opacity:1}
      ],{id:'window-open',duration:167,easing:'cubic-bezier(0,0,0,1)'});
    }
    function hideSurface(surface,remove=false) {
      const {element}=surface;
      const finish=()=>{if(remove) element.remove(); else element.hidden=true;};
      if (element.hidden || options.signal?.aborted || !animateWindow(element)) {
        surface.visibilityMotion?.cancel();
        finish();
        return;
      }
      element.inert=true;
      let motion=surface.visibilityMotion;
      if (motion?.id!=='window-close' || motion.playState!=='running') {
        const style=getComputedStyle(element);
        const from={scale:style.scale==='none'?'1':style.scale,opacity:style.opacity};
        motion?.cancel();
        motion=element.animate([from,{scale:'.96',opacity:0}],
          {id:'window-close',duration:167,easing:'cubic-bezier(.55,.55,0,1)'});
        surface.visibilityMotion=motion;
      }
      motion.onfinish=finish;
    }
    const compositionTargets=new Set();
    const sharedScenes=new Map();
    // Surface handles may be duplicated. Track the most recent frame by
    // server object, independent of when the visual tree is committed.
    const compositionFrames=new Map();
    const identity=[1,0,0,1,0,0];
    function appendMatrix(a,b) {
      return [
        a[0]*b[0]+a[2]*b[1],a[1]*b[0]+a[3]*b[1],
        a[0]*b[2]+a[2]*b[3],a[1]*b[2]+a[3]*b[3],
        a[0]*b[4]+a[2]*b[5]+a[4],a[1]*b[4]+a[3]*b[5]+a[5]
      ];
    }
    function rasterPoint(m,x,y) {
      return [m[0]*x+m[2]*y+m[4],m[1]*x+m[3]*y+m[5]];
    }
    function rasterQuad(m,left,top,right,bottom) {
      return [rasterPoint(m,left,top),rasterPoint(m,right,top),
              rasterPoint(m,right,bottom),rasterPoint(m,left,bottom)];
    }
    function rasterBounds(quad) {
      const [a,b,c,d]=quad;
      if (!quad.every(point=>point.every(Number.isFinite))) return null;
      return {left:Math.min(a[0],b[0],c[0],d[0]),top:Math.min(a[1],b[1],c[1],d[1]),
              right:Math.max(a[0],b[0],c[0],d[0]),bottom:Math.max(a[1],b[1],c[1],d[1])};
    }
    function roundedRaster(m,{left,top,right,bottom,radii}) {
      const arcs=[],corners=[];
      // Geometry is built in the clip's local coordinates before projection.
      const sides=[[-1,-1],[1,-1],[1,1],[-1,1]];
      const [a,b,c,d]=m;
      for (let i=0;i<4;++i) {
        const [sx,sy]=sides[i];
        const x=sx<0 ? left : right, y=sy<0 ? top : bottom;
        const [rx,ry]=radii[i];
        if (!(rx>0 && ry>0)) {
          const point=rasterPoint(m,x,y);
          corners.push([point,point]);
          continue;
        }
        const cx=x-sx*rx,cy=y-sy*ry;
        const xEdge=rasterPoint(m,x,cy),yEdge=rasterPoint(m,cx,y);
        corners.push(i%2 ? [yEdge,xEdge] : [xEdge,yEdge]);
        const [centerX,centerY]=rasterPoint(m,cx,cy);
        const ux=a*rx,uy=b*rx,vx=c*ry,vy=d*ry;
        const height=Math.hypot(uy,vy);
        if (height && Number.isFinite(height))
          arcs.push({x:centerX,y:centerY,ux,vx,nx:uy/height,ny:vy/height,height,sx,sy});
      }
      return {arcs,lines:corners.map((corner,i)=>[corner[1],corners[(i+1)%4][0]])};
    }
    function axisAligned(m) {
      return (!m[1] && !m[2]) || (!m[0] && !m[3]);
    }
    // Walk the last committed scenes, including matrix scopes that continue
    // through shared visual wrappers. Cyclic shares never enter the raster.
    function* rasterLayers(pid,visuals) {
      const scenes=sharedScenes.get(pid);
      const active=new Set();
      const stack=[{visuals,index:0,matrices:[identity],opacities:[{alpha:1,mode:0}],samplers:[0],borders:[1],share:0}];
      let remaining=16384; // bound expansion of nested and repeated shares
      while (stack.length && remaining>0) {
        const frame=stack.at(-1);
        if (frame.index===frame.visuals.length) {
          active.delete(frame.share);
          stack.pop();
          continue;
        }
        --remaining;
        const visual=frame.visuals[frame.index++];
        const matrix=frame.matrices.at(-1);
        if (visual.matrix) {
          frame.matrices.push(appendMatrix(matrix,visual.matrix));
          continue;
        }
        if (visual.endTransform) {
          frame.matrices.pop();
          continue;
        }
        if (visual.interpolation!==undefined) {
          frame.samplers.push(visual.interpolation);
          continue;
        }
        if (visual.endInterpolation) {
          frame.samplers.pop();
          continue;
        }
        if (visual.border!==undefined) {
          frame.borders.push(visual.border);
          continue;
        }
        if (visual.endBorder) {
          frame.borders.pop();
          continue;
        }
        const border=frame.borders.at(-1);
        const soft=border===0;
        const smoothing=frame.samplers.at(-1)===1;
        const opacity=frame.opacities.at(-1);
        if (visual.opacity!==undefined) {
          const mode=visual.opacityMode===2 ? opacity.mode : visual.opacityMode;
          const alpha=opacity.alpha*visual.opacity;
          // Only a layer resolves the effective opacity now, by blending its
          // subtree once. Multiply leaves alpha to be consumed by each leaf.
          const isolated=mode===0 && alpha!==1;
          frame.opacities.push({alpha:isolated ? 1 : alpha,mode,isolated});
          if (isolated) yield {groupOpacity:alpha};
          continue;
        }
        if (visual.endOpacity) {
          if (frame.opacities.pop().isolated) yield {endGroupOpacity:true};
          continue;
        }
        if (visual.clip) {
          const {left,top,right,bottom}=visual.clip;
          const quad=left<right && top<bottom ? rasterQuad(matrix,left,top,right,bottom) : null;
          const axis=axisAligned(matrix);
          const smoothEdge=quad && soft && (visual.clip.radii || !axis ||
            !quad.every(point=>point.every(Number.isInteger)));
          const rounded=quad && visual.clip.radii && !smoothEdge ? roundedRaster(matrix,visual.clip) : null;
          const softShape=smoothEdge ? {matrix,bounds:visual.clip} : null;
          yield {clip:true,quad,axis,rounded,softShape};
          continue;
        }
        if (visual.blur || visual.endBlur || visual.endClip) {
          yield visual;
          continue;
        }
        const positioned=visual.x || visual.y ? appendMatrix(matrix,[1,0,0,1,visual.x,visual.y]) : matrix;
        if (!visual.share) {
          const current=visual.surfaceKey && compositionFrames.get(pid)?.get(visual.surfaceKey);
          if (visual.surfaceKey && !current) continue;
          yield {hwnd:visual.hwnd,raster:visual.raster,snapshot:current?.snapshot ?? visual.snapshot,
            matrix:current ? appendMatrix(positioned,current.matrix) : positioned,alpha:opacity.alpha,smoothing,soft};
        } else {
          const children=scenes?.get(visual.share);
          if (!children || active.has(visual.share)) continue;
          active.add(visual.share);
          stack.push({visuals:children,index:0,matrices:[positioned],opacities:[opacity],samplers:[frame.samplers.at(-1)],borders:[border],share:visual.share});
        }
      }
    }
    function hasRaster(pid,planes,hwnd) {
      for (const plane of planes)
        for (const layer of rasterLayers(pid,plane)) if (layer.hwnd===hwnd) return true;
      return false;
    }
    let legacy9Binding;
    async function legacy9Transfer(data) {
      const {pid,tid,hwnd,resource,command}=data;
      const matches=surface=>!timingClosed && !!surface && surfaces.get(hwnd)===surface &&
        surface.pid===pid && surface.tid===tid;
      const remote=data.kind==='d3d9Surface' && options.runtimeD3D9;
      if (!remote && (!options.testD3D9Fixture || (command===14 && !options.testD3D9Index32Fixture) ||
          (command===15 && !options.testD3D9IndexStripFixture) ||
          (command===16 && !options.testD3D9ScissorFixture) ||
          (command===17 && !options.testD3D9ViewportFixture))) return 0xc00000bb;
      const transfer=options.testGraphicsTransfer;
      if (command===1) {
        const surface=surfaces.get(hwnd);
        if (legacy9Binding || !matches(surface) || !geometry(surface)) return 0xc000000d;
        const token=remote ? data.token : await transfer(data);
        if (!Number.isInteger(token) || token<1 || token>=0x40000000) return token;
        if (!matches(surface)) {
          if (!remote) await transfer({...data,command:6,resource:token});
          return 0xc0000008;
        }
        legacy9Binding={surface,pid,tid,hwnd,resource:token,width:data.width,height:data.height};
        if (remote) setFullscreen(surface,data);
        return token;
      }
      const binding=legacy9Binding;
      if (!binding || binding.resource!==resource || binding.hwnd!==hwnd ||
          binding.pid!==pid || binding.tid!==tid) return 0xc0000008;
      if (command===6) {
        const status=remote ? 0 : await transfer(data);
        if (!status && legacy9Binding===binding) {
          setFullscreen(binding.surface);
          legacy9Binding=undefined;
        }
        return status;
      }
      if (remote && command!==4 && command!==7) return 0xc000000d;
      if (command===10 || command===13) return transfer(data); // owner-scoped cleanup even after window retirement
      if (!matches(binding.surface)) return 0xc0000008;
      if (command===8 || command===11 || (command===14 && data.width)) {
        let committed=false;
        const status=await transfer({...data,commitLegacy9BufferUpload() {
          if (committed || legacy9Binding!==binding || !matches(binding.surface)) return false;
          return committed=true;
        }});
        return committed ? (command===8 ? data.vertexToken : data.indexToken) : status>0x7fffffff ? status : 0xc0000008;
      }
      if (command!==4 && command!==7) return transfer(data);
      if (remote && data.measure) return geometry(binding.surface) ?? 0xc000000d;
      const before=remote ? data.before : geometry(binding.surface);
      if (!before) return 0xc000000d;
      if (command===7) {
        let next=0;
        function commitLegacy9Reset(token) {
          if (next || !Number.isInteger(token) || token<=resource || token>=0x40000000 ||
              legacy9Binding!==binding || !matches(binding.surface) ||
              !sameGeometry(before,geometry(binding.surface))) return false;
          legacy9Binding={...binding,resource:token,width:data.width,height:data.height};
          if (remote) setFullscreen(binding.surface,data);
          next=token;
          return true;
        }
        if (remote) return commitLegacy9Reset(data.token) ? next : 0xc000000d;
        const status=await transfer({...data,commitLegacy9Reset});
        // The provider switches its GPU texture synchronously with this
        // callback. Failure to retire the old texture cannot undo the switch.
        if (next) return next;
        return status>0x7fffffff ? status : 0xc000000d;
      }
      let published=false;
      function publishLegacy9(bitmap) {
        if (published || legacy9Binding!==binding || !matches(binding.surface) ||
            !sameGeometry(before,geometry(binding.surface)) || bitmap.width!==binding.width ||
            bitmap.height!==binding.height) return false;
        const {width,height}=before;
        const ctx=writableRaster(binding.surface).getContext('2d');
        ctx.save();
        try {
          ctx.setTransform(1,0,0,1,0,0);
          ctx.globalCompositeOperation='copy';
          ctx.imageSmoothingEnabled=width!==bitmap.width || height!==bitmap.height;
          ctx.imageSmoothingQuality='low';
          ctx.drawImage(bitmap,0,0,width,height);
        } finally { ctx.restore(); }
        repaintSource(hwnd);
        return published=true;
      }
      if (remote) return publishLegacy9(data.bitmap) ? 0 : 0xc000000d;
      const status=await transfer({...data,publishLegacy9});
      return !status && !published ? 0xc000000d : status;
    }
    const dxgiWindows=new Map();
    let vulkan;
    async function vulkanTransfer(data) {
      if (!options.runtimeVulkan || timingClosed) return 0;
      const {pid,tid,hwnd}=data;
      const surface=hwnd && surfaces.get(hwnd);
      if (hwnd && (!surface || surface.pid!==pid || surface.tid!==tid || surface.child)) return 0;
      if (!vulkan && data.command!==1) return 0;
      vulkan??=import(/* @vite-ignore */ new URL('vulkan.js',base).href).then(m=>m.createVulkanRuntime(
        ({pid,tid,hwnd,surface},bitmap)=>{
          if (timingClosed || !surface || surfaces.get(hwnd)!==surface ||
              surface.pid!==pid || surface.tid!==tid) return false;
          const size=geometry(surface);
          if (!size) return false;
          const ctx=writableRaster(surface).getContext('2d');
          ctx.save();
          try {
            ctx.setTransform(1,0,0,1,0,0);
            ctx.globalCompositeOperation='copy';
            ctx.drawImage(bitmap,0,0,size.width,size.height);
          } finally { ctx.restore(); }
          repaintSource(hwnd);
          return true;
        }));
      const runtime=await vulkan;
      return timingClosed ? 0 : runtime.request({...data,surface});
    }

    // Borderless DXGI games use a *windowed* swap chain on a WS_POPUP
    // spanning the monitor. Keep its aspect ratio while the guest handles a
    // display change. An explicit move, resize or style change can exit it.
    function syncDxgiFullscreen(surface) {
      const binding=dxgiWindows.get(surface.hwnd);
      if (!options.runtimeD3D11 || binding?.surface!==surface) return;
      const {element,canvas,style}=surface;
      const {width,height}=canvas;
      const borderless=!surface.applicationFrame && !surface.dialog && !surface.child &&
        (style&0x80000000) && !(style&0xc40000);
      const atOrigin=element.style.left==='0px' && element.style.top==='0px';
      if (borderless && atOrigin && width===monitor.clientWidth && height===monitor.clientHeight) {
        binding.borderless={width,height};
        setFullscreen(surface,{width,height,fullscreen:true});
      } else if (binding.borderless && (!borderless || !atOrigin ||
                 width!==binding.borderless.width || height!==binding.borderless.height)) {
        binding.borderless=undefined;
        setFullscreen(surface);
      }
    }
    async function dxgiWindowTransfer(data) {
      if (!options.testDxgiHwndFixture || typeof options.testGraphicsTransfer!=='function')
        return 0xc00000bb;
      const {pid,ownerPid=pid,tid,hwnd,resource,command,bind,previous}=data;
      const surface=surfaces.get(hwnd);
      const binding=dxgiWindows.get(hwnd);
      const live=target=>!timingClosed && !!target && surfaces.get(hwnd)===target &&
        (options.runtimeD3D11 || (!target.child && ownerPid===pid)) && target.pid===ownerPid && target.tid===tid;
      const matches=(binding,id=resource)=>binding?.pid===pid && binding.ownerPid===ownerPid && binding.tid===tid &&
        binding.hwnd===hwnd && binding.resource===id;
      if (command===21) {
        if (bind===0) {
          if (binding && !matches(binding)) return 0xc0000008;
          if (binding?.borderless) setFullscreen(binding.surface);
          dxgiWindows.delete(hwnd);
          return 0;
        }
        if (bind===2 && options.runtimeD3D11) {
          if (!previous || previous===resource || !matches(binding,previous) ||
              binding.surface!==surface) return 0xc0000008;
        } else if (bind!==1 || binding || (!options.runtimeD3D11 && dxgiWindows.size)) return 0xc000000d;
        if (!live(surface) || !surface.canvas.width || !surface.canvas.height) return 0xc000000d;
        dxgiWindows.set(hwnd,{pid,ownerPid,tid,hwnd,resource,surface,borderless:binding?.borderless});
        syncDxgiFullscreen(surface);
        return 0;
      }
      if (command!==5 || !matches(binding) || !live(binding.surface)) return 0xc0000008;
      const available=()=>live(binding.surface) && binding.surface.canvas.width && binding.surface.canvas.height &&
        !binding.surface.element.hidden && (options.runtimeD3D11 || !binding.surface.element.inert);
      if (!available()) return 0x087a0001; // DXGI_STATUS_OCCLUDED
      if (bind) {
        if (!options.runtimeD3D11 || !Number.isInteger(bind) || bind<1 || bind>4) return 0xc000000d;
        // Hidden tabs can suspend animation frames. Bound the wait and recheck
        // the HWND before publishing, including after the last interval.
        await new Promise(resolve=>{
          let remaining=bind, frame=requestAnimationFrame(tick);
          const timeout=setTimeout(()=>{cancelAnimationFrame(frame);resolve();},100*bind);
          function tick() {
            if (--remaining && dxgiWindows.get(hwnd)===binding && available()) frame=requestAnimationFrame(tick);
            else {clearTimeout(timeout);resolve();}
          }
        });
        if (dxgiWindows.get(hwnd)!==binding || !live(binding.surface)) return 0xc0000008;
        if (!available()) return 0x087a0001;
      }
      let published=false;
      const status=await options.testGraphicsTransfer({pid,command,resource,publishDxgiWindow(bitmap) {
        if (published || dxgiWindows.get(hwnd)!==binding || !available() || !(bitmap instanceof ImageBitmap)) return false;
        const {width,height}=binding.surface.canvas;
        const ctx=writableRaster(binding.surface).getContext('2d');
        ctx.save();
        try {
          ctx.setTransform(1,0,0,1,0,0);
          ctx.globalCompositeOperation='copy';
          ctx.imageSmoothingEnabled=width!==bitmap.width || height!==bitmap.height;
          ctx.drawImage(bitmap,0,0,width,height);
        } finally { ctx.restore(); }
        repaintSource(hwnd);
        return published=true;
      }});
      return !status && !published ? 0xc0000008 : status;
    }
    function geometry(surface) {
      const {width,height}=surface.canvas;
      return width>0 && height>0 && width<=4096 && height<=4096 ?
        {width,height,epoch:surface.legacy9GeometryEpoch??0} : null;
    }
    function sameGeometry(previous,current) {
      return current && previous.width===current.width && previous.height===current.height && previous.epoch===current.epoch;
    }
    // GDI paints the extended frame with a black brush. Our display DC
    // supplies opaque RGBA, so recover glass only inside the DWM margins.
    // Keep the unmodified frame for changes to the margins between paints.
    function putDisplayFrame(surface,frame,overlay=false) {
      const canvas=writableRaster(surface);
      const ctx=canvas.getContext('2d');
      // Foreign common DCs start empty. Merge
      // only touched pixels here, before glass margins are applied. Never
      // send a snapshot of the owner's canvas back to the drawing process.
      if (overlay) {
        const pixels=new Uint32Array(frame.data.buffer,frame.data.byteOffset,frame.data.length/4);
        let previous;
        for (let i=0;i<pixels.length;i++) {
          const value=pixels[i], a=value>>>24;
          if (a===255) continue;
          if (value===0x00ffffff) { // explicit transparent black from overlay_pixel
            pixels[i]=surface.popupGlass ? 0 : 0xff000000;
            continue;
          }
          if (a) {
            if (surface.popupGlass) {
              // GDI copied premultiplied channels. ImageData is straight RGBA.
              const offset=i*4;
              for (let j=offset;j<offset+3;j++) frame.data[j]=frame.data[j]*255/a;
            } else pixels[i]=value|0xff000000;
            continue;
          }
          if (!previous) {
            const old=surface.glassFrame ?? ctx.getImageData(0,0,frame.width,frame.height);
            previous=new Uint32Array(old.data.buffer,old.data.byteOffset,old.data.length/4);
          }
          pixels[i]=previous[i];
        }
      }
      surface.glassFrame=null;
      if (!surface.margins) {
        ctx.putImageData(frame,0,0);
        return;
      }
      surface.glassFrame=frame;
      if (surface.popupGlass) {
        ctx.putImageData(frame,0,0);
        return;
      }
      const {width,height}=frame;
      const pixels=frame.data.slice();
      const [left,right,top,bottom]=surface.margins;
      const sheet=surface.margins.some(n=>n<0);
      for (let y=0;y<height;y++) {
        const middle=!sheet && y>=top && y<height-bottom;
        for (let x=0;x<width;x++) {
          if (middle && x>=left && x<width-right) {
            x=width-right-1;
            continue;
          }
          const i=(y*width+x)*4;
          if (!(pixels[i]|pixels[i+1]|pixels[i+2])) pixels[i+3]=0;
        }
      }
      ctx.putImageData(new ImageData(pixels,width,height),0,0);
    }
    function writableRaster(surface) {
      surface.baseRevision=undefined;
      return rasterCanvas(surface);
    }
    function rasterCanvas(surface) { return surface.baseRaster ?? surface.canvas; }
    function unionRaster(a,b,pad=0) {
      const box={left:b.left-pad,top:b.top-pad,right:b.right+pad,bottom:b.bottom+pad};
      if (!a) return box;
      return {left:Math.min(a.left,box.left),top:Math.min(a.top,box.top),
              right:Math.max(a.right,box.right),bottom:Math.max(a.bottom,box.bottom)};
    }
    function intersectRaster(a,b) {
      const box={left:Math.max(a.left,b.left),top:Math.max(a.top,b.top),
                 right:Math.min(a.right,b.right),bottom:Math.min(a.bottom,b.bottom)};
      return box.left<box.right && box.top<box.bottom ? box : null;
    }
    function rasterElement(pid,hwnd) {
      const surface=surfaces.get(hwnd);
      if (surface?.pid!==pid || surface.element.hidden || surface.element.inert) return null;
      // An HWND wrapper samples only the direct raster, not that window's
      // composition graph, even when a target wraps its own HWND.
      const canvas=rasterCanvas(surface);
      return canvas.width && canvas.height ? canvas : null;
    }
    const textureCanvases=new WeakMap();
    function rasterTexture(snapshot) {
      if (textureCanvases.has(snapshot)) return textureCanvases.get(snapshot);
      const {width,height,opaque,bgra}=snapshot;
      const [sw,sh]=snapshot.mask?.extent.map(Math.ceil) ?? [width,height];
      const image=new OffscreenCanvas(sw,sh);
      const ctx=image.getContext('2d');
      if (!ctx) return null;
      if (snapshot.path) {
        const {path,matrix,color}=snapshot;
        function buildPath(path,matrix) {
          const points=new Float32Array(path.buffer,path.byteOffset,path.length);
          ctx.setTransform(...matrix);
          ctx.beginPath();
          // DComp path records have two header words followed by point pairs.
          for (let i=0;i<path.length;) {
            // Bit 15 marks segment flags. It does not change the fill geometry.
            const op=path[i]&0x7fff, count=op===1 ? 0 : op===5 ? 6 : 2;
            i+=2;
            if (i+count>path.length) return null;
            for (let j=0;j<count;j++) if (!Number.isFinite(points[i+j])) return null;
            if (op===0) ctx.moveTo(points[i],points[i+1]);
            else if (op===1) { if (path[i-2]&0x10000) ctx.closePath(); }
            else if (op===2) ctx.lineTo(points[i],points[i+1]);
            else if (op===5) ctx.bezierCurveTo(...points.subarray(i,i+6));
            else return null;
            i+=count;
          }
          return true;
        }
        if (snapshot.mask) {
          if (!buildPath(snapshot.mask.path,snapshot.mask.matrix)) return null;
          ctx.clip('evenodd');
          if (snapshot.mask.sigma) ctx.filter=`blur(${snapshot.mask.sigma}px)`;
        }
        const [r,g,b,a]=color;
        ctx.fillStyle=`rgba(${r*255},${g*255},${b*255},${a})`;
        if (!buildPath(path,matrix)) return null;
        ctx.fill();
        if (snapshot.mask) {
          const canvas=new OffscreenCanvas(width,height), out=canvas.getContext('2d');
          const [l,t,r,b]=snapshot.mask.insets;
          const sx=[0,l,sw-r,sw],sy=[0,t,sh-b,sh];
          const dx=[0,l,width-r,width],dy=[0,t,height-b,height];
          for (let j=0;j<3;j++) for (let i=0;i<3;i++) {
            const w=sx[i+1]-sx[i],h=sy[j+1]-sy[j],dw=dx[i+1]-dx[i],dh=dy[j+1]-dy[j];
            if (w>0 && h>0 && dw>0 && dh>0) out.drawImage(image,sx[i],sy[j],w,h,dx[i],dy[j],dw,dh);
          }
          textureCanvases.set(snapshot,canvas);
          return canvas;
        }
        textureCanvases.set(snapshot,image);
        return image;
      }
      if (snapshot.coverage) {
        const {sw,sh,insets,color:[r,g,b,a],coverage}=snapshot;
        const axis=(i,n,size,l,h)=>i<l ? i : i>=n-h ? size-(n-i) :
          l+Math.floor((i-l)*(size-l-h)/(n-l-h));
        const pixels=ctx.createImageData(width,height);
        for (let y=0;y<height;y++) {
          const row=sw*axis(y,height,sh,insets[1],insets[3]);
          for (let x=0;x<width;x++) {
            const i=(y*width+x)*4;
            pixels.data[i]=r*255;
            pixels.data[i+1]=g*255;
            pixels.data[i+2]=b*255;
            pixels.data[i+3]=a*coverage[row+axis(x,width,sw,insets[0],insets[2])];
          }
        }
        ctx.putImageData(pixels,0,0);
        textureCanvases.set(snapshot,image);
        return image;
      }
      const pixels=new Uint8ClampedArray(bgra.length);
      for (let i=0;i<bgra.length;i+=4) {
        const a=opaque ? 255 : bgra[i+3];
        if (!a) continue;
        const unpremultiply=value=>255*value/a;
        pixels[i]=unpremultiply(bgra[i+2]);
        pixels[i+1]=unpremultiply(bgra[i+1]);
        pixels[i+2]=unpremultiply(bgra[i]);
        pixels[i+3]=a;
      }
      ctx.putImageData(new ImageData(pixels,width,height),0,0);
      textureCanvases.set(snapshot,image);
      return image;
    }
    function softShapePath(ctx,shape,left,top) {
      const {matrix:[a,b,c,d,e,f],bounds:q}=shape;
      const {left:x,top:y,right,bottom}=q;
      ctx.beginPath();
      ctx.setTransform(a,b,c,d,e-left,f-top);
      if (!q.radii) ctx.rect(x,y,right-x,bottom-y);
      else {
        const [[tlx,tly],[trx,try_],[brx,bry],[blx,bly]]=q.radii.map(([rx,ry])=>rx>0&&ry>0 ? [rx,ry] : [0,0]);
        const quarter=Math.PI/2;
        ctx.moveTo(x+tlx,y);
        ctx.lineTo(right-trx,y);
        if (trx) ctx.ellipse(right-trx,y+try_,trx,try_,0,-quarter,0);
        ctx.lineTo(right,bottom-bry);
        if (brx) ctx.ellipse(right-brx,bottom-bry,brx,bry,0,0,quarter);
        ctx.lineTo(x+blx,bottom);
        if (blx) ctx.ellipse(x+blx,bottom-bly,blx,bly,0,quarter,2*quarter);
        ctx.lineTo(x,y+tly);
        if (tlx) ctx.ellipse(x+tlx,y+tly,tlx,tly,0,2*quarter,3*quarter);
        ctx.closePath();
      }
      ctx.resetTransform();
    }
    function applySoftMask(ctx,shape,left,top) {
      ctx.save();
      softShapePath(ctx,shape,left,top);
      // Canvas clip() rasterizes into a binary mask on the Chromium backend;
      // a destination-in fill supplies actual partial geometric coverage.
      ctx.globalCompositeOperation='destination-in';
      ctx.fillStyle='#fff';
      ctx.fill();
      ctx.restore();
    }
    function paddedRaster(image,px,py,cache) {
      const known=cache.images.get(image);
      if (known && known.x>=px && known.y>=py) return known;
      const {width:w,height:h}=image;
      const width=w+2*px,height=h+2*py;
      if (width>8192 || height>8192 || cache.pixels+width*height>16*1024*1024) return null;
      const canvas=new OffscreenCanvas(width,height);
      const ctx=canvas.getContext('2d');
      if (!ctx) return null;
      ctx.imageSmoothingEnabled=false;
      ctx.drawImage(image,px,py);
      // Extrude the outer texels so Canvas doesn't apply a *second* edge
      // coverage/transparent sample before our explicit hard/soft mask.
      ctx.drawImage(image,0,0,1,h,0,py,px,h);
      ctx.drawImage(image,w-1,0,1,h,px+w,py,px,h);
      ctx.drawImage(image,0,0,w,1,px,0,w,py);
      ctx.drawImage(image,0,h-1,w,1,px,py+h,w,py);
      ctx.drawImage(image,0,0,1,1,0,0,px,py);
      ctx.drawImage(image,w-1,0,1,1,px+w,0,px,py);
      ctx.drawImage(image,0,h-1,1,1,0,py+h,px,py);
      ctx.drawImage(image,w-1,h-1,1,1,px+w,py+h,px,py);
      const padded={canvas,x:px,y:py};
      cache.images.set(image,padded);
      cache.canvases.push(canvas);
      cache.pixels+=width*height;
      return padded;
    }
    function drawRaster(ctx,node,cache,left=0,top=0,frames) {
      let {image,matrix}=node;
      const [a,b,c,d,e,f]=matrix;
      if (node.alpha===0) return;
      const x=e-left,y=f-top;
      const aligned=a===1 && b===0 && c===0 && d===1 && Number.isInteger(x) && Number.isInteger(y);
      if (aligned && node.effect && options.renderCompositionEffect) {
        cache.backplate??=cache.target instanceof HTMLCanvasElement
          ? getComputedStyle(cache.target).getPropertyValue('--dwm-client-backplate').trim() : '';
        // An isolated clip starts transparent. Backdrop effects must still
        // sample content painted beneath that clip in earlier frames.
        let backdrop=ctx.canvas;
        if (frames && ctx.canvas!==cache.target && node.effect.inputs.some(input=>input.backdrop)) {
          const canvas=new OffscreenCanvas(ctx.canvas.width,ctx.canvas.height);
          const background=canvas.getContext('2d');
          if (background) {
            let previous;
            for (const frame of frames) {
              if (frame.ctx===previous) continue;
              background.drawImage(frame.ctx.canvas,frame.left-left,frame.top-top);
              previous=frame.ctx;
            }
            backdrop=canvas;
          }
        }
        const painted=options.renderCompositionEffect(node.effect,backdrop,image,x,y,cache.backplate,
          rasterTexture,(source,size)=>paddedRaster(source,size,size,cache));
        if (painted) {
          cache.canvases.push(painted);
          image=painted;
        }
      }
      if (node.alpha===1 && aligned) {
        ctx.drawImage(image,x,y);
        return;
      }
      const quad=rasterQuad(matrix,0,0,image.width,image.height);
      const box=rasterBounds(quad);
      const viewport={left,top,right:left+ctx.canvas.width,bottom:top+ctx.canvas.height};
      if (!box || !intersectRaster(viewport,box)) return;
      const axis=axisAligned(matrix);
      const pixelEdges=axis && [box.left,box.top,box.right,box.bottom].every(Number.isInteger);
      ctx.save();
      let painted=image, px=0,py=0;
      if (!pixelEdges) {
        const det=Math.abs(a*d-b*c);
        if (!det) { ctx.restore(); return; }
        const padX=Math.ceil(1+(Math.abs(d)+Math.abs(c))/det);
        const padY=Math.ceil(1+(Math.abs(b)+Math.abs(a))/det);
        const padded=paddedRaster(image,padX,padY,cache);
        if (padded) { painted=padded.canvas; px=padded.x; py=padded.y; }
        if (node.soft) {
          const shape={matrix,bounds:{left:0,top:0,right:image.width,bottom:image.height}};
          const visible=intersectRaster(viewport,{left:Math.floor(box.left),top:Math.floor(box.top),
                                                right:Math.ceil(box.right),bottom:Math.ceil(box.bottom)});
          const width=visible.right-visible.left,height=visible.bottom-visible.top;
          if (width*height<=16*1024*1024) {
            const canvas=new OffscreenCanvas(width,height), tmp=canvas.getContext('2d');
            if (tmp) {
              tmp.imageSmoothingEnabled=node.smoothing;
              tmp.imageSmoothingQuality='low';
              tmp.setTransform(a,b,c,d,e-visible.left,f-visible.top);
              tmp.drawImage(painted,-px,-py);
              applySoftMask(tmp,shape,visible.left,visible.top);
              ctx.globalAlpha=node.alpha;
              ctx.drawImage(canvas,visible.left-left,visible.top-top);
              ctx.restore();
              canvas.width=0;
              return;
            }
          }
          // Preserve containment even if the antialiased scratch mask is too big.
          softShapePath(ctx,shape,left,top);
          ctx.clip();
        } else {
          const snap=v=>Math.ceil(v-.5);
          const visible=intersectRaster(viewport,{left:snap(box.left),top:snap(box.top),
                                                 right:snap(box.right),bottom:snap(box.bottom)});
          if (!visible) { ctx.restore(); return; }
          clipRaster(ctx,visible,axis ? null : quad,null,left,top);
        }
      }
      ctx.globalAlpha=node.alpha;
      ctx.imageSmoothingEnabled=node.smoothing;
      ctx.imageSmoothingQuality='low';
      ctx.setTransform(a,b,c,d,x,y);
      ctx.drawImage(painted,-px,-py);
      ctx.restore();
    }

    function clipRaster(ctx,visible,quad,rounded,left,top) {
      ctx.beginPath();
      if (!quad && !rounded) ctx.rect(visible.left-left,visible.top-top,visible.right-visible.left,visible.bottom-visible.top);
      else {
        // Default DComp borders are aliased. Intersect each pixel-center
        // scanline with segments and projected ellipse quadrants, then add a
        // single integer span rather than an antialiased polygon mask.
        const lines=rounded?.lines ?? quad.map((point,i)=>[point,quad[(i+1)%4]]);
        const arcs=rounded?.arcs ?? [];
        for (let y=Math.ceil(visible.top);y<visible.bottom;++y) {
          const center=y+.5;
          let a=Infinity,b=-Infinity;
          for (const [[x0,y0],[x1,y1]] of lines) {
            if (center<Math.min(y0,y1) || center>=Math.max(y0,y1)) continue;
            const x=x0+(x1-x0)*((center-y0)/(y1-y0));
            a=Math.min(a,x); b=Math.max(b,x);
          }
          for (const arc of arcs) {
            // Project the unit-circle intersections onto screen x.
            const t=(center-arc.y)/arc.height;
            if (t < -1 || t > 1) continue;
            const perpendicular=Math.sqrt(Math.max(0,1-t*t));
            for (let sign=-1;sign<=1;sign+=2) {
              const u=t*arc.nx-sign*perpendicular*arc.ny;
              const v=t*arc.ny+sign*perpendicular*arc.nx;
              if (u*arc.sx < -1e-12 || v*arc.sy < -1e-12) continue;
              const x=arc.x+arc.ux*u+arc.vx*v;
              a=Math.min(a,x); b=Math.max(b,x);
            }
          }
          a=Math.max(visible.left,Math.ceil(a-.5));
          b=Math.min(visible.right,Math.ceil(b-.5));
          if (a<b) ctx.rect(a-left,y-top,b-a,1);
        }
      }
      ctx.clip();
    }
    function drawCompositionPlane(destination,pid,plane) {
      const stack=[];
      const nodes=[];
      const padding={target:destination.canvas,images:new WeakMap(),canvases:[],pixels:0};
      const releasePadding=()=>{for (const canvas of padding.canvases) canvas.width=0;};
      function finishGroup() {
        const node=stack.pop();
        if (!node?.bounds || node.clip===null || node.opacity===0) return;
        const bounds=node.clip ? intersectRaster(node.clip,node.bounds) : node.bounds;
        if (!bounds) return; // An empty clip never draws, even if it owns a subtree.
        node.bounds=bounds;
        const parent=stack.at(-1);
        if (parent) parent.bounds=unionRaster(parent.bounds,bounds,node.pad);
        (parent?.nodes ?? nodes).push(node);
      }
      for (const layer of rasterLayers(pid,plane)) {
        if (layer.blur) {
          stack.push({blur:layer.blur,pad:Math.ceil(layer.blur*3),bounds:null,nodes:[]});
        } else if (layer.groupOpacity!==undefined) {
          stack.push({opacity:layer.groupOpacity,pad:0,bounds:null,nodes:[]});
        } else if (layer.clip) {
          const box=layer.quad && rasterBounds(layer.quad);
          const snap=v=>Math.ceil(v-.5);
          const lower=layer.softShape ? Math.floor : snap, upper=layer.softShape ? Math.ceil : snap;
          const clip=box && {left:lower(box.left),top:lower(box.top),right:upper(box.right),bottom:upper(box.bottom)};
          stack.push({clip,quad:layer.axis ? null : layer.quad,rounded:layer.rounded,
                      softShape:layer.softShape,pad:0,bounds:null,nodes:[]});
        } else if (layer.endBlur || layer.endClip || layer.endGroupOpacity) {
          finishGroup();
        } else {
          const image=layer.snapshot ? options.testGraphicsSnapshots?.bitmap(layer.snapshot)
            : layer.raster ? rasterTexture(layer.raster) : rasterElement(pid,layer.hwnd);
          if (!image) continue;
          const {matrix}=layer;
          if (!matrix.every(Number.isFinite)) continue;
          const node={image,matrix,effect:layer.raster?.effect,alpha:layer.alpha,smoothing:layer.smoothing,soft:layer.soft};
          const parent=stack.at(-1);
          if (parent) {
            const bounds=rasterBounds(rasterQuad(matrix,0,0,image.width,image.height));
            if (!bounds || bounds.left>=bounds.right || bounds.top>=bounds.bottom) continue;
            parent.bounds=unionRaster(parent.bounds,bounds);
            parent.nodes.push(node);
          } else if (!nodes.length) drawRaster(destination,node,padding);
          else nodes.push(node);
        }
      }
      while (stack.length) finishGroup();
      if (!nodes.length) { releasePadding(); return; }

      // Each filtered subtree is composited once, onto a minimal temporary
      // bitmap. Keep the 3-sigma source skirt beyond the viewport so a
      // visual just offscreen can still blur into visible pixels.
      const frames=[{ctx:destination,nodes,index:0,left:0,top:0,
                     visible:{left:0,top:0,right:destination.canvas.width,bottom:destination.canvas.height}}];
      let allocated=0;
      while (frames.length) {
        const frame=frames.at(-1);
        if (frame.index===frame.nodes.length) {
          frames.pop();
          if (frame.offscreen) {
            const parent=frames.at(-1);
            parent.ctx.save();
            if (frame.softShape) applySoftMask(frame.ctx,frame.softShape,frame.left,frame.top);
            if (frame.blur) parent.ctx.filter='blur('+frame.blur+'px)';
            if (frame.opacity!==undefined) parent.ctx.globalAlpha=frame.opacity;
            parent.ctx.drawImage(frame.ctx.canvas,frame.left-parent.left,frame.top-parent.top);
            parent.ctx.restore();
            allocated-=frame.ctx.canvas.width*frame.ctx.canvas.height;
            frame.ctx.canvas.width=0;
          } else if (frame.clip) frame.ctx.restore();
          continue;
        }
        const node=frame.nodes[frame.index++];
        if (node.image) {
          drawRaster(frame.ctx,node,padding,frame.left,frame.top,frames);
          continue;
        }
        if (node.clip && !node.softShape) {
          const visible=intersectRaster(frame.visible,node.clip);
          if (!visible) continue;
          const {ctx,left,top}=frame;
          ctx.save();
          clipRaster(ctx,visible,node.quad,node.rounded,left,top);
          frames.push({ctx,left,top,visible,clip:true,nodes:node.nodes,index:0});
          continue;
        }
        const {pad,bounds}=node;
        const left=Math.floor(Math.max(bounds.left,frame.visible.left-pad));
        const top=Math.floor(Math.max(bounds.top,frame.visible.top-pad));
        const right=Math.ceil(Math.min(bounds.right,frame.visible.right+pad));
        const bottom=Math.ceil(Math.min(bounds.bottom,frame.visible.bottom+pad));
        const width=right-left,height=bottom-top;
        if (width<=0 || height<=0) continue;
        const canvas=allocated+width*height<=32*1024*1024 ? new OffscreenCanvas(width,height) : null;
        const ctx=canvas?.getContext('2d');
        if (!ctx) {
          if (node.softShape) {
            // Under scratch pressure preserve the visible subtree with a
            // binary clip instead of dropping the content.
            const {ctx}=frame;
            ctx.save();
            softShapePath(ctx,node.softShape,frame.left,frame.top);
            ctx.clip();
            frames.push({ctx,left:frame.left,top:frame.top,visible:{left,top,right,bottom},
                         clip:true,nodes:node.nodes,index:0});
          }
          continue;
        }
        allocated+=width*height;
        frames.push({ctx,left,top,visible:{left,top,right,bottom},offscreen:true,
                     blur:node.blur,opacity:node.opacity,softShape:node.softShape,nodes:node.nodes,index:0});
      }
      releasePadding();
    }
    compositionGpu=options.createCompositionGpu?.(()=>{
      for (const surface of compositionTargets) repaint(surface);
    },undefined,options.d3d11?.gpu);
    function* compositionLayers(surface) {
      for (const plane of surface.composition) yield* rasterLayers(surface.pid,plane);
    }
    function repaint(surface) {
      if (surface.baseRaster && surface.canvas.width && surface.canvas.height) {
        const {canvas,baseRaster,composition}=surface;
        const ctx=canvas.getContext('2d');
        const painted=composition.some(plane=>plane.length) &&
          compositionGpu?.paint(ctx,baseRaster,compositionLayers(surface),layer=>
            layer.snapshot ? (options.testGraphicsSnapshots?.source?.(layer.snapshot) ?? options.testGraphicsSnapshots?.bitmap(layer.snapshot))
            : layer.raster ? rasterTexture(layer.raster) : rasterElement(surface.pid,layer.hwnd),surface.baseRevision??={});
        if (!painted) {
          ctx.clearRect(0,0,canvas.width,canvas.height);
          ctx.drawImage(baseRaster,0,0);
          for (const plane of composition) drawCompositionPlane(ctx,surface.pid,plane);
        }
      }
      for (const callback of surface.paintListeners) callback();
    }
    function repaintSource(hwnd, includeSource=true) {
      const source=includeSource ? surfaces.get(hwnd) : undefined;
      if (source) repaint(source);
      for (const target of compositionTargets) {
        if (target!==source && hasRaster(target.pid,target.composition,hwnd))
          repaint(target);
      }
    }
    function collectGraphicsSnapshots() {
      const registry=options.testGraphicsSnapshots;
      if (!registry) return;
      const ids=new Set();
      const collect=visuals=>{ for (const {snapshot} of visuals) if (snapshot) ids.add(snapshot); };
      for (const surface of compositionTargets)
        for (const plane of surface.composition ?? []) collect(plane);
      for (const scenes of sharedScenes.values())
        for (const tree of scenes.values()) collect(tree);
      for (const frames of compositionFrames.values())
        for (const {snapshot} of frames.values()) ids.add(snapshot);
      registry.commitReferences(ids);
    }
    function commitComposition(pid,layers,frameKey=0) {
      const touched=new Set();
      let changedScene=false;
      for (const {hwnd,plane,share,visuals} of layers) {
        if (share) {
          let scenes=sharedScenes.get(pid);
          if (visuals.length) {
            if (!scenes) sharedScenes.set(pid,scenes=new Map());
            scenes.set(share,visuals);
            changedScene=true;
          } else if (scenes?.delete(share)) {
            changedScene=true;
            if (!scenes.size) sharedScenes.delete(pid);
          }
          continue;
        }
        const surface=surfaces.get(hwnd);
        if (surface?.pid!==pid) continue;
        const {canvas}=surface;
        if (!surface.composition) surface.composition=[[],[]];
        surface.composition[plane-1]=visuals;
        if (!surface.baseRaster && visuals.length) {
          compositionTargets.add(surface);
          surface.baseRevision=undefined;
          surface.baseRaster=new OffscreenCanvas(canvas.width,canvas.height);
          if (canvas.width && canvas.height) surface.baseRaster.getContext('2d').drawImage(canvas,0,0);
        }
        touched.add(surface);
      }
      if (changedScene || frameKey) {
        for (const surface of compositionTargets)
          if (surface.pid===pid && surface.composition.some(plane=>plane.some(visual=>
            visual.share || (frameKey && visual.surfaceKey===frameKey))))
            touched.add(surface);
      }
      for (const surface of touched) {
        repaint(surface);
        if (!surface.composition.some(plane=>plane.length)) {
          compositionTargets.delete(surface);
          surface.baseRaster=null;
          surface.composition=null;
        }
      }
      collectGraphicsSnapshots();
    }
    // A normal child DC without WS_CLIPSIBLINGS can paint into the
    // rectangle of an overlapping sibling above it. The browser keeps a
    // separate canvas per HWND, so retain the covered window's own pixels
    // until its next paint, or until the painter moves or disappears.
    // Leave the DOM in the server's Z order for WindowFromPoint and input.
    function redrawSibling(target) {
      const {canvas,overdraw}=target;
      const ctx=canvas.getContext('2d');
      ctx.clearRect(0,0,canvas.width,canvas.height);
      ctx.drawImage(overdraw.original,0,0);
      for (const [source,{x,y}] of overdraw.sources)
        ctx.drawImage(source.overdraw?.original ?? source.canvas,x,y);
      if (!overdraw.sources.size) target.overdraw=undefined;
    }
    function restoreChild(surface) {
      if (!surface.overdraw) return;
      for (const source of surface.overdraw.sources.keys()) source.paintedSiblings.delete(surface);
      surface.overdraw.sources.clear();
      redrawSibling(surface);
    }
    function detachChildPaint(surface) {
      restoreChild(surface);
      if (!surface.paintedSiblings) return;
      for (const target of surface.paintedSiblings) {
        target.overdraw.sources.delete(surface);
        redrawSibling(target);
      }
      surface.paintedSiblings.clear();
    }
    function paintUnclippedChild(surface) {
      const {element,canvas}=surface;
      if (!surface.child || !surface.parent || element.hidden || surface.baseRaster ||
          !(surface.style&0x40000000) || (surface.style&0x04000000) || (surface.exStyle&0x80000)) return;
      for (let next=element.nextElementSibling;next;next=next.nextElementSibling) {
        const target=surfaces.get(Number(next.dataset.hwnd));
        if (next.hidden || !target?.child || target.parent!==surface.parent ||
            target.baseRaster || (target.exStyle&0x80000)) continue;
        const x=parseInt(element.style.left)-parseInt(next.style.left);
        const y=parseInt(element.style.top)-parseInt(next.style.top);
        const {width,height}=target.canvas;
        if (!width || !height || x>=width || y>=height || x+canvas.width<=0 || y+canvas.height<=0) continue;
        if (!target.overdraw) {
          const original=new OffscreenCanvas(width,height);
          original.getContext('2d').drawImage(target.canvas,0,0);
          target.overdraw={original,sources:new Map()};
        }
        // Map order matters when multiple unclipped siblings overlap.
        target.overdraw.sources.delete(surface);
        target.overdraw.sources.set(surface,{x,y});
        (surface.paintedSiblings??=new Set()).add(target);
        redrawSibling(target);
      }
    }
    function ensureChildLayer(surface,fixture=false) {
      if (!surface.childLayer) {
        surface.childLayer=document.createElement('div');
        surface.childLayer.className=fixture ? 'execute-visible-child-clip-fixture' : 'execute-child-clip';
        Object.assign(surface.childLayer.style,{position:'absolute',inset:'0',overflow:'hidden',pointerEvents:'none'});
        surface.element.append(surface.childLayer);
      }
      return surface.childLayer;
    }
    function setSurfaceAlpha(surface,alpha) {
      const {element}=surface, previous=surface.alpha;
      surface.alpha=alpha;
      element.style.opacity=alpha===255 ? '' : String(alpha/255);
      if (!surface.child) return;
      // A zero-alpha layered child and its descendants are absent from
      // pointer hit-testing. Keep the canvas and its composition state alive.
      if (alpha===0) {
        element.style.setProperty('--execute-child-hit-test','none');
        if (previous!==0) {
          for (const target of surfaces.values())
            if (element.contains(target.element)) target.releaseInput?.();
        }
      } else element.style.removeProperty('--execute-child-hit-test');
    }
    function reparentSurface(surface,parent,data) {
      if (surface.child) {
        if (surface.parent && surface.parent!==data.previous) return;
        detachChildPaint(surface);
        surface.releaseInput?.();
      } else {
        // SetWindowLong sets WS_CHILD before SetParent changes the owning
        // desktop tree. The acknowledged SetParent moves the existing canvas.
        if ((surface.style&0x50000000)!==0x40000000) return;
        const {element:frame,canvas,childLayer}=surface;
        surface.disposeInput?.();
        surface.disposeResize?.();
        surface.visibilityMotion?.cancel();
        const element=document.createElement('div');
        element.className='execute-child';
        element.dataset.hwnd=String(surface.hwnd);
        element.hidden=true;
        element.inert=surface.disabled;
        Object.assign(element.style,{position:'absolute',width:canvas.width+'px',height:canvas.height+'px',
          pointerEvents:'var(--execute-child-hit-test, auto)',clipPath:frame.style.clipPath});
        canvas.style.borderRadius='0';
        element.append(canvas);
        if (childLayer) element.append(childLayer);
        Object.assign(surface,{child:true,element,owner:0,initialPosition:null,title:null,
          systemMenu:null,changeMenuItem:null,applyResizeOrigin:null,syncPlacementMode:null,
          ...bindClientPointer(surface,element,canvas)});
        setSurfaceAlpha(surface,surface.alpha ?? 255);
        frame.remove();
        shell({kind:'surfaceClosed',pid:surface.pid,hwnd:surface.hwnd});
      }
      surface.parent=data.parent;
      Object.assign(surface.element.style,{left:(data.x+(surface.frameLeft??0))+'px',
        top:(data.y+(surface.frameTop??0))+'px'});
      // SetParent(NULL) preserves WS_CHILD and the client-relative origin.
      // The desktop becomes the new coordinate space.
      (parent ? ensureChildLayer(parent) : area).append(surface.element);
    }
    function focusChildParent(surface) {
      // A pointer click focuses a child canvas even when the guest routes
      // keyboard input elsewhere. Keep keydown and keyup bubbling to this
      // window when the focused control (or one of its parents) goes away.
      if (!surface.element.contains(document.activeElement)) return;
      const parent=surfaces.get(surface.parent);
      if (parent && parent.element.contains(surface.element))
        parent.canvas.focus({preventScroll:true});
    }
    function releaseSurface(id,surface) {
      for (const dialog of fileDialogs) if (dialog.owner===id) dialog.controller.abort();
      setFullscreen(surface);
      if (dxgiWindows.get(id)?.surface===surface) dxgiWindows.delete(id);
      compositionTargets.delete(surface);
      if (carets.get(surface.tid)?.surface===surface) carets.delete(surface.tid);
      if (surface.child) {
        focusChildParent(surface);
        detachChildPaint(surface);
        surface.disposeInput?.();
        surfaces.delete(id);
        surface.element.remove();
        collectGraphicsSnapshots();
        return;
      }
      surface.disposeInput?.();
      surface.disposeResize?.();
      surfaces.delete(id);
      hideSurface(surface,true);
      collectGraphicsSnapshots();
    }
    function removeSurfaces(pid) {
      if (pid===undefined) {
        sharedScenes.clear();
        compositionFrames.clear();
      } else {
        sharedScenes.delete(pid);
        compositionFrames.delete(pid);
      }
      for (const [id,surface] of surfaces) if (pid === undefined || surface.pid === pid) releaseSurface(id,surface);
      collectGraphicsSnapshots();
    }
    function captionButtonBounds(element,caption) {
      let bounds;
      for (const button of caption.querySelectorAll('button[data-control]')) {
        if (button.hidden || !button.offsetWidth || !button.offsetHeight) continue;
        // Offsets are window-local layout coordinates, unaffected by the
        // opening, moving or maximize transform of the whole window.
        let x=0,y=0,at=button;
        while (at!==element) {
          const parent=at.offsetParent;
          if (!parent || !element.contains(parent)) break;
          x+=at.offsetLeft+parent.clientLeft;
          y+=at.offsetTop+parent.clientTop;
          at=parent;
        }
        if (at!==element) continue;
        const right=x+button.offsetWidth,bottom=y+button.offsetHeight;
        bounds=bounds ? [Math.min(bounds[0],x),Math.min(bounds[1],y),
          Math.max(bounds[2],right),Math.max(bounds[3],bottom)] : [x,y,right,bottom];
      }
      return bounds ?? [0,0,0,0];
    }
    function captionHitFixture(data) {
      if (options.testDwmCaptionHit!==true || !options.display) return 0;
      const surface=surfaces.get(data.hwnd);
      if (!surface || surface.child || surface.pid!==data.pid || surface.tid!==data.tid) return 0;
      const {element}=surface;
      const caption=element.querySelector('.execute-caption');
      if (!caption || caption.hidden || element.hidden || !element.isConnected ||
          element.hasAttribute('data-dwm-cloaked') || element.offsetParent!==area ||
          element.hasAttribute('data-maximized')) return 0;
      const desktop=area.getBoundingClientRect(), window=element.getBoundingClientRect();
      const originX=desktop.left+area.clientLeft-area.scrollLeft,
            originY=desktop.top+area.clientTop-area.scrollTop;
      // Scope the test to stable, unscaled, server-aligned top-level frames.
      // Desktop drag/maximize can diverge from guest geometry.
      if (Math.abs(desktop.width-area.offsetWidth)>.5 || Math.abs(desktop.height-area.offsetHeight)>.5 ||
          Math.abs(window.width-element.offsetWidth)>.5 || Math.abs(window.height-element.offsetHeight)>.5 ||
          Math.abs(window.left-originX-data.rect[0])>.5 || Math.abs(window.top-originY-data.rect[1])>.5) return 0;
      const x=originX+data.x,y=originY+data.y;
      if (x<desktop.left+area.clientLeft || x>=desktop.left+area.clientLeft+area.clientWidth ||
          y<desktop.top+area.clientTop || y>=desktop.top+area.clientTop+area.clientHeight) return 0;
      for (const button of caption.querySelectorAll('button[data-control]')) {
        if (button.hidden || button.disabled || button.getAttribute('aria-disabled')==='true') continue;
        const rect=button.getBoundingClientRect();
        if (x<rect.left || x>=rect.right || y<rect.top || y>=rect.bottom ||
            !button.contains(document.elementFromPoint(x,y))) continue;
        switch (button.dataset.control) {
        case 'minimize': return 8; // HTMINBUTTON
        case 'maximize': return 9; // HTMAXBUTTON
        case 'close': return 20; // HTCLOSE
        }
      }
      return 0;
    }
    function chromeMetrics(surface,border) {
      if (!surface) return null;
      const {element}=surface;
      if (border) {
        // DWM reports the frame metric even when its color is transparent.
        const width=parseFloat(getComputedStyle(element).borderTopWidth);
        return [Number.isFinite(width) ? Math.round(width) : 0,0,0,0];
      }
      const caption=element.querySelector('.execute-caption');
      if (!caption || caption.hidden) return [0,0,0,0];
      if (!element.hidden) return captionButtonBounds(element,caption);
      // A hidden HWND can still have a measurable caption. Lay out a shallow
      // inert copy without revealing/focusing the guest window or its canvas.
      if (!element.parentNode) return [0,0,0,0];
      const measure=element.cloneNode(false), header=caption.cloneNode(true);
      measure.hidden=false;
      measure.inert=true;
      measure.style.visibility='hidden';
      measure.append(header);
      element.after(measure);
      try { return captionButtonBounds(measure,header); }
      finally { measure.remove(); }
    }
    function bindClientPointer(data,element,canvas) {
      let captured, touch;
      function focusOnPress(e) {
        if (e.isTrusted) pcm.resume();
        // A list may render into a child HWND. Moving DOM focus to either
        // canvas would deactivate the owner before it receives WM_MOUSEACTIVATE.
        if (element.closest('.execute-window[data-no-activate]')) {
          e.preventDefault();
          return false;
        }
        activatingByPointer=true;
        try { canvas.focus({preventScroll:true}); } finally { activatingByPointer=false; }
        return true;
      }
      const contact=e=>{
        const box=canvas.getBoundingClientRect();
        if (!box.width || !box.height) return null;
        return {x:Math.floor((e.clientX-box.left)*canvas.width/box.width),
          y:Math.floor((e.clientY-box.top)*canvas.height/box.height)};
      };
      const sendPan=(phase,point)=>broker.postMessage({kind:'touchPan',pid:data.pid,tid:data.tid,
        hwnd:data.hwnd,phase,...point});
      function touchPointer(e) {
        const directions=panDirections.get(data.hwnd);
        if (!e.isTrusted || e.pointerType!=='touch' || (!touch && !directions)) return false;
        if (!e.isPrimary || element.hasAttribute('data-dwm-cloaked')) return true;
        const point=contact(e);
        if (!point) return true;
        if (e.type==='pointerdown') {
          touch={id:e.pointerId,start:point,last:point,directions,panning:false};
          const activate=focusOnPress(e);
          canvas.setPointerCapture(e.pointerId);
          if (activate) broker.postMessage({kind:'activate',tid:data.tid,hwnd:data.hwnd});
        } else if (touch?.id===e.pointerId && e.type==='pointermove') {
          touch.last=point;
          if (!touch.panning) {
            const dx=Math.abs(point.x-touch.start.x),dy=Math.abs(point.y-touch.start.y);
            if ((touch.directions&4 && dx>=8) || (touch.directions&2 && dy>=8)) {
              touch.panning=true;
              sendPan(0,touch.start);
            }
          }
          if (touch.panning) sendPan(1,point);
        } else if (touch?.id===e.pointerId && (e.type==='pointerup' || e.type==='pointercancel')) {
          if (touch.panning) sendPan(2,e.type==='pointerup' ? point : touch.last);
          else if (e.type==='pointerup') {
            broker.postMessage({kind:'pointer',tid:data.tid,hwnd:data.hwnd,...touch.start,down:true});
            broker.postMessage({kind:'pointer',tid:data.tid,hwnd:data.hwnd,...point,down:false});
          }
          touch=undefined;
        }
        return true;
      }
      function pointer(e) {
        if (touchPointer(e)) return;
        if (element.hasAttribute('data-dwm-cloaked')) return;
        const canceled=e.type==='pointercancel';
        const button=canceled ? captured?.message.button : e.button;
        if (button==null || button<0 || button>4 || (canceled && !canvas.hasPointerCapture(e.pointerId))) return;
        if (button) e.preventDefault();
        const down=e.type==='pointerdown';
        if (down) {
          focusOnPress(e);
          canvas.setPointerCapture(e.pointerId);
        }
        const box=canvas.getBoundingClientRect();
        const x=Math.floor((e.clientX-box.left)*canvas.width/box.width);
        const y=Math.floor((e.clientY-box.top)*canvas.height/box.height);
        const message={kind:'pointer',tid:data.tid,hwnd:data.hwnd,x,y,down,button};
        captured=down ? {id:e.pointerId,message} : undefined;
        broker.postMessage(message);
      }
      canvas.onpointerdown=canvas.onpointerup=canvas.onpointercancel=pointer;
      canvas.oncontextmenu=canvas.onauxclick=e=>e.preventDefault();
      function trackPointer(e) {
        if (touchPointer(e)) return;
        if (!e.isTrusted || e.pointerType!=='mouse') return;
        const box=canvas.getBoundingClientRect();
        const x=Math.floor((e.clientX-box.left)*canvas.width/box.width);
        const y=Math.floor((e.clientY-box.top)*canvas.height/box.height);
        const inside=e.type!=='pointerleave' && !element.hasAttribute('data-dwm-cloaked') &&
          ((x>=0 && y>=0 && x<canvas.width && y<canvas.height) || canvas.hasPointerCapture(e.pointerId));
        const keys=(e.buttons&3)|((e.buttons&28)<<2)|(e.shiftKey ? 4 : 0)|(e.ctrlKey ? 8 : 0);
        broker.postMessage({kind:'pointerMotion',pid:data.pid,tid:data.tid,hwnd:data.hwnd,x,y,keys,inside});
      }
      canvas.onpointermove=canvas.onpointerleave=trackPointer;
      // Browser deltas can be fractional pixels, lines or whole pages.
      // Keep sub-unit motion until it adds up to a Windows wheel unit.
      const remainder=[0,0];
      function wheel(e) {
        if (!e.isTrusted || element.hasAttribute('data-dwm-cloaked')) return;
        const point=contact(e);
        if (!point) return;
        e.preventDefault();
        for (let axis=0;axis<2;axis++) {
          const page=axis ? canvas.width : canvas.height;
          const scale=e.deltaMode===1 ? 120/3 : e.deltaMode===2 ? page*1.2 : 1.2;
          const units=(axis ? e.deltaX : -e.deltaY)*scale+remainder[axis];
          if (!Number.isFinite(units)) continue;
          remainder[axis]=units-Math.trunc(units);
          const delta=Math.max(-32768,Math.min(32767,Math.trunc(units)));
          if (delta) broker.postMessage({kind:'pointerWheel',pid:data.pid,tid:data.tid,
            hwnd:data.hwnd,...point,axis,delta});
        }
      }
      canvas.addEventListener('wheel',wheel,{passive:false});
      function oleDrop(e) {
        if (!e.isTrusted || !oleDropWindows.has(data.hwnd) || element.hasAttribute('data-dwm-cloaked') ||
            !e.dataTransfer?.types.includes('text/plain')) return;
        e.preventDefault();
        e.stopPropagation();
        e.dataTransfer.dropEffect='copy';
        if (e.type!=='drop') return;
        const text=e.dataTransfer.getData('text/plain');
        if (text.length>=32768 || text.includes('\0')) return;
        const box=canvas.getBoundingClientRect();
        if (!box.width || !box.height) return;
        const x=Math.floor((e.clientX-box.left)*canvas.width/box.width);
        const y=Math.floor((e.clientY-box.top)*canvas.height/box.height);
        const keys=(e.shiftKey ? 4 : 0)|(e.ctrlKey ? 8 : 0)|(e.altKey ? 32 : 0);
        broker.postMessage({kind:'oleTextDrop',pid:data.pid,tid:data.tid,hwnd:data.hwnd,x,y,keys,text});
      }
      element.addEventListener('dragover',oleDrop);
      element.addEventListener('drop',oleDrop);
      // Disabling a window for a modal dialog releases capture, but its
      // canvas will receive input again as soon as the owner is enabled.
      function releaseInput() {
        remainder.fill(0);
        if (touch) {
          const {id,last,panning}=touch;
          touch=undefined;
          if (panning) sendPan(2,last);
          if (canvas.hasPointerCapture(id)) canvas.releasePointerCapture(id);
        }
        if (!captured) return;
        const {id,message}=captured;
        captured=undefined;
        broker.postMessage({...message,down:false});
        if (canvas.hasPointerCapture(id)) canvas.releasePointerCapture(id);
      }
      function disposeInput() {
        releaseInput();
        canvas.removeEventListener('wheel',wheel);
        element.removeEventListener('dragover',oleDrop);
        element.removeEventListener('drop',oleDrop);
      }
      return {releaseInput,disposeInput};
    }

    broker.onmessage = ({data}) => {
      if (data.kind==='processStarted') guestStarted=true;
      if (data.kind==='startGamepads') {
        if (!gamepadsStarted) {
          gamepadsStarted=true;
          const refresh=()=>{ if (!gamepadFrame) pollGamepads(); };
          const listeners={signal:menuListeners.signal};
          window.addEventListener("blur",()=>publishGamepads(gamepadState,[]),listeners);
          window.addEventListener("focus",refresh,listeners);
          window.addEventListener("gamepadconnected",refresh,listeners);
          document.addEventListener("visibilitychange",refresh,listeners);
          pollGamepads();
        }
        broker.postMessage({kind:'guestFile',id:data.id,reply:true});
        return;
      }
      if (data.kind==='gestureConfig') {
        if (data.flags) panDirections.set(data.hwnd,data.flags);
        else panDirections.delete(data.hwnd);
        return;
      }
      if (data.kind==='oleDropTarget') {
        if (data.enabled) oleDropWindows.add(data.hwnd);
        else oleDropWindows.delete(data.hwnd);
        return;
      }
      if (data.kind === 'compositionFrame') {
        const {pid,key,snapshot,matrix}=data;
        const ids=new Set(snapshot ? [snapshot] : []);
        const accepted=options.d3d11 ? options.d3d11.accepts(pid,ids) : !!options.testGraphicsSnapshots?.accepts(ids);
        try {
          if (accepted) {
            let frames=compositionFrames.get(pid);
            if (!frames) compositionFrames.set(pid,frames=new Map());
            if (snapshot) frames.set(key,{snapshot,matrix});
            else frames.delete(key);
            commitComposition(pid,[],key);
          }
          broker.postMessage({kind:'guestFile',id:data.id,reply:accepted});
        } catch (error) {
          broker.postMessage({kind:'guestFile',id:data.id,error:String(error)});
        }
        return;
      }
      if (data.kind === 'testGraphicsComposition') {
        const ids=new Set(data.layers.flatMap(layer=>layer.visuals.map(visual=>visual.snapshot).filter(Boolean)));
        const accepted=options.d3d11 ? options.d3d11.accepts(data.pid,ids) : !!options.testGraphicsSnapshots?.accepts(ids);
        try {
          if (accepted) commitComposition(data.pid,data.layers);
          broker.postMessage({kind:'guestFile',id:data.id,reply:accepted});
        } catch (error) {
          broker.postMessage({kind:'guestFile',id:data.id,error:String(error)});
        }
        return;
      }
      if (data.kind==='vulkan') {
        void vulkanTransfer(data).then(
          reply=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply},
            reply instanceof Uint8Array ? [reply.buffer] : []); },
          error=>{
            console.warn("Vulkan initialization failed",error);
            if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply:0});
          });
        return;
      }
      if (data.kind === 'graphicsTestDxgiWindow') {
        void dxgiWindowTransfer(data).then(
          reply=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply}); },
          error=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,error:String(error)}); });
        return;
      }
      if (data.kind === 'graphicsTestD3D9ColorWrite') {
        void Promise.resolve().then(()=>{
          if (!options.testD3D9Fixture || !options.testD3D9ColorWriteFixture ||
              typeof options.testGraphicsTransfer!=='function') return 0xc00000bb;
          const {pid,tid,hwnd,resource,mode,mask}=data,binding=legacy9Binding;
          if (timingClosed || !binding || binding.resource!==resource || binding.hwnd!==hwnd ||
              binding.pid!==pid || binding.tid!==tid || surfaces.get(hwnd)!==binding.surface ||
              binding.surface.pid!==pid || binding.surface.tid!==tid) return 0xc0000008;
          return options.testGraphicsTransfer({kind:data.kind,mode,resource,mask});
        }).then(
          reply=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply}); },
          error=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,error:String(error)}); });
        return;
      }
      if (data.kind === 'd3d9Surface') {
        void legacy9Transfer(data).finally(()=>data.bitmap?.close()).then(
          reply=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply}); },
          error=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,error:String(error)}); });
        return;
      }
      if (data.kind === 'graphicsTestTransfer') {
        // D3D9 and the opt-in D3D11 device use separate resource namespaces.
        void Promise.resolve().then(()=>data.legacy9===true ? legacy9Transfer(data) :
          typeof options.testGraphicsTransfer==='function' ? options.testGraphicsTransfer({pid:data.pid,d3d11Status:data.d3d11Status,
            command:data.command,resource:data.resource,width:data.width,
            ...(data.sampleCount ? {sampleCount:data.sampleCount} : {}),
            height:data.height,bytesPerRow:data.bytesPerRow,bytes:data.bytes,layout:data.layout,format:data.format,
            mipLevelCount:data.mipLevelCount,arrayLayerCount:data.arrayLayerCount,subresource:data.subresource,
            ...(data.volume ? {volume:data.volume} : {}),
            ...(data.command==="videoBlt" ? {video:data.video} : {}),
            ...(data.command===20 ? {length:data.length} : {})})
          : 0xc00000bb).finally(()=>data.video?.frame.close()).then(
          reply=>{
            if (timingClosed) return;
            const transfer=data.command===20 && reply instanceof Uint8Array &&
              reply.buffer instanceof ArrayBuffer && !reply.byteOffset && reply.byteLength===reply.buffer.byteLength ?
              [reply.buffer] : [];
            broker.postMessage({kind:'guestFile',id:data.id,reply},transfer);
          },
          error=>{ if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,error:String(error)}); });
        return;
      }
      if (data.kind === 'dwmCompositionTiming') {
        if (!timingClosed) void timing.read().then(reply=>{
          if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply});
        });
        return;
      }
      if (data.kind === 'dwmCaptionHitFixture') {
        broker.postMessage({kind:'guestFile',id:data.id,reply:captionHitFixture(data)});
        return;
      }
      if (data.kind === 'menuGeometry') {
        const reply=surfaces.get(data.hwnd)?.menuGeometry?.(data.index,data.width);
        broker.postMessage({kind:'guestFile',id:data.id,reply:reply ?? null});
        return;
      }
      if (data.kind === 'dwmChromeMetrics') {
        broker.postMessage({kind:'guestFile',id:data.id,reply:chromeMetrics(surfaces.get(data.hwnd),data.border)});
        return;
      }
      if (data.kind === 'networkOperation') {
        const respond = reply => broker.postMessage({kind:'guestFile',id:data.id,reply});
        options.guestNetwork.request(data.pid,data.state,data.request)
          .then(respond, () => respond({status:10050}));
        return;
      }
      if (data.kind === 'registryOperation') {
        options.guestRegistry.request(data.pid,data.request).then(reply=>
          broker.postMessage({kind:'guestFile',id:data.id,reply}));
        return;
      }
      if (data.kind === 'registryThreadClosed') {
        options.guestRegistry?.releaseThread?.(data.pid,data.tid);
        return;
      }
      if (data.kind === 'messageBox') {
        const owner=surfaces.get(data.owner);
        messageBoxes.open(data,owner?.pid===data.pid ? owner.element : undefined).then(reply=>
          broker.postMessage({kind:'guestFile',id:data.id,reply}));
        return;
      }
      if (data.kind === 'fileDialogThreadClosed') {
        for (const dialog of fileDialogs)
          if (dialog.pid===data.pid && dialog.tid===data.tid) dialog.controller.abort();
        return;
      }
      if (data.kind === 'fileDialogPick' || data.kind === 'fileDialogAbort') {
        const send=reply=>{
          if (!timingClosed) broker.postMessage({kind:'guestFile',id:data.id,reply});
        };
        if (data.session!==undefined) {
          const active=Array.from(fileDialogs).find(d=>d.pid===data.pid && d.tid===data.tid && d.session===data.session);
          if (data.kind==='fileDialogAbort') { active?.controller.abort(); return; }
          if (data.response!==undefined) {
            if (active && data.response!=="close") active.resume(data.response,send);
            else { active?.controller.abort(); send({kind:"cancel"}); }
            return;
          }
          if (active) return send({kind:"cancel"});
        }
        const dialog={pid:data.pid,tid:data.tid,session:data.session,owner:data.request.owner,controller:new AbortController()};
        fileDialogs.add(dialog);
        dialog.resume=fileDialogSession(options.filePicker,data.request,dialog.controller.signal,
          data.session!==undefined,send,()=>fileDialogs.delete(dialog));
        return;
      }
      if (data.kind === 'guestPrint') {
        options.guestPrinter?.request(data.pid,data.request).then(
          reply=>broker.postMessage({kind:'guestFile',id:data.id,reply}),
          ()=>broker.postMessage({kind:'guestFile',id:data.id,reply:{status:29}}));
        return;
      }
      if (data.kind === 'guestPrintExit') {
        options.guestPrinter?.close(data.pid,Error('Guest process exited'));
        return;
      }
      if (data.kind === 'guestStat') {
        if (data.attributes) {
          Promise.resolve().then(()=>data.shellItem ? options.statFile(data.path) :
            options.statFile(data.path,{temporary:true})).then(async info=>{
            if (!info) return 0x80070002;
            if (data.shellItem && info.kind!=='directory' && info.kind!=='file') return 0x80070005;
            if (data.buffer) {
              // A shell PIDL snapshots only the metadata available at stat time.
              // Resolving a name must never read the file to discover its size.
              const fileSize=info.kind==='directory' ? 0 : info.size ??
                (data.shellItem ? 0 : (await options.readFile?.(data.path))?.byteLength);
              if (!Number.isSafeInteger(fileSize) || fileSize<0) return 0x80070032;
              const fields=new DataView(data.buffer);
              const times=[info.creationTime,info.lastAccessTime,info.lastWriteTime];
              for (let i=0;i<3;++i) fields.setBigUint64(i*8,times[i] ?? 0n,true);
              fields.setBigUint64(24,BigInt(fileSize),true);
            }
            return ((info.kind==='directory' ? 0x10 : 0) | (info.temporary ? 0x100 : 0) |
              ((info.attributes ?? 0) & 0x3127)) || 0x80;
          }).catch(()=>0x80070005).then(reply=>{
            if (!options.signal?.aborted) broker.postMessage({kind:'guestFile',id:data.id,reply});
          });
          return;
        }
        if (data.securityZone) {
          // 0 is a real zone (Local Machine). Missing metadata must stay
          // distinct from zero through both worker boundaries.
          const query=async ()=>{
            const info=await options.statFile?.(data.path,{securityZone:true});
            return info?.kind==='file' ? info.securityZone : undefined;
          };
          const reply=zone=>{
            if (!options.signal?.aborted) broker.postMessage({kind:'guestFile',id:data.id,reply:zone ?? -1});
          };
          query().then(reply,()=>reply(-1));
          return;
        }
        if (data.driveType) {
          const driveType=async ()=>{
            if (!options.statFile || typeof data.path!=='string' || !/^[A-Z]:\\$/.test(data.path)) return 0;
            const info=await options.statFile(data.path,{driveType:true});
            if (info===undefined) return 1; // The provider confirmed no root.
            if (info?.kind!=='directory') return 0;
            switch (info.driveType) {
              case 'removable':return 2;
              case 'fixed':return 3;
              case 'network':return 4;
              case 'optical':return 5;
              case 'ramdisk':return 6;
              default:return 0;
            }
          };
          const reply=result=>{
            if (!options.signal?.aborted) broker.postMessage({kind:'guestFile',id:data.id,reply:result});
          };
          driveType().then(reply,()=>reply(0));
          return;
        }
        Promise.resolve().then(() => data.temporary ?
          options.statFile?.(data.path, {temporary:true}) : options.statFile?.(data.path)).then(
          info => {
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:data.temporary ?
                Boolean(info?.temporary && (info.kind==='file' || info.kind==='directory')) :
                info?.kind ?? 'missing'});
          },
          () => {
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,error:'Could not read file metadata'});
          },
        );
        return;
      }
      if (data.kind === 'shellStorageRecent') {
        let accepted=false;
        if (!options.signal?.aborted && typeof options.testStorageRecent==='function') {
          // Trusted worker has already verified ownership and file metadata.
          // A synchronous, immutable private update cannot escape this run
          // after the caller's launch has been canceled.
          try {
            accepted=options.testStorageRecent(Object.freeze({path:data.path,mode:data.mode}))===true;
          } catch {}
        }
        if (!options.signal?.aborted)
          broker.postMessage({kind:'guestFile',id:data.id,reply:accepted});
        return;
      }
      if (data.kind === 'shellRecent') {
        Promise.resolve().then(() => options.updateRecentDocuments?.(data.update)).then(
          result => {
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:result===true});
          },
          () => {
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:false});
          },
        );
        return;
      }
      if (data.kind === 'shellReveal' || data.kind === 'shellOpenUri') {
        Promise.resolve().then(() => data.kind === 'shellReveal'
          ? options.revealFiles?.(data.request) : options.openGuestUri?.(data.uri)).then(
          result => {
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:result===true});
          },
          () => {
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:false});
          },
        );
        return;
      }
      if (data.kind === 'fileOperation') {
        options.guestFiles.request(data.fileOwner ?? data.pid,data.request).then(reply=>
          broker.postMessage({kind:'guestFile',id:data.id,reply},reply.bytes ? [reply.bytes.buffer] : []));
        return;
      }
      if (data.kind==='streamRate') {
        pcm.paceStreams(data.rate);
        return;
      }
      if (data.kind==='openALConnect') return pcm.connectOpenAL(data);
      if (data.kind==='openALDisconnect') return pcm.disconnectOpenAL(data.pid,data.tid);
      if (data.kind==='openAL') {
        broker.postMessage({kind:'guestFile',id:data.id,reply:pcm.openAL(data)});
        return;
      }
      if (data.kind === 'dllCandidates') {
        Promise.resolve().then(() => options.dllSearch?.packageCandidates?.(data.request)).then(
          candidates => {
            if (candidates !== undefined && (!Array.isArray(candidates) ||
                candidates.some(path => typeof path !== 'string')))
              throw Error('DLL candidate hook must return an array of paths');
            if (!options.signal?.aborted)
              broker.postMessage({kind:'guestFile',id:data.id,reply:candidates ?? []});
          }
        ).catch(error => {
          if (!options.signal?.aborted)
            broker.postMessage({kind:'guestFile',id:data.id,error:String(error)});
        });
        return;
      }
      if (data.kind === 'readGuestFile') {
        const transfer=[];
        Promise.resolve().then(()=>options.readFile?.(data.path,transfer)).then(
          bytes=>broker.postMessage({kind:'guestFile',id:data.id,bytes},transfer),
          error=>broker.postMessage({kind:'guestFile',id:data.id,error:String(error)})
        );
        return;
      }
      if (data.kind === 'visibleChildFixtureOpen' || data.kind === 'childSurfaceOpen') {
        const fixture=data.kind==='visibleChildFixtureOpen';
        const parent=surfaces.get(data.parent);
        if ((fixture && !options.testVisibleChildWindows) || surfaces.has(data.hwnd)) return;
        if ((fixture || data.parent!==0) && (!parent || parent.pid!==data.pid || parent.tid!==data.tid)) return;
        const element=document.createElement('div'),canvas=document.createElement('canvas');
        element.className=fixture ? 'execute-visible-child-fixture' : 'execute-child';
        element.dataset.hwnd=String(data.hwnd);
        if (data.nonClientInput) element.setAttribute('data-nonclient-input','');
        element.hidden=!(data.style&0x10000000);
        Object.assign(element.style,{position:'absolute',left:data.x+'px',top:data.y+'px',
          width:data.width+'px',height:data.height+'px',pointerEvents:'var(--execute-child-hit-test, auto)'});
        canvas.width=data.width; canvas.height=data.height;
        canvas.style.borderRadius='0';
        canvas.setAttribute('aria-label',data.title);
        element.append(canvas);
        const pointer=fixture ? undefined : bindClientPointer(data,element,canvas);
        if (!fixture) {
          canvas.tabIndex=-1;
          element.inert=!!(data.style&0x08000000);
        }
        const positionEdit=data.positionEdit && options.testChildPositionFixture===true;
        const surface={child:true,paintListeners:new Set(),pid:data.pid,tid:data.tid,hwnd:data.hwnd,parent:data.parent,style:data.style,
          element,canvas,exStyle:data.exStyle,placementEpoch:0,disabled:!!(data.style&0x08000000),...pointer};
        if ((data.upDown && options.testUpDownFixtureSha) || positionEdit) {
          let start;
          const local=event=>{
            if (!event.isTrusted || !event.isPrimary || event.button!==0 ||
                document.elementFromPoint(event.clientX,event.clientY)!==canvas) return;
            const bounds=canvas.getBoundingClientRect();
            if (!bounds.width || !bounds.height) return;
            const x=Math.floor((event.clientX-bounds.left)*canvas.width/bounds.width);
            const y=Math.floor((event.clientY-bounds.top)*canvas.height/bounds.height);
            if (x<0 || y<0 || x>=canvas.width || y>=canvas.height) return;
            return {x,y,id:event.pointerId,epoch:surface.placementEpoch};
          };
          canvas.addEventListener('pointerdown',event=>{ start=local(event); });
          canvas.addEventListener('pointerup',event=>{
            const end=local(event), first=start;
            start=undefined;
            if (!first || !end || first.id!==end.id || first.epoch!==end.epoch) return;
            send({kind:positionEdit ? 'childPositionFixtureClick' : 'upDownFixtureClick',
                  pid:data.pid,tid:data.tid,hwnd:data.hwnd,epoch:end.epoch,
                  dx:first.x,dy:first.y,ux:end.x,uy:end.y});
          });
          canvas.addEventListener('pointerleave',()=>{start=undefined;});
          canvas.addEventListener('pointercancel',()=>{start=undefined;});
        }
        // Newly created WS_CHILD windows start below their siblings.
        const layer=parent ? ensureChildLayer(parent,fixture) : area;
        if (data.style&0x40000000) layer.prepend(element);
        else layer.append(element);
        surfaces.set(data.hwnd,surface);
      }
      if (data.kind==='childSurfaceParent') {
        const surface=surfaces.get(data.hwnd), parent=surfaces.get(data.parent);
        if (surface!==parent && surface?.pid===data.pid && surface.tid===data.tid &&
            (data.parent===0 || (parent && parent.pid===data.parentPid)))
          reparentSurface(surface,parent,data);
      }
      if (data.kind==='visibleChildFixturePosition' && options.testChildPositionFixture===true) {
        const surface=surfaces.get(data.hwnd);
        if (!surface?.child || surface.pid!==data.pid || surface.tid!==data.tid ||
            surface.parent!==data.parent || data.epoch!==surface.placementEpoch+1) return;
        surface.placementEpoch=data.epoch;
        const {element,canvas}=surface;
        Object.assign(element.style,{left:data.x+'px',top:data.y+'px',width:data.width+'px',height:data.height+'px'});
        if (canvas.width!==data.width || canvas.height!==data.height) {
          canvas.width=data.width;
          canvas.height=data.height;
        }
      }
      if (data.kind === 'surfaceOpen') {
        const element=document.createElement('section');
        element.className='execute-window';
        element.toggleAttribute('data-no-activate',!!(data.exStyle&0x08000000));
        element.toggleAttribute('data-window-layout-rtl',!!(data.exStyle&0x00400000));
        element.toggleAttribute('data-layered-pixels',!!(data.exStyle&0x80000));
        const title=document.createElement('span'), close=document.createElement('button');
        const canvas=document.createElement('canvas');
        title.className="execute-title";
        title.textContent=data.title;
        close.textContent='Close';
        element.style.setProperty('--client-width',data.width+'px');
        canvas.width=data.width; canvas.height=data.height;
        if (data.cursor) canvas.style.cursor=cursorStyle(data.cursor);
        canvas.setAttribute('aria-label',data.title);
        const caption=document.createElement('header');
        caption.className='execute-caption';
        close.setAttribute('aria-label','Close window');
        close.dataset.control='close';
        close.textContent='';
        enableCaptionFont(caption);
        caption.append(title,close);
        element.append(caption);
        const menuItems=new Map();
        function renderMenu(items,parent) {
          for (const item of items) {
            const label=item.text.replace(/&&|&/g,match=>match==='&&' ? '&' : '');
            if (item.flags&0x800) { parent.append(document.createElement('hr')); continue; }
            if (item.children.length) {
              const group=document.createElement('details'), summary=document.createElement('summary');
              summary.textContent=label;
              summary.setAttribute('aria-haspopup','menu');
              updateMenuState(summary,item.flags);
              menuItems.set(item.address,summary);
              const popup=document.createElement('div');
              summary.addEventListener('click',e=>{
                if (summary.getAttribute('aria-disabled')==='true') {e.preventDefault();return;}
                for (const sibling of parent.children) {
                  if(sibling!==group && sibling.matches('details[open]')) {
                    sibling.open=false;
                    closeMenus(sibling);
                  }
                }
              });
              if (parent===menu) group.addEventListener('toggle',()=>{
                if (!group.open && document.activeElement===summary)
                  canvas.focus({preventScroll:true});
              });
              group.append(summary,popup);
              renderMenu(item.children,popup);
              parent.append(group);
            } else {
              const button=document.createElement('button');
              button.textContent=label;
              updateMenuState(button,item.flags);
              menuItems.set(item.address,button);
              button.onclick=()=>{
                broker.postMessage({kind:'menu',tid:data.tid,hwnd:data.hwnd,id:item.id});
                element.querySelectorAll('details[open]').forEach(group=>group.open=false);
                canvas.focus();
              };
              parent.append(button);
            }
          }
        }
        let menu;
        function setMenu(items) {
          menu?.remove();
          menu=undefined;
          menuItems.clear();
          data.menu=items;
          if (!items?.length) return;
          menu=document.createElement('nav');
          renderMenu(data.menu,menu);
          menu.onkeydown=e=>{
            if(e.key==='Escape'){
              closeMenus(menu);
              canvas.focus();e.preventDefault();
            }
          };
          menu.onfocusout=e=>{
            if(!menu.contains(e.relatedTarget))closeMenus(menu);
          };
          element.insertBefore(menu,canvas.parentNode===element ? canvas : null);
        }
        setMenu(data.menu);
        function menuGeometry(index,width) {
          if (!menu || index>data.menu.length) return null;
          const selected=index ? menu.children[index-1] : menu;
          if (!selected) return null;
          const active=menu.querySelector(':scope > details[open]') ??
            [...menu.children].find(entry=>entry.contains(document.activeElement));
          // Hidden windows still have menu rectangles. Measure only an inert
          // copy of the bar so querying a hidden window never changes focus.
          let fixture;
          try {
            let nav=menu;
            if (!menu.getClientRects().length) {
              fixture=document.createElement('div');
              fixture.className='execute-window';
              fixture.inert=true;
              fixture.style.cssText='position:absolute;visibility:hidden;pointer-events:none;top:0;left:0';
              fixture.style.setProperty('--client-width',width+'px');
              nav=menu.cloneNode(true);
              fixture.append(nav);
              area.append(fixture);
            }
            const target=index ? nav.children[index-1] : nav;
            const bar=nav.getBoundingClientRect(), box=target.getBoundingClientRect();
            if (!bar.width || !bar.height) return null;
            const x=offset=>Math.round((offset-bar.left)*width/bar.width);
            return [x(box.left),x(box.right),
              active ? (index===0 || active===selected ? 3 : 1) : 0];
          } finally {
            fixture?.remove();
          }
        }
        function changeMenuItem(address,flags,replacement) {
          function find(items) {
            for (const item of items) {
              if (item.address===address) return item;
              const child=find(item.children);
              if (child) return child;
            }
          }
          const state=menu && find(data.menu);
          if (!state) return;
          if (replacement) {
            Object.assign(state,replacement);
            menu.replaceChildren();
            menuItems.clear();
            renderMenu(data.menu,menu);
          } else {
            state.flags=flags;
            const element=menuItems.get(address);
            if (element) updateMenuState(element,flags);
          }
        }
        element.append(canvas);
        (options.display ?? document.body).append(element);
        element.tabIndex=-1;
        canvas.tabIndex=-1;
        element.hidden=!(data.style & 0x10000000) || data.owner===0xfffffffd;
        const pointer=bindClientPointer(data,element,canvas);
        const held=new Map();
        function keyboard(e) {
          if (element.hasAttribute('data-dwm-cloaked')) return;
          const control=e.target.closest('button,summary,input,select,textarea,[contenteditable=true]');
          // Leave native command activation and menu navigation to the focused control.
          if(e.defaultPrevented || (control && (e.key==='Tab' || e.key==='Enter' || e.key===' ' ||
              control.closest('nav details[open],input,select,textarea,[contenteditable=true]')))) {
            if(e.type==='keyup' && held.has(e.code)) {
              const key=held.get(e.code);
              broker.postMessage({...key,flags:key.flags|2});
              held.delete(e.code);
            }
            return;
          }
          const vk=e.keyCode;
          if (!vk || e.isComposing || (vk===229 && e.target.editContext)) return;
          e.preventDefault();
          pcm.resume();
          const scan=scanCodes.get(e.code) ?? 0;
          const key={kind:'keyboard',tid:data.tid,hwnd:data.hwnd,vk,scan:scan&255,flags:scan>>8};
          if (e.isTrusted && e.type==='keydown' && !e.ctrlKey && !e.altKey && !e.metaKey) {
            if (e.key.length===1) key.textCharacter=e.key.charCodeAt(0);
            else if (e.key==='Backspace' || e.key==='Tab' || e.key==='Enter' || e.key==='Escape')
              key.textCharacter=vk;
          } else if (e.isTrusted && e.type==='keydown' && e.ctrlKey && !e.altKey && !e.metaKey &&
                     vk>=65 && vk<=90) {
            key.textCharacter=vk-64;
          }
          if (options.testEditUser32FixtureSha) {
            key.pid=data.pid;
            // Use the trusted browser's already interpreted print character.
            // The authenticated guest Edit focus decides whether it's a packet;
            // non-Edit windows retain the original hardware key route.
            if (e.isTrusted && e.type==='keydown' && !e.repeat && !e.ctrlKey && !e.altKey && !e.metaKey &&
                !e.shiftKey && e.key.length===1)
              key.editCharacter=e.key.charCodeAt(0);
          }
          if (e.type==='keyup') held.delete(e.code);
          else held.set(e.code,key);
          broker.postMessage({...key,flags:key.flags|(e.type==='keyup' ? 2 : 0)});
        }
        element.onkeydown=element.onkeyup=keyboard;
        bindTextInput(element, (text,composing,caret) => {
          broker.postMessage({kind:"textInput",tid:data.tid,hwnd:data.hwnd,text,composing,caret});
        });
        function releaseKeys(){
          for (const key of held.values()) broker.postMessage({...key,flags:key.flags|2});
          held.clear();
        }
        element.addEventListener('focusout',e=>{
          if(!element.contains(e.relatedTarget)) releaseKeys();
        });
        // Release before the desktop deactivates the guest input queue on host blur.
        const releaseOnBlur=e=>{if(e.target===window)releaseKeys();};
        window.addEventListener('blur',releaseOnBlur,true);
        const releaseInput=()=>{
          releaseKeys();
          pointer.releaseInput();
        };
        const disposeInput=()=>{
          releaseKeys();
          pointer.disposeInput();
          window.removeEventListener('blur',releaseOnBlur,true);
        };
        close.onclick=()=>broker.postMessage(surface.systemMenu ?
          {kind:'systemMenuCommand',tid:data.tid,hwnd:data.hwnd,id:0xf060} :
          {kind:'close',tid:data.tid,hwnd:data.hwnd});
        const paintListeners=new Set();
        const onPaint=callback=>{paintListeners.add(callback);return ()=>paintListeners.delete(callback);};
        const surface={paintListeners,title,pid:data.pid,tid:data.tid,hwnd:data.hwnd,owner:data.owner,style:data.style,initialPosition:{x:data.x,y:data.y},element,canvas,releaseInput,disposeInput,changeMenuItem,setMenu,menuGeometry,dialog:data.dialog,hasIcon:!!data.icon,disabled:!!(data.style&0x08000000)};
        surface.applicationFrame=!!data.applicationFrame;
        if (surface.applicationFrame) element.setAttribute('data-application-frame','');
        surfaces.set(data.hwnd,surface);
        updateCloaks();
        if (!element.hidden && !(data.exStyle&0x08000000) && !element.hasAttribute('data-dwm-cloaked'))
          element.focus({preventScroll:true});
        shell({...data,element,canvas,caption,onPaint,setMaximized:(value,place)=>surface.setMaximized?.(value,place)});
        applyWindowStyle(surface,data.style);
        if (!element.hidden) showSurface(surface);
      }
      if (data.kind === 'menuState') {
        for (const surface of surfaces.values()) {
          if (surface.pid!==data.pid) continue;
          if (!data.hwnd) surface.changeMenuItem?.(data.address,data.flags,data.replacement);
          else if (surface.hwnd===data.hwnd) surface.setMenu?.(data.replacement);
        }
      }
      if (data.kind==='systemMenuState') {
        const surface=surfaces.get(data.hwnd);
        if (!surface || surface.child) return;
        const caption=surface.element.querySelector('.execute-caption');
        const close=caption.querySelector('[data-control=close]');
        const wasOpen=surface.systemMenu?.open;
        surface.systemMenu?.remove();
        surface.systemMenu=undefined;
        close.disabled=false;
        if (!data.items) return;
        const menu=document.createElement('details'),label=document.createElement('summary');
        menu.className='execute-system-menu';
        menu.style.position='relative';
        label.textContent='≡';
        label.setAttribute('aria-label','Window system menu');
        const panel=document.createElement('div');
        Object.assign(panel.style,{position:'absolute',zIndex:'3',insetInlineStart:'0',top:'100%',
          display:'grid',background:'#f3f3f3',color:'#111',minWidth:'9em',boxShadow:'0 2px 8px #0006'});
        function addSystemCommands(items,parent) {
          for (const item of items) {
            if (item.flags&0x800) {parent.append(document.createElement('hr'));continue;}
            const text=item.text.replace(/&&|&/g,match=>match==='&&' ? '&' : '');
            if (item.children.length) {
              const group=document.createElement('details'),summary=document.createElement('summary');
              summary.textContent=text;
              updateMenuState(summary,item.flags);
              summary.onclick=event=>{if (item.flags&3) event.preventDefault();};
              group.append(summary);
              addSystemCommands(item.children,group);
              parent.append(group);
            } else {
              const button=document.createElement('button');
              button.textContent=text;
              button.dataset.systemCommand=String(item.id);
              updateMenuState(button,item.flags);
              button.onclick=event=>{
                if (!event.isTrusted || (item.flags&3)) return;
                menu.open=false;
                broker.postMessage({kind:'systemMenuCommand',tid:surface.tid,hwnd:data.hwnd,id:item.id});
              };
              parent.append(button);
            }
          }
        }
        addSystemCommands(data.items,panel);
        menu.append(label,panel);
        menu.open=!!wasOpen;
        menu.onkeydown=event=>{
          if (event.key==='Escape') {menu.open=false;label.focus();event.preventDefault();}
        };
        caption.prepend(menu);
        surface.systemMenu=menu;
        const entry=panel.querySelector('[data-system-command="61536"]');
        close.disabled=!entry || entry.disabled;
      }
      if (data.kind === 'surfaceTitle') {
        const surface=surfaces.get(data.hwnd);
        if (surface) {
          if (surface.title) surface.title.textContent=data.title;
          surface.canvas.setAttribute('aria-label',data.title);
        }
      }
      if (data.kind==='ownerModalFocus' && options.testOwnerModal) {
        const surface=surfaces.get(data.hwnd);
        if (surface && !surface.child && surface.pid===data.pid && surface.tid===data.tid &&
            !surface.element.hidden && !surface.element.hasAttribute('data-dwm-cloaked'))
          surface.canvas.focus({preventScroll:true});
      }
      if (data.kind === 'windowAlpha') {
        const surface=surfaces.get(data.hwnd);
        if (surface) {
          setSurfaceAlpha(surface,data.alpha);
          if (!surface.child) surface.element.toggleAttribute('data-layered-pixels',!!data.perPixel);
        }
      }
      if (data.kind === 'windowLayout') {
        const surface=surfaces.get(data.hwnd);
        if (surface && !surface.child) surface.element.toggleAttribute('data-window-layout-rtl',data.rtl);
      }
      if (data.kind === 'windowRegion') {
        const surface=surfaces.get(data.hwnd);
        if (surface) {
          const {rects}=data;
          const path=[];
          for (let i=0;i<rects.length;i+=4) {
            const [left,top,right,bottom]=rects.slice(i,i+4);
            if (left<right && top<bottom) path.push(`M${left} ${top}H${right}V${bottom}H${left}Z`);
          }
          surface.element.style.clipPath=path.length ? `path("${path.join(' ')}")` : rects.length ? 'inset(100%)' : '';
        }
      }
      if (data.kind === 'windowStyle') {
        const surface=surfaces.get(data.hwnd);
        if (!surface || (data.pid!==undefined && (surface.pid!==data.pid || surface.tid!==data.tid))) return;
        const old=surface.style;
        surface.style=data.style;
        if (surface.child) {
          if ((data.style&0x18000000)!==0x10000000) focusChildParent(surface);
          if ((old^data.style)&0x14000000) detachChildPaint(surface);
          surface.element.hidden=!(data.style&0x10000000);
        }
        else {
          applyWindowStyle(surface,data.style);
          syncDxgiFullscreen(surface);
          if ((old^data.style)&0x20000000)
            shell({kind:'surfaceMinimized',hwnd:data.hwnd,minimized:!!(data.style&0x20000000)});
        }
        // Child surfaces are hidden instantly. Only top-level windows
        // need inert during the closing animation. Enabling a hidden child
        // must let it receive input on the next ShowWindow.
        if (surface.child) {
          surface.disabled=!!(data.style&0x08000000);
          surface.element.inert=surface.disabled;
          if (surface.disabled) surface.releaseInput?.();
        } else if (data.enabled!==undefined) {
          // An external modal dialog can disable a guest window before
          // opening and close before Windows re-enables its owner. The
          // browser then has no focus target to restore on dialog.close().
          if (!data.enabled && !surface.disabled)
            surface.restoreFocus=surface.element.contains(document.activeElement);
          surface.disabled=!data.enabled;
          surface.element.inert=surface.element.hidden || surface.disabled;
          if (surface.disabled) surface.releaseInput?.();
          else if (surface.restoreFocus) {
            surface.restoreFocus=false;
            if (document.activeElement===document.body && document.hasFocus() &&
                !surface.element.inert && !surface.element.hasAttribute('data-dwm-cloaked')) {
              surface.canvas.focus({preventScroll:true});
              if (document.activeElement===surface.canvas)
                send({kind:'activate',tid:surface.tid,hwnd:surface.hwnd});
            }
          }
        }
      }
      if (data.kind === 'dwmCloak' || data.kind === 'dwmCloakOwner') {
        const surface=surfaces.get(data.hwnd);
        if (surface) {
          if (data.kind==='dwmCloak') surface.appCloak=data.cloaked;
          else surface.owner=data.owner;
          updateCloaks();
        }
      }
      if (data.kind === 'windowAccent') {
        const element=surfaces.get(data.hwnd)?.element;
        if (element) {
          const [state,,color]=data.policy;
          if (state) element.dataset.dwmAccent=String(state);
          else delete element.dataset.dwmAccent;
          const tint=state===1 ? 1 : (color>>>24)/255;
          if (state && state!==5) element.style.setProperty('--dwm-accent-tint',
            'rgba('+(color&255)+','+((color>>>8)&255)+','+((color>>>16)&255)+','+tint+')');
          else element.style.removeProperty('--dwm-accent-tint');
        }
      }
      if (data.kind === 'dwmFrame') {
        const element=surfaces.get(data.hwnd)?.element;
        if (element) {
          const style=element.style, property='--dwm-'+data.attribute;
          if (data.attribute==='caption') {
            // DWM chooses text for a custom caption independently of the
            // system light/dark preference. COLOR_DEFAULT and COLOR_NONE
            // have no solid background to contrast against.
            if (data.value===0xffffffff || data.value===0xfffffffe) {
              delete element.dataset.dwmCaptionTone;
              style.removeProperty('--dwm-inactive-text');
            } else {
              const r=data.value&255, g=(data.value>>>8)&255, b=(data.value>>>16)&255;
              const dark=2*r+5*g+b<=8*128;
              element.dataset.dwmCaptionTone=dark ? 'dark' : 'light';
              const dim=[r,g,b].map(c=>Math.floor((3*c+(dark ? 510 : 0))/5));
              style.setProperty('--dwm-inactive-text','rgb('+dim.join(', ')+')');
            }
          }
          if (data.attribute==='no-peek-fade') {
            element.toggleAttribute('data-dwm-no-peek-fade',data.value!==0);
          } else if (data.attribute==='no-peek') {
            const disabled=data.value!==0;
            element.toggleAttribute('data-dwm-no-peek',disabled);
            shell({kind:'dwmPeekPolicy',hwnd:data.hwnd,disabled});
          } else if (data.attribute==='rtl') {
            element.toggleAttribute('data-dwm-nonclient-rtl',data.value!==0);
          } else if (data.attribute==='no-transitions') {
            element.toggleAttribute('data-dwm-no-transitions',data.value!==0);
            if (data.value) {
              // Finish only our own finite window animations; unrelated host
              // styles and the guest's client-area animation are unaffected.
              const motion=['window-open','window-close','window-resize','minimize','restore'];
              for (const animation of element.getAnimations()) {
                if (motion.includes(animation.id) && animation.playState==='running') animation.finish();
              }
            }
          } else if (data.attribute==='dark') {
            element.toggleAttribute('data-dwm-dark',data.value!==0);
          } else if (data.attribute==='corners') {
            const radius=[null,'0px','9px','5px'][data.value];
            if (radius) style.setProperty(property,radius);
            else style.removeProperty(property);
          } else if (data.value===0xffffffff) {
            style.removeProperty(property);
          } else {
            // COLORREF packs red in the least-significant byte.
            const css=data.value===0xfffffffe ? 'transparent'
              : `rgb(${data.value&255}, ${(data.value>>>8)&255}, ${(data.value>>>16)&255})`;
            style.setProperty(property,css);
          }
        }
      }
      if (data.kind === 'dwmExtendFrame') {
        const surface=surfaces.get(data.hwnd);
        const element=surface?.element;
        if (element) {
          const sheet=data.margins.some(n=>n<0), inset=!sheet && data.margins.some(Boolean);
          if (sheet || inset) element.dataset.dwmExtension=sheet ? 'sheet' : 'margins';
          else delete element.dataset.dwmExtension;
          updatePopupGlass(surface);
          element.toggleAttribute('data-extended-top',!sheet && data.margins[2]>0);
          surface.margins=sheet || inset ? data.margins : null;
          const canvas=rasterCanvas(surface);
          if (canvas.width && canvas.height) {
            putDisplayFrame(surface,surface.glassFrame ??
              canvas.getContext('2d').getImageData(0,0,canvas.width,canvas.height));
            repaintSource(data.hwnd);
          }
          const sides=['left','right','top','bottom'];
          sides.forEach((side,i)=>{
            const prop='--dwm-extension-'+side;
            if(inset) element.style.setProperty(prop,data.margins[i]+'px');
            else element.style.removeProperty(prop);
          });
        }
      }
      if (data.kind === 'compositionCommit') {
        commitComposition(data.pid,data.layers);
      }
      if (data.kind === 'surfaceResize') {
        const surface=surfaces.get(data.hwnd);
        if (!surface) return;
        const {element,canvas}=surface;
        // Child position is the outer window origin. Its canvas (and every
        // nested child) starts at the client origin reported by NCCALCSIZE.
        if (surface.child && data.frameLeft!==undefined) {
          surface.frameLeft=data.frameLeft;
          surface.frameTop=data.frameTop;
          if (surface.exStyle&0x20000) { // WS_EX_STATICEDGE
            element.style.boxShadow=data.frameLeft===2
              ? '0 0 0 1px #646464, -1px -1px 0 1px #808080, 1px 1px 0 1px white'
              : data.frameLeft===1 ? '-1px -1px #808080, 1px 1px white' : '';
          }
        }
        const left=data.x+(surface.frameLeft??0),top=data.y+(surface.frameTop??0);
        if (surface.child && (data.order || data.hideBottom || canvas.width!==data.width ||
            canvas.height!==data.height || (data.x!==undefined &&
            (element.style.left!==left+'px' || element.style.top!==top+'px')))) detachChildPaint(surface);
        if (!surface.child && data.clientCaption!==undefined) {
          if (data.clientCaption) {
            element.style.setProperty('--frame-left',data.frameLeft+'px');
            element.style.setProperty('--frame-top',data.frameTop+'px');
          }
          if (data.clientCaption!==surface.clientCaption) {
            surface.clientCaption=data.clientCaption;
            applyWindowStyle(surface,surface.style);
          }
        }
        if (data.order==='top' || data.order==='bottom') {
          if (!surface.child || surface.pid!==data.pid || surface.tid!==data.tid) return;
          if (data.show) {
            surface.style|=0x10000000;
            element.hidden=false;
          }
          if (data.order==='bottom') element.parentElement.prepend(element);
          else if (element.nextElementSibling) element.parentElement.append(element);
        }
        if (data.hideBottom) {
          if (!surface.child || surface.pid!==data.pid || surface.tid!==data.tid) return;
          surface.releaseInput?.();
          surface.style&=~0x10000000;
          element.hidden=true;
          element.parentElement.prepend(element);
        }
        if (data.x!==undefined) {
          surface.initialPosition=null;
          if (data.placementMaximized!==undefined)
            surface.syncPlacementMode?.(data.placementMaximized,data.width,data.height);
          if (!data.placementMaximized) {
            element.style.left=left+'px';
            element.style.top=top+'px';
          }
          if (canvas.width===data.width && canvas.height===data.height) {
            syncDxgiFullscreen(surface);
            return;
          }
        }
        if (legacy9Binding?.surface===surface) surface.legacy9GeometryEpoch=(surface.legacy9GeometryEpoch??0)+1;
        if (data.x===undefined) surface.applyResizeOrigin?.(data.width,data.height);
        element.style.setProperty('--client-width',data.width+'px');
        canvas.width=data.width;
        canvas.height=data.height;
        syncDxgiFullscreen(surface);
        if (surface.child) {
          element.style.width=data.width+'px';
          element.style.height=data.height+'px';
        }
        surface.glassFrame=null;
        if (surface.baseRaster) {
          surface.baseRevision=undefined;
          surface.baseRaster.width=data.width;
          surface.baseRaster.height=data.height;
        }
      }
      if (data.kind==='scrollbarState') {
        const surface=surfaces.get(data.hwnd);
        if (!surface || surface.child) return;
        surface.scrollbars??=new Map();
        let scrollbar=surface.scrollbars.get(data.bar);
        if (!scrollbar) {
          scrollbar=createGuestScrollbar(surface,data.bar,action=>
            broker.postMessage({kind:'scrollbarHit',pid:surface.pid,tid:surface.tid,hwnd:surface.hwnd,bar:data.bar,action}));
          surface.scrollbars.set(data.bar,scrollbar);
        }
        scrollbar.update(data);
      }
      if (data.kind === 'surfaceShown') {
        const surface=surfaces.get(data.hwnd);
        if (!surface) return;
        if (surface.child) {surface.element.hidden=false; return;}
        if (surface.element.hidden || surface.element.inert) showSurface(surface);
      }
      if (data.kind==='cursorImage') {
        try { cursorImage(data); } catch { cursorImages.delete(data.id); }
      }
      if (data.kind==='cursorShape') {
        for (const surface of surfaces.values()) {
          if (surface.tid===data.tid && !surface.child) surface.canvas.style.cursor=cursorStyle(data.cursor);
        }
      }
      if (data.kind==='guestWindowActivated') {
        const previous=surfaces.get(data.previous);
        const target=surfaces.get(data.hwnd);
        if (target && !target.element.hidden && !target.disabled) target.canvas.focus({preventScroll:true});
        else if (!data.hwnd && previous?.element.contains(document.activeElement)) document.activeElement.blur();
      }
      if (data.kind === 'surfaceHidden') {
        const surface=surfaces.get(data.hwnd);
        if (!surface) return;
        if (surface.child) {
          focusChildParent(surface);
          detachChildPaint(surface);
          surface.element.hidden=true;
          return;
        }
        data.hadFocus=surface.element.contains(document.activeElement);
        hideSurface(surface);
        surfaces.get(data.owner)?.canvas.focus({preventScroll:true});
      }
      if (data.kind === 'dialogControl') {
        const surface=surfaces.get(data.hwnd);
        if (!surface) return;
        const {canvas}=surface;
        const ctx=writableRaster(surface).getContext('2d');
        const {x,y,w,h,button,checkbox,checked,edit,disabled,hidden,border,readOnly,primary,text}=data.control;
        if (!canvas.dataset.dialog) {
          canvas.dataset.dialog='true';
          ctx.fillStyle='#f0f0f0';
          ctx.fillRect(0,0,canvas.width,canvas.height);
        }
        ctx.save();
        ctx.beginPath();
        ctx.rect(x,y,w,h);
        ctx.clip();
        ctx.fillStyle='#f0f0f0';
        ctx.fillRect(x,y,w,h);
        if (!hidden) {
          const push=button && !checkbox;
          if (push || (edit && border)) {
            ctx.fillStyle=push ? '#fafafa' : readOnly || disabled ? '#f0f0f0' : '#fff';
            ctx.fillRect(x,y,w,h);
            ctx.strokeStyle=disabled?'#bcbcbc':primary?'#0067c0':'#777';
            ctx.lineWidth=primary?2:1;
            const pad=ctx.lineWidth/2;
            ctx.strokeRect(x+pad,y+pad,w-2*pad,h-2*pad);
          }
          ctx.font='13px sans-serif';
          ctx.fillStyle=disabled?'#777':'#111';
          ctx.textBaseline=button?'middle':'top';
          ctx.textAlign=push?'center':'left';
          if (checkbox) ctx.fillText(checked?'☑':'☐',x,y+h/2);
          const inset=checkbox ? 18 : border ? 4 : 0;
          const label=button ? text.replace(/&(&?)/g,'$1') : text;
          let top=button?y+h/2:y+(border?3:0);
          for (const line of label.split(/\r\n?|\n/)) {
            if (top>=y+h) break;
            ctx.fillText(line,push?x+w/2:x+inset,top,Math.max(1,w-inset));
            top+=16;
          }
        }
        ctx.restore();
      }
      if (data.kind === 'imeRect') {
        const surface=surfaces.get(data.hwnd);
        if (!surface || surface.pid!==data.pid || surface.tid!==data.tid) return;
        const [left,top,right,bottom]=data.rect;
        if (right>left && bottom>top) compositionRects.set(surface.canvas,data.rect);
        else {
          compositionRects.delete(surface.canvas);
          surface.canvas.editContext?.updateSelectionBounds?.(new DOMRect());
        }
        if (document.activeElement===surface.canvas) updateCompositionBounds(surface.canvas);
        return;
      }
      if (data.kind === 'caret') {
        const previous=carets.get(data.tid);
        previous?.overlay.remove();
        carets.delete(data.tid);
        const surface=surfaces.get(data.hwnd);
        if (!surface || surface.pid!==data.pid || surface.tid!==data.tid) return;
        const {x,y,right,bottom}=data;
        if (right<=x || bottom<=y) return;
        // The caret is an overlay. Never bake it into GDI or DComp pixels.
        const overlay=document.createElement('div'), bar=document.createElement('div');
        overlay.className='execute-caret';
        Object.assign(bar.style,{left:x+'px',top:y+'px',width:(right-x)+'px',height:(bottom-y)+'px'});
        overlay.append(bar);
        surface.element.append(overlay);
        carets.set(data.tid,{surface,overlay});
      }
      if (data.kind === 'surfaceFrame') {
        const surface=surfaces.get(data.hwnd);
        if (surface) {
          const canvas=rasterCanvas(surface);
          if (canvas.width && canvas.height && canvas.width*canvas.height*4===data.pixels.length) {
            restoreChild(surface);
            putDisplayFrame(surface,new ImageData(data.pixels,canvas.width,canvas.height),data.overlay);
            paintUnclippedChild(surface);
          }
        }
      }
      if (data.kind==='surfaceFrame' || data.kind==='dialogControl' || data.kind==='surfaceResize' ||
          data.kind==='surfaceShown' || data.kind==='surfaceHidden') repaintSource(data.hwnd);
      if (data.kind === 'surfaceClosed') {
        oleDropWindows.delete(data.hwnd);
        panDirections.delete(data.hwnd);
        const surface=surfaces.get(data.hwnd);
        if (surface) {
          // DestroyWindow may retire a focused popup without hiding it first.
          // Remember its owner before removing the focused DOM element.
          data.hadFocus=!surface.child && surface.element.contains(document.activeElement);
          const owner=data.hadFocus ? surfaces.get(surface.owner) : undefined;
          releaseSurface(data.hwnd,surface);
          if (surface.child) return;
          repaintSource(data.hwnd,false);
          updateCloaks();
          if (owner && owner.pid===surface.pid && !owner.disabled && !owner.element.hidden &&
              !owner.element.inert && !owner.element.hasAttribute('data-dwm-cloaked')) {
            owner.canvas.focus({preventScroll:true});
            if (document.activeElement===owner.canvas && document.hasFocus())
              send({kind:'activate',tid:owner.tid,hwnd:owner.hwnd});
          }
        }
      }
      if (data.kind==='processClosed') {
        const owner=data.fileOwner ?? data.pid;
        options.guestFiles?.release(owner);
        options.directoryWatchHost?.releaseProcess(owner);
        delete data.fileOwner;
      }
      if (['processStarted','processClosed','surfaceClosed','surfaceHidden','surfaceShown','trayIcon','trayRemove','popup','popupClosed'].includes(data.kind)) shell(data);
      if (data.kind==='popup' && !options.onShellEvent) send({kind:'popupResult',tid:data.tid,id:0});
      if (data.kind === 'audio') {
        if (data.op===5) midiMessage(data.id,data.bytes);
        else pcm.sound(data);
      }
      if (data.kind === 'processClosed') {
        for (const dialog of fileDialogs) if (dialog.pid===data.pid) dialog.controller.abort();
        messageBoxes.closeProcess(data.pid);
        void options.d3d11?.releaseProcess(data.pid);
        for (const [hwnd,binding] of dxgiWindows) if (binding.pid===data.pid) {
          if (binding.borderless) setFullscreen(binding.surface);
          dxgiWindows.delete(hwnd);
        }
        void vulkan?.then(v=>v.release(data.pid),()=>{});
        if (options.runtimeD3D9 && legacy9Binding?.pid===data.pid) legacy9Binding=undefined;
        options.guestRegistry?.release(data.pid);
        options.guestNetwork?.release(data.pid);
        removeSurfaces(data.pid);
        pcm.stopProcess(data.pid);
      }
      if (data.kind === 'output') write(data.chunk);
      if (data.kind === 'pulmuStats' || data.kind === 'pulmuJob' || data.kind === 'pulmuPack') {
        data.group = pulmuGroup;
        options.onPulmu?.(data);
      }
      if (data.kind === 'root') data.error ? reject(Error(data.error)) : resolve(data.code);
      if (data.kind === 'drained') shutdown();
    };
    broker.onerror = e => { shutdown(); reject(Error(e.message)); };
    const filterProbe=typeof OffscreenCanvas!=='undefined' &&
      new OffscreenCanvas(1,1).getContext('2d');
    if (filterProbe) filterProbe.filter='blur(1px)';
    const canvasFilters=filterProbe?.filter==='blur(1px)';
    const filesystemFirst = Array.isArray(options.dllSearch?.filesystemFirst)
      ? options.dllSearch.filesystemFirst.filter(name => typeof name === 'string' && /^[^\\/:]+\.dll$/i.test(name))
          .map(name => name.toLowerCase())
          .filter(name => !options.d3d11 || !["d3d10.dll", "d3d11.dll", "d3d12.dll", "dxgi.dll", "d2d1.dll", "dcomp.dll"].includes(name))
      : [];
    broker.postMessage({module, serverModule:options.serverModule, files, path, screenSize, gamepadState, compositionTiming:timing.shared, canvasFilters,
      tier2:options.tier2 ?? true,tracePulmu:typeof options.onPulmu==='function',
      dataProtectionKey:options.dataProtectionKey,
      hostFilePicker:typeof options.filePicker==='function',
      openALChannels:typeof MessageChannel==="function",command:options.commandLine,cwd:options.cwd,apiSetSchema:options.apiSetSchema,packageData:options.packageData,encoding:options.encoding,codePage:options.codePage,regionalSettings:options.regionalSettings,hostFiles:!!options.guestFiles,hostShellReveal:!!options.revealFiles,hostShellRecent:!!options.updateRecentDocuments,testStorageRecent:typeof options.testStorageRecent==='function',hostStat:!!options.statFile,hostPrinter:!!options.guestPrinter,networkProvider:!!options.guestNetwork,registryProvider:!!options.guestRegistry,registryQueryPath:!!options.guestRegistry?.canQueryPath,hostDllSearch:!!options.dllSearch?.packageCandidates,filesystemFirst,runtimeVulkan:!!options.runtimeVulkan,d3d9Runtime:!!options.runtimeD3D9,d3d9FrameBudgetMs:options.d3d9FrameBudgetMs,runtimeD3D11:!!options.runtimeD3D11,d3d11Status:options.d3d11Status,testGraphicsTransfer: typeof options.testGraphicsTransfer==='function',testD3D11ReadbackFixture:options.testD3D11ReadbackFixture===true,testDxgiHwndFixture:options.testDxgiHwndFixture===true,testD3D9Fixture:options.testD3D9Fixture===true,testD3D9Index32Fixture:options.testD3D9Index32Fixture===true,testD3D9IndexStripFixture:options.testD3D9IndexStripFixture===true,testD3D9ScissorFixture:options.testD3D9ScissorFixture===true,testD3D9ViewportFixture:options.testD3D9ViewportFixture===true,testD3D9ColorWriteFixture:options.testD3D9ColorWriteFixture===true,testGraphicsSnapshots:!!options.testGraphicsSnapshots,testWineGdiMemory:options.testWineGdiMemory===true,testVisibleChildWindows:options.testVisibleChildWindows===true,testUpDownFixtureSha:options.testUpDownFixtureSha,testOwnerModal:options.testOwnerModal===true,testDwmCaptionHit:options.testDwmCaptionHit===true,testEditUser32FixtureSha:options.testEditUser32FixtureSha,testChildPositionFixture:options.testChildPositionFixture===true,testModelessDialogFixtureSha:options.testModelessDialogFixtureSha,directoryWatchPort:options.directoryWatchPort},
      options.directoryWatchPort ? [options.directoryWatchPort] : []);
  });
}

// Coalesce pointer samples and work-area changes, always delivering the final size.
function installResize(surface, sendSize) {
  const {element,canvas}=surface;
  const caption=element.querySelector('.execute-caption');
  const maximize=document.createElement('button');
  maximize.className='execute-zoom';
  caption.insertBefore(maximize,caption.lastChild);
  let start, restore, timer, pending, last, anchor, animation, restoringSize;
  function clearRestoringSize() {
    restoringSize=undefined;
    canvas.style.removeProperty('width');
    canvas.style.removeProperty('height');
  }
  surface.applyResizeOrigin=(width,height)=>{
    if (restoringSize?.width===width && restoringSize.height===height) clearRestoringSize();
    if (!anchor) return;
    const {origin}=anchor;
    if (origin.west) element.style.left=(origin.left+origin.width-width)+'px';
    if (origin.north) element.style.top=(origin.top+origin.height-height)+'px';
    if (!start && anchor.width===width && anchor.height===height) anchor=undefined;
  };
  let sentAt=-Infinity;
  function flush() {
    clearTimeout(timer);
    timer=undefined;
    if (!pending) return;
    const size=pending;
    pending=undefined;
    if (last?.width===size.width && last.height===size.height && last.maximized===size.maximized) return;
    last=size;
    sentAt=performance.now();
    sendSize(size.width,size.height,size.maximized);
  }
  // The server receives client dimensions in the two words of WM_SIZE.
  const dimension=n=>Math.min(0xffff,Math.max(1,Math.round(n)));
  function requestSize(width,height,final=false) {
    pending={width:dimension(width),height:dimension(height),maximized:element.hasAttribute("data-maximized")};
    const delay=32-(performance.now()-sentAt);
    if (final || delay<=0) flush();
    else timer??=setTimeout(flush,delay);
  }
  function dragTo(e,final=false) {
    if (!start || start.id!==e.pointerId) return;
    const dx=Math.round(e.clientX-start.x), dy=Math.round(e.clientY-start.y);
    const {west,east,north,south}=start;
    const width=dimension(start.width+(east?dx:west?-dx:0));
    const height=dimension(start.height+(south?dy:north?-dy:0));
    anchor=west||north ? {origin:start,width,height} : undefined;
    requestSize(width,height,final);
  }
  for (const edge of ['n','s','w','e','nw','ne','sw','se']) {
    const hit=document.createElement('span');
    hit.dataset.resizeEdge=edge;
    hit.setAttribute('aria-hidden','true');
    hit.onpointerdown=e=>{
      if(e.button!==0 || start || restore)return;
      const position=getComputedStyle(element);
      start={id:e.pointerId,x:e.clientX,y:e.clientY,width:canvas.width,height:canvas.height,
        left:parseFloat(position.left),top:parseFloat(position.top),west:edge.includes('w'),
        east:edge.includes('e'),north:edge.includes('n'),south:edge.includes('s')};
      last=undefined;
      e.preventDefault();
      hit.setPointerCapture(e.pointerId);
    };
    hit.onpointermove=e=>dragTo(e);
    hit.onpointerup=e=>{
      if(start?.id!==e.pointerId)return;
      dragTo(e,true);
      start=undefined;
      if(anchor?.width===canvas.width && anchor.height===canvas.height) anchor=undefined;
      canvas.focus();
    };
    hit.onlostpointercapture=()=>{flush();start=undefined;};
    element.append(hit);
  }

  function fit() {
    if (restore && !element.hidden && !element.hasAttribute('data-fullscreen'))
      requestSize(canvas.clientWidth,canvas.clientHeight);
  }
  const observer=new ResizeObserver(fit);
  function updateButton() {
    const label=restore?'Restore window size':'Maximize window';
    maximize.title=label;
    maximize.setAttribute('aria-label',label);
    maximize.dataset.control=restore?'restore':'maximize';
  }
  function setMaximized(value,place) {
    if (maximize.hidden || value===!!restore) return;
    const from=element.getBoundingClientRect();
    animation?.cancel();
    anchor=undefined;
    if (!restore) {
      restore={left:element.style.left,top:element.style.top,width:restoringSize?.width ?? canvas.width,height:restoringSize?.height ?? canvas.height};
      clearRestoringSize();
      element.style.removeProperty('left');
      element.style.removeProperty('top');
      element.setAttribute('data-maximized','');
      observer.observe(canvas);
      fit();
    } else {
      observer.disconnect();
      element.removeAttribute('data-maximized');
      element.style.left=restore.left;
      element.style.top=restore.top;
      // Keep the restored frame at its target size while the guest processes WM_SIZE.
      restoringSize=restore;
      element.style.setProperty('--client-width',restore.width+'px');
      canvas.style.width=restore.width+'px';
      canvas.style.height=restore.height+'px';
      if(canvas.width===restore.width && canvas.height===restore.height && !last?.maximized) clearRestoringSize();
      place?.();
      requestSize(restore.width,restore.height,true);
      restore=undefined;
    }
    updateButton();
    const to=element.getBoundingClientRect();
    if (to.width && to.height && animateWindow(element)) {
      animation=element.animate([
        {transformOrigin:'0 0',transform:`translate(${from.left-to.left}px,${from.top-to.top}px) scale(${from.width/to.width},${from.height/to.height})`},
        {transformOrigin:'0 0',transform:'none'}
      ],{id:'window-resize',duration:220,easing:'linear(0, .06 9%, .19 18%, .50 27%, .70 36%, .81 45%, .91 55%, .96 72%, 1)'});
    }
    canvas.focus({preventScroll:true});
  }
  surface.syncPlacementMode=(value,width,height)=>{
    clearTimeout(timer);
    timer=undefined;
    pending=anchor=undefined;
    // This geometry is already committed by the guest. The observer's first
    // notification must not echo it back as a new resize request.
    last={width,height,maximized:value};
    animation?.cancel();
    clearRestoringSize();
    if (value && !restore) {
      restore={left:element.style.left,top:element.style.top,width:canvas.width,height:canvas.height};
      element.style.removeProperty('left');
      element.style.removeProperty('top');
      element.setAttribute('data-maximized','');
      observer.observe(canvas);
    } else if (!value) {
      observer.disconnect();
      element.removeAttribute('data-maximized');
      restore=undefined;
    }
    updateButton();
  };
  surface.setMaximized=setMaximized;
  const toggle=()=>setMaximized(!restore);
  maximize.onclick=toggle;
  caption.ondblclick=e=>{if(!maximize.hidden && !e.target.closest('button'))toggle();};
  updateButton();
  return ()=>{observer.disconnect();clearTimeout(timer);animation?.cancel();};
}

function createGuestScrollbar(surface,bar,hit) {
  const {element}=surface;
  const vertical=bar===1,size=16,axis=vertical ? 'height' : 'width';
  const shell=document.createElement('div'),track=document.createElement('div'),thumb=document.createElement('div');
  shell.className='execute-guest-scrollbar';
  thumb.className='execute-guest-scroll-thumb';
  shell.dataset.scrollbar=vertical ? 'vertical' : 'horizontal';
  Object.assign(shell.style,{position:'absolute',zIndex:'2',background:'#ececec',boxSizing:'border-box',
    flexDirection:vertical ? 'column' : 'row'});
  Object.assign(track.style,{position:'relative',flex:'1',minWidth:'0',minHeight:'0'});
  Object.assign(thumb.style,{position:'absolute',background:'#8d8d8d',borderRadius:'2px',pointerEvents:'none'});
  thumb.style[vertical ? 'width' : 'height']='100%';
  let state,ratio=0,offset=0;
  const buttons=[0,1].map(action=>{
    const button=document.createElement('button');
    button.type='button';
    button.tabIndex=-1;
    button.dataset.scrollAction=String(action);
    button.setAttribute('aria-label',vertical ? (action ? 'Scroll down' : 'Scroll up') :
      (action ? 'Scroll right' : 'Scroll left'));
    button.textContent=vertical ? (action ? '▾' : '▴') : (action ? '▸' : '◂');
    Object.assign(button.style,{width:size+'px',height:size+'px',padding:'0',border:'0',flex:'none'});
    button.onpointerdown=event=>event.preventDefault();
    button.onclick=event=>{if (event.isTrusted && !(state.disabled&(1<<action))) hit(action);};
    return button;
  });
  track.append(thumb);
  track.onpointerdown=event=>{
    if (!event.isTrusted || event.button!==0 || state.disabled===3) return;
    event.preventDefault();
    const box=track.getBoundingClientRect();
    const spot=vertical ? (event.clientY-box.top)/box.height : (event.clientX-box.left)/box.width;
    if (spot<offset && !(state.disabled&1)) hit(2);
    else if (spot>offset+ratio && !(state.disabled&2)) hit(3);
  };
  shell.append(buttons[0],track,buttons[1]);
  element.append(shell);
  function layout() {
    const horizontal=element.querySelector('[data-scrollbar=horizontal]')?.style.display==='flex';
    const vert=element.querySelector('[data-scrollbar=vertical]')?.style.display==='flex';
    if (vertical) {
      Object.assign(shell.style,{right:'0',top:'0',width:size+'px',bottom:horizontal ? size+'px' : '0'});
    } else {
      Object.assign(shell.style,{left:'0',bottom:'0',height:size+'px',right:vert ? size+'px' : '0'});
    }
  }
  return {
    layout,
    update(data) {
      state=data;
      shell.style.display=data.visible ? 'flex' : 'none';
      const range=data.high-data.low+1,span=range-Math.max(1,data.page);
      ratio=Math.min(1,Math.max(0.08,data.page/range));
      offset=span>0 ? (data.pos-data.low)/span*(1-ratio) : 0;
      thumb.style[axis]=(ratio*100)+'%';
      thumb.style[vertical ? 'top' : 'left']=(offset*100)+'%';
      thumb.hidden=data.disabled===3;
      for (const [index,button] of buttons.entries()) button.disabled=!!(data.disabled&(1<<index));
      for (const scrollbar of surface.scrollbars.values()) scrollbar.layout();
    },
  };
}

function closeMenus(menu) {
  for(const group of menu.querySelectorAll('details[open]')) group.open=false;
}

// Use the native Windows caption glyphs when the host has Segoe Fluent Icons.
let captionFont;
function enableCaptionFont(caption) {
  captionFont??=document.fonts.load('10px ExecuteCaption', '\ue922').then(faces=>faces.length>0,()=>false);
  captionFont.then(available=>caption.classList.toggle('execute-native-glyphs',available));
}

function updateMenuState(item,flags) {
  item.style.fontWeight=flags&0x1000 ? 'bold' : '';
  item.dataset.checked=String(!!(flags&8));
  item.dataset.radio=String(!!(flags&0x200));
  if(item.tagName==='BUTTON') {
    item.disabled=!!(flags&3);
    item.setAttribute('role',flags&0x200?'menuitemradio':flags&8?'menuitemcheckbox':'menuitem');
    if(flags&(0x200|8)) item.setAttribute('aria-checked',String(!!(flags&8)));
    else item.removeAttribute('aria-checked');
  } else {
    item.setAttribute('aria-disabled',String(!!(flags&3)));
  }
}
