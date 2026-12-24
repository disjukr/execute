// SPDX-License-Identifier: MIT
// This runner executes the same PE inside a Node process or a dedicated
// Chrome worker. Keep messaging and asset loading outside the timed slice.
const noop=()=>{};
const now=()=>performance.now();

function check(value,message="Tier 1 assertion failed") {
  if (!value) throw Error(message);
}

function equal(actual,expected,message="Unexpected result") {
  if (actual!==expected) throw Error(message+" (got "+actual+", expected "+expected+")");
}

export function prepare({image,standalone,source,tier}) {
  const module=new WebAssembly.Module(image);
  const sections=WebAssembly.Module.customSections(module,"execute.pulmu");
  equal(sections.length,Number(standalone),"Unexpected CPU");
  const cpuCompiler=standalone ? new WebAssembly.Module(sections[0]) : undefined;
  // Force the same initial threshold on both sides. The normal adapter
  // increases it with each baseline request, which a direct Tier 2 run
  // never makes. Only change this benchmark's in-memory copy.
  if (tier!==undefined) {
    check(standalone && (tier===1 || tier===2));
    const mode="longMode: !compat, tier: 1,", warm="warmup, follow:";
    for (const marker of [mode,warm]) equal(source.split(marker).length,2,"Unknown Pulmu adapter");
    source=source.replace(mode,"longMode: !compat, tier: "+tier+",").replace(warm,"warmup: 48, follow:");
  }
  const [run,create]=new Function(source+"\nreturn [runExecutable,RPC_THREAD_CREATE]")();
  return {module,cpuCompiler,run,create,tier};
}

export async function launch({module,cpuCompiler,run,create,tier=1},file,libraries,probe,withPeer,broker) {
  const pending=new Map(),slices=[];
  let core,stats,modules=0,bytes=0,calls=0,handbacks=0;
  const execution={attach(c){core=c;},beginMapping:noop,endMapping:noop,
    release:noop,acquire:noop,checkpoint:noop};
  const timing={bindCycles:noop,resume:noop,pause:noop,elapsed:now};
  // Register a suspended peer in each real process so the measured
  // thread uses shared memory. No second worker or scheduling noise.
  let registered=false;
  const peerHandle=0x480, peerId=237;
  const peer=withPeer ? {
    registerThread({tid}) {
      equal(tid,peerId);
      check(!registered);
      registered=true;
    },
    request({op,handle}) {
      equal(op,create);
      equal(handle,1,"Expected a suspended thread");
      return {status:0,values:[peerHandle,peerId]};
    },
  } : undefined;
  // One producer and one subscriber. Publication already queues its
  // module, so a following request for that generation needs no reply.
  if (broker) broker.receive=message=>pending.set(message.slot,message);
  const jit={
    baseline:broker?.baseline,
    pages:broker?.pages,
    publish({slot,generation,bytes:code}) {
      check(!cpuCompiler);
      bytes+=code.length;
      if (broker) return broker.send({kind:"jitCompile",slot,generation,bytes:code},[code.buffer]);
      pending.set(slot,{generation,module:new WebAssembly.Module(code)});
    },
    request:noop,
    retire({slot,generation}) {
      if (broker) return broker.send({kind:"jitRetire",slot,generation});
      pending.set(slot,null);
    },
    hasNotifications:broker?.hasNotifications??(()=>false),
    traceCpu:probe && cpuCompiler ? event=>{if (event.final) stats=event;} : undefined,
    install(c) {
      if (peer && !slices.length) {
        // Keep normal standalone DLL resolution and teardown intact.
        Object.assign(processOptions,peer);
        try { equal(c.CreateThread(0n,0n,c.pc(),0n,4,0n),BigInt(peerHandle)); }
        finally { delete processOptions.request; delete processOptions.registerThread; }
        check(registered);
      }
      slices.push({ms:now(),charged:Number(c.threadInstructionCharge())});
      if (!pending.size) return;
      const table=c.jitTable;
      const versions=new BigUint64Array(c.memory.buffer,Number(c.jitVersions()),table.length);
      for (const [slot,entry] of pending) {
        let target=null;
        if (entry) {
          const env={memory:c.memory,table:c.__indirect_function_table};
          const f=new WebAssembly.Instance(entry.module,{env}).exports.f;
          // Only the extra diagnostic run crosses JS for each kwemu entry.
          function observe(...args) {
            const result=f(...args);
            ++calls;
            if ((result&255n)<64n) ++handbacks;
            return result;
          }
          target=probe ? new WebAssembly.Instance(probe,{env:{observe}}).exports.f : f;
          ++modules;
        }
        table.set(slot,target);
        versions[slot]=entry?.generation??0n;
      }
      pending.clear();
    },
  };
  const processOptions={cpuCompiler,libraries,jit,execution,timing};
  const begin=now();
  const exit=await run(module,file,noop,processOptions);
  const end=now();
  equal(exit,42);
  equal(core.pulmuRetired?.()??0n,0n,"Unexpected legacy optimization");
  const charged=Number(core.threadInstructionCharge());
  check(charged>0 && slices.length);
  if (probe) {
    if (!cpuCompiler) return {charged,modules,bytes,calls,handbacks};
    check(stats);
    if (!broker?.pages?.promotions) {
      equal(stats.tier2Retired,tier===2 ? stats.retired-stats.precompiledRetired : 0n);
      check(stats.entries.every(e=>e.tier==="tier"+tier || e.cache==="host"));
    }
    // The adapter also uses the AOT counter for verified service thunks.
    const thunks=stats.entries.filter(e=>e.cache==="host");
    const hostRetired=thunks.reduce((n,e)=>n+e.retired,0n);
    const hostEntries=thunks.reduce((n,e)=>n+e.calls,0n);
    equal(stats.precompiledRetired,hostRetired,"Unexpected DLL pack");
    const retired=Number(stats.retired-hostRetired);
    return {charged,modules:stats.installed,calls:Number(stats.calls-hostEntries),retired,baseline:stats.baseline,
      tier2Retired:Number(stats.tier2Retired),misses:Number(stats.misses),repairs:Number(stats.repairs),
      transfers:stats.transfers,trials:stats.entries.filter(e=>e.trial).map(e=>({rva:e.rva,...e.trial})),
      hostCalls:Number(stats.builtinCalls),hostRetired:Number(hostRetired),outsideJit:charged-retired};
  }
  // Sample at normal slice boundaries. Exclude startup and shutdown from
  // the middle rate and omit the estimate for short or sparse programs.
  const first=slices[0].ms;
  const middle=slices.filter(s=>s.charged>=charged*.15 && s.charged<=charged*.85);
  const a=middle[0],b=middle.at(-1);
  const ns=middle.length>=3 && b.charged-a.charged>=charged*.4
    ? (b.ms-a.ms)*1e6/(b.charged-a.charged) : null;
  // Time between ordinary CPU checkpoints, including the final partial
  // slice. Reuse the existing samples so the timed path stays identical.
  const gaps=slices.map(({ms},i)=>(slices[i+1]?.ms ?? end)-ms).sort((a,b)=>a-b);
  return {charged,setupMs:first-begin,executionMs:end-first,totalMs:end-begin,middleNs:ns,
    slices:gaps.length,p95SliceMs:gaps[Math.ceil(gaps.length*.95)-1],maxSliceMs:gaps.at(-1)};
}
