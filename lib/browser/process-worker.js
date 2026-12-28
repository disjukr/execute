onmessage = async ({data}) => {
  // The desktop can be closed while the browser is fetching the worker's
  // dependencies. Report startup failures to the broker that owns the launch.
  try {
    importScripts('process-services.js','threads.js','pe.js','api-set-schema.js','run.js');
  } catch (error) {
    postMessage({kind:'exit',code:0xc0000142,error:String(error)});
    close();
    return;
  }
  // Only consecutive synchronous draws can take the direct wake.
  // A queued notification or presentation must reach the server first.
  let consecutiveDraw=false;
  let drew=false;
  function send(message,transfers) {
    const signal=data.drawSignal;
    if (consecutiveDraw && signal && Atomics.compareExchange(signal,0,1,0)===1)
      Atomics.notify(signal,0,1);
    consecutiveDraw=false;
    postMessage(message,transfers);
  }
  const baseline = createPulmuBaselineClient(send, !!data.pageIndex);
  const pages = data.pageIndex ? createPulmuPageClient(data.pageIndex, send, data.pagePromotions, data.pageHeat) : undefined;
  const notifications = new Int32Array(data.jitNotifications);
  function receive(update) {
    if (update.kind === 'pulmuBaseline') baseline.receive(update);
    else if (update.kind === 'pulmuPages') pages?.receive(update);
  }
  onmessage = ({data:update}) => {
    try {
      if (update.kind === 'pulmuBatch') {
        for (const item of update.items) receive(item);
      } else receive(update);
    } finally {
      Atomics.sub(notifications,0,1);
    }
  };
  const updates=data.audioUpdates && createOpenALUpdates(data.audioUpdates);
  const waits = data.tracePulmu ? pulmuWaits(updates) : undefined;
  const jit = {
    pages, baseline,
    traceCpu: waits?.sample,
    hasNotifications() { return Atomics.load(notifications,0) > 0; },
  };
  const userTime=new BigUint64Array(data.userTime);
  let readCycles;
  // Charge active emulation slices. Broker and mapping waits pause accounting.
  let activeStart,totalActive=data.waitResult ? Number(Atomics.load(userTime,0))/10000 : 0;
  const timing={
    waits,
    bindCycles(read) { readCycles=read; },
    elapsed() { return totalActive + (activeStart === undefined ? 0 : performance.now()-activeStart); },
    resume(active=true) { if (active) activeStart=performance.now(); },
    pause() {
      if (readCycles) Atomics.store(userTime,1,readCycles());
      if (activeStart===undefined) return false;
      totalActive+=performance.now()-activeStart;
      activeStart=undefined;
      Atomics.store(userTime,0,BigInt(Math.floor(totalActive*10000)));
      return true;
    },
  };
  const execution = new ProcessExecution(data.tid,timing,data.suspended);
  const mailbox = new Int32Array(data.mailbox);
  const drawHeader=data.drawSlot && new Uint32Array(data.drawSlot,0,3);
  const drawBytes=data.drawSlot && new Uint8Array(data.drawSlot,12);
  const keyGeneration = new Int32Array(data.keyGeneration);
  const keyState = new Uint8Array(data.mailbox,24,256);
  const keyStamp = new Int32Array(data.mailbox,24+256,1);
  const windowGeneration = new Int32Array(data.windowGeneration);
  let generation = Atomics.load(windowGeneration,0);
  let foreground,foregroundStamp,fixedDraw;
  const procedures = new Map(), owners = new Map(), userData = new Map();
  function refreshWindows() {
    const version=Atomics.load(windowGeneration,0);
    if (generation!==version) {
      generation=version;
      fixedDraw=undefined;
      procedures.clear();
      owners.clear();
      userData.clear();
    }
  }
  function fullHwnd(hwnd) {
    // Low-word aliases may resolve to a different object after handle reuse.
    return (hwnd>>>16) && (hwnd>>>16)!==0xffff;
  }
  // Ask the broker for a process-bound audio port on first use. Only
  // copied samples, numeric arguments and reply buffers cross this port.
  // The first synchronous command establishes ownership. Position
  // and velocity may then publish to the process FIFO. Reads, controls,
  // other setters and full-queue transfers still wait for completion.
  let audioPort,audioStatus;
  function audioRequest(message) {
    if (!audioPort) {
      const {port1,port2}=new MessageChannel();
      audioPort=port1;
      audioStatus=new Int32Array(new SharedArrayBuffer(waits?8:4));
      send({kind:'openALConnect',port:port2,status:audioStatus},[port2]);
    }
    if (Atomics.exchange(audioStatus,0,-1)===-2) {
      Atomics.store(audioStatus,0,-2);
      return;
    }
    audioPort.postMessage(message,message.bytes ? [message.bytes.buffer] : []);
  }
  const released=Symbol('idle worker');
  // A pool thread that has already woken is likely to be reused. Keep its
  // worker warm through short bursts. Neither interval changes Wine's wait.
  const parkAfter=250,releaseAfter=data.waitResult ? 10000 : 1000;
  function request(message,retainMapping=false,waitKind=0) {
    // Only synchronous object operations that cannot wait for host or guest
    // work can run while the caller holds the guest mapping writer lease.
    // A section slice retains the reader lease protecting its cached
    // translations. A slice ends before the next syscall or writer.
    const sectionSlice=message.op==='sectionBegin' || message.op==='sectionEnd';
    // A page fault copies an immutable snapshot under the caller's
    // existing lease, which can be a reader or a writer.
    if (message.op==='libraryPage' && !retainMapping) throw Error('Missing page-in lease');
    if (retainMapping && message.op!=='libraryPage' && (sectionSlice ? execution.mappingDepth!==0 : (message.op!=='windowProcedure' &&
                          message.op!=='upDownFixtureSend' && !isMappingLockedRPC(message.op)) ||
                          !execution.mappingDepth))
      throw Error('Invalid mapping-locked request');
    if (sectionSlice && reuseSectionLease(data.sectionPermit,message)) return {status:0};
    // A synchronous broker wait may retain a mapping reader. Let other
    // CPUs enter while the request is pending.
    if (sectionSlice || message.op==='libraryPage') execution.releaseCpuLease?.();
    // Only scalar GetKeyState synchronizes with the desktop. Keep bulk
    // reads and consuming GetAsyncKeyState queries on the Wine paths.
    if (message.op==='getKeyboardState' && message.key!==undefined &&
        keyStamp[0]===Atomics.load(keyGeneration,0))
      return {status:0,values:[keyState[message.key]]};
    // The broker publishes a single D3D11 target for this process. It
    // still validates the full transfer after we snapshot the guest bytes.
    if (message.op==='graphicsTestCheckTarget' && !message.legacy9 &&
        message.copySource===undefined && message.volume===undefined && message.resource>0 && data.drawTarget &&
        Atomics.load(data.drawTarget,0)===message.resource)
      return {status:0};
    // A fixed-function draw always uses the same validated payload sizes.
    // Remember only the owner's permission to snapshot the bytes. The
    // broker still validates every draw and the live target on submission.
    const checkDraw=message.op==='graphicsTestCheckTarget' && message.legacy9 && message.legacyCommand===23;
    if (checkDraw) {
      refreshWindows();
      if (fixedDraw && fixedDraw.resource===message.resource && fixedDraw.hwnd===message.hwnd)
        return fixedDraw.result;
    } else if (fixedDraw && message.op==='graphicsTestTransfer' && message.legacy9 &&
               (message.command===1 || message.command===6 || message.command===7)) fixedDraw=undefined;
    const readData=message.op==='windowUserData' && !message.action && fullHwnd(message.hwnd);
    if (readData) {
      refreshWindows();
      const previous=userData.get(message.hwnd);
      if (previous) return previous;
    }
    // Enable both batches only for a thread using both services.
    // The broker keeps handling independent drawing one message at a time.
    if (message.op==='openAL' && message.command===13 && drew && updates && audioPort &&
        Atomics.load(audioStatus,0)>=0 && updates.publish(message,audioPort)) {
      Atomics.store(data.drawSignal,1,1);
      return {status:0};
    }
    const active=timing.pause();
    const waitStart=waits?.start();
    if (message.op==='openAL' && data.openALChannels) {
      audioRequest(message);
      execution.release();
      while (Atomics.load(audioStatus,0)===-1) Atomics.wait(audioStatus,0,-1);
      const status=Atomics.load(audioStatus,0);
      waits?.end('openAL',waitStart,undefined,message,status>=0?audioStatus[1]:0);
      execution.acquire();
      timing.resume(active);
      return {status:status<0 ? 0xa004 : status};
    }
    let direct=false;
    Atomics.store(mailbox,0,0);
    if (typeof message.op==='number' && objectOperation(message.op)) {
      // There is only one synchronous request per worker. The broker
      // reads both words before publishing its reply into these slots.
      mailbox[2]=message.handle;
      mailbox[3]=message.timeout;
      send(message.op);
    } else if (drawBytes && message.bytes?.buffer===drawBytes.buffer) {
      // A fixed-function draw can also reuse its slot after the reply.
      if (message.op!=='graphicsTestTransfer' || !message.legacy9 || message.command!==23 ||
          message.width || message.height || message.color || message.bytes.byteOffset!==12 ||
          (message.bytes.length!==1808 && message.bytes.length!==1904))
        throw Error('Invalid D3D9 draw slot');
      drawHeader[0]=message.resource;
      drawHeader[1]=message.hwnd;
      drawHeader[2]=message.bytes.length;
      const signal=data.drawSignal;
      if (consecutiveDraw && signal && Atomics.compareExchange(signal,0,1,2)===1) {
        direct=true;
        Atomics.notify(signal,0,1);
      }
      else postMessage('d3d9Draw');
      consecutiveDraw=true;
    } else send({kind:'request', message},(message.op==='fileWrite' || message.op==='fileMapWrite' ||
      message.op==='graphicsTestTransfer' || message.op==='vulkan' || message.op==='videoCodec' ||
      message.op==='networkOperation' || message.op==='guestPrint' || message.op==='openAL' || message.op==='clipboard') && message.bytes ? [message.bytes.buffer] : []);
    if (!retainMapping) execution.release();
    // Long broker waits leave many suspended threads in a large app.
    // Drop only reconstructible compiler state once the worker is idle.
    // The broker still owns the guest timeout and the sticky reply flag.
    if (!retainMapping && jit.park && !Atomics.load(mailbox,0) &&
        Atomics.wait(mailbox,0,0,parkAfter)==='timed-out') {
      jit.park();
      if (waitKind && !audioPort && !execution.mappingDepth &&
          Atomics.wait(mailbox,0,0,releaseAfter-parkAfter)==='timed-out') {
        postMessage({kind:'releaseWorker',waitKind});
        throw released;
      }
    }
    while (!Atomics.load(mailbox,0)) Atomics.wait(mailbox,0,0);
    const status = mailbox[1] >>> 0;
    waits?.end('broker',waitStart,message.op,message,mailbox[2],direct);
    if (sectionSlice && status===0xc000004b) {
      // The broker has already retired this guest thread.
      execution.release();
      throw ProcessExecution.peerStopped;
    }
    if (!status && message.op === RPC_PROCESS_TERMINATE) Atomics.store(execution.state,2,data.tid);
    if (!retainMapping) execution.acquire();
    timing.resume(active);
    const result={status, values:Uint32Array.from(mailbox.subarray(2,6))};
    if (message.op==='graphicsTestTransfer' && message.legacy9) {
      if (status) fixedDraw=undefined;
      if (data.drawSignal) {
        if (status || message.command===1 || message.command===6 || message.command===7) {
          drew=false;
          Atomics.store(data.drawSignal,1,0);
        } else if (message.command===23) drew=true;
      }
    }
    if (checkDraw && !status && generation===Atomics.load(windowGeneration,0))
      fixedDraw={resource:message.resource,hwnd:message.hwnd,result};
    if (readData && !status && generation===Atomics.load(windowGeneration,0))
      userData.set(message.hwnd,result);
    return result;
  }
  try {
    const code = await runExecutable(data.module,data.file,chunk => send({kind:'output',chunk:chunk.slice()}), {
      ...data, execution, request, jit, timing, drawBytes, registerThread(thread) { send({kind:'spawnThread',thread}); },
      workerWait:data.releaseIdle ? (wait,kind)=>request(wait,false,kind).status : undefined,
      waitNetwork(epoch,ms) {
        const active=timing.pause();
        execution.release();
        const waitStart=waits?.start();
        try {
          return Atomics.wait(data.networkState,0,epoch|0,ms===0xffffffff ? Infinity : ms)==='timed-out' ? 10060 : 0;
        } finally {
          waits?.end('network',waitStart);
          execution.acquire();
          timing.resume(active);
        }
      },
      getAMD64Imports() {
        if (typeof amd64Imports==='undefined') importScripts('amd64-imports.js');
        return amd64Imports;
      },
      getI386Imports() {
        if (typeof wow64Imports==='undefined') importScripts('wow64-imports.js');
        return wow64Imports;
      },
      keyState,
      audio(event) { send({kind:"audio",...event},event.bytes ? [event.bytes.buffer] : []); },
      surface: {
        sizes:new Map(), unredirected:new Set(),
        setRedirection(hwnd,exStyle) {
          if (exStyle&0x200000) this.unredirected.add(hwnd); // WS_EX_NOREDIRECTIONBITMAP
          else this.unredirected.delete(hwnd);
        },
        registerClass(name,proc,ansi,attestedFixture) { return request({op:'registerClass',name,proc,ansi,attestedFixture}).values[0]; },
        open(title,width,height,name,menu,style,exStyle,owner,x,y,childId) {
          const response=request({op:'windowOpen',title,width,height,name,menu,style,exStyle,owner,x,y,childId});
          if (response.status) return response.values[1] ? {error:response.values[1]} : 0;
          const hwnd=response.values[0];
          this.sizes.set(hwnd,width*height*4);
          this.setRedirection(hwnd,exStyle);
          return hwnd;
        },
        openVisibleChild(parent,title,name,id,x,y,width,height,style,exStyle,profile) {
          const response=request({op:'windowOpenVisibleChildFixture',parent,title,name,id,x,y,width,height,style,exStyle,profile});
          if (response.status) return 0;
          const hwnd=response.values[0];
          this.sizes.set(hwnd,width*height*4);
          return hwnd;
        },
        positionChildFixture(hwnd,action,position) {
          const reply=request({op:'windowPositionFixture',hwnd,action,position});
          if (!reply.status && action===CHILD_POSITION_COMMIT) this.sizes.set(hwnd,reply.values[2]*reply.values[3]*4);
          return reply;
        },
        positionWindow(hwnd,action,position) {
          const reply=request({op:'windowPosition',hwnd,action,position});
          if (!reply.status && [WINDOW_POSITION_COMMIT,WINDOW_POSITION_MAXIMIZE,WINDOW_POSITION_RESTORE,
              WINDOW_POSITION_COMMIT_HIDE_BOTTOM,WINDOW_POSITION_COMMIT_SHOW_TOP,
              WINDOW_POSITION_COMMIT_SHOW_BOTTOM,WINDOW_POSITION_COMMIT_FRAME,
              WINDOW_POSITION_COMMIT_TOP,WINDOW_POSITION_COMMIT_BOTTOM].includes(action))
            this.sizes.set(hwnd,reply.values[2]*reply.values[3]*4);
          return reply;
        },
        menuState(address,flags,replacement,hwnd) { send({kind:'menuState',address,flags,replacement,hwnd}); },
        control(hwnd,control) { send({kind:'dialogControl',hwnd,control}); },
        commitComposition(layers) { return request({op:"compositionCommit",layers}); },
        present(hwnd,pixels,overlay) { send({kind:'surfaceFrame',hwnd,pixels,overlay},[pixels.buffer]); },
        call(hwnd,command,arg,margins) {
          // A poll at the current sequence has no records to consume. Only
          // the owning process shares this counter. New input, overflow and
          // all subscription changes still go through the server.
          if (command===GUI_DIRECT_INPUT && (arg>>>0) && (arg>>>0)!==0xffffffff &&
              (arg>>>0)===(Atomics.load(data.inputSequence,0)>>>0))
            return {status:0,values:[arg,0,0,0]};
          if (command===GUI_QUERY_INPUT_WINDOW && !hwnd && arg===WINDOW_INPUT_FOREGROUND) {
            const stamp=Atomics.load(keyGeneration,0);
            if (stamp===foregroundStamp) return foreground;
            const reply=request({op:'windowRequest',hwnd,command,arg});
            if (!reply.status && stamp===Atomics.load(keyGeneration,0)) {
              foreground=reply;
              foregroundStamp=stamp;
            }
            return reply;
          }
          if ((command===GUI_GET_WNDPROC || command===GUI_QUERY_WINDOW_THREAD) && fullHwnd(hwnd)) {
            refreshWindows();
            const cache=command===GUI_GET_WNDPROC ? procedures : owners;
            const previous=cache.get(hwnd);
            if (previous) return previous;
            const reply=request({op:'windowRequest',hwnd,command,arg,margins});
            if (!reply.status && (command===GUI_GET_WNDPROC || !reply.values[0]))
              cache.set(hwnd,reply);
            return reply;
          }
          const reply=request({op:'windowRequest',hwnd,command,arg,margins});
          if (!reply.status && (command===GUI_RESIZE || command===GUI_RESIZE_MAXIMIZED))
            this.sizes.set(hwnd>>>0,(arg&65535)*(arg>>>16)*4);
          if (!reply.status && command===GUI_WRITE_WINDOW_EXSTYLE && !reply.values[0])
            this.setRedirection(hwnd>>>0,reply.values[2]);
          if (!reply.status && command===GUI_RELEASE_WINDOW) {
            this.sizes.delete(hwnd>>>0);
            this.unredirected.delete(hwnd>>>0);
          }
          return reply;
        }

      },
      ready(serviceMemory) {
        // Keep the child in the startup wait while its creator supplies
        // initial state. This never runs guest instructions before resume.
        let reply=request({op:'ready'});
        while (reply.status===0xc0) {
          const status=serviceMemory(reply.values[0],reply.values[1]);
          reply=request({op:'childMemoryDone',status});
        }
        if (reply.status) throw Error('Wine process initialization failed');
      }
    });
    postMessage(code === undefined ? {kind:'threadDone'} : {kind:'exit',code});
    execution.release();
  } catch (e) {
    if (e !== ProcessExecution.peerStopped && e !== released)
      postMessage({kind:'exit',code:e.ntstatus ?? 0xc0000142,error:String(e)});
  }
  close();
};

// Timing is local to one process worker. Record completed waits by operation,
// without retaining message bodies, file names, handles or shared buffers.
function pulmuWaits(updates) {
  const totals = new Map();
  return {
    start() { return performance.now(); },
    end(kind, started, op, packet, micros, direct) {
      const ms = performance.now() - started;
      const label = kind === "broker" ? kind + "/" + op : kind;
      const key = totals.size >= 256 && !totals.has(label) ? "other" : label;
      let row = totals.get(key);
      if (!row) totals.set(key, row = {operation:key, calls:0, ms:0, maxMs:0});
      ++row.calls;
      row.ms += ms;
      row.maxMs = Math.max(row.maxMs, ms);
      // Both D3D9 and the direct OpenAL port return a scalar status.
      // Attribute only completed calls. Host service time is part of
      // the wait and uses the remote endpoint's own monotonic clock.
      const audio=kind==="openAL";
      if (!audio && !(op==="graphicsTestTransfer" && packet?.legacy9)) return;
      const command=packet.command;
      if (!Number.isInteger(command) || command<1 || command>(audio?24:27)) return;
      // OpenAL source setters and queries share a small enum range.
      // Never retain a source identifier, audio data or a reply buffer.
      const param=audio && (command===13 || command===14) &&
        Number.isInteger(packet.param) && packet.param>=0x1001 && packet.param<=0x1029 ? packet.param : undefined;
      const commands=row.commands??=[];
      let cost=commands.find(r=>r.command===command && r.param===param);
      if (!cost) {
        cost={command,param,calls:0,ms:0,serviceCalls:0,serviceMs:0};
        commands.push(cost);
      }
      cost.calls++;
      cost.ms+=ms;
      if (direct) cost.signals=(cost.signals??0)+1;
      if (micros>0) {
        cost.serviceCalls++;
        cost.serviceMs+=(micros-1)/1000;
      }
    },
    sample(event) {
      if (event.entries && totals.size) {
        const audio=totals.get("openAL");
        if (audio && updates) audio.updates=updates.stats();
        event.hostWaits = Array.from(totals.values());
      }
      postMessage(event);
    },
  };
}
