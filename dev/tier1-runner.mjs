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

export function prepare({image,source,tier}) {
  const module=new WebAssembly.Module(image);
  const sections=WebAssembly.Module.customSections(module,"execute.pulmu");
  equal(sections.length,1,"Expected one embedded Pulmu compiler");
  const cpuCompiler=new WebAssembly.Module(sections[0]);
  // Force the same initial threshold on both sides. The normal adapter
  // increases it with each baseline request, which a direct Tier 2 run
  // never makes. Only change this benchmark's in-memory copy.
  if (tier===0) {
    const mode="longMode: !compat, tier: 1,";
    equal(source.split(mode).length,2,"Unknown Pulmu adapter");
    source=source.replace(mode,"longMode: !compat, tier: 0,");
  } else if (tier!==undefined) {
    check(tier===1 || tier===2);
    const mode="longMode: !compat, tier: 1,", warm="warmup, follow:";
    for (const marker of [mode,warm]) equal(source.split(marker).length,2,"Unknown Pulmu adapter");
    source=source.replace(mode,"longMode: !compat, tier: "+tier+",").replace(warm,"warmup: 48, follow:");
  }
  const [run,create]=new Function(source+"\nreturn [runExecutable,RPC_THREAD_CREATE]")();
  return {module,cpuCompiler,run,create,tier};
}

export async function launch({module,cpuCompiler,run,create,tier=1},file,libraries,detail,withPeer,broker) {
  const slices=[];
  let core,stats;
  const execution={attach(c){core=c;},beginMapping:noop,endMapping:noop,
    release:noop,acquire:noop,checkpoint:noop};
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
  const timing={bindCycles:noop,pause:noop,elapsed:now,
    resume() {
      if (peer && !slices.length) {
        Object.assign(processOptions,peer);
        try { equal(core.CreateThread(0n,0n,core.pc(),0n,4,0n),BigInt(peerHandle)); }
        finally { delete processOptions.request; delete processOptions.registerThread; }
        check(registered);
      }
      slices.push({ms:now(),charged:Number(core.threadInstructionCharge())});
    },
  };
  const jit={
    baseline:broker?.baseline, pages:broker?.pages,
    hasNotifications:broker?.hasNotifications??(()=>false),
    traceCpu:detail ? event=>{if (event.final) stats=event;} : undefined,
  };
  const processOptions={cpuCompiler,libraries,jit,execution,timing};
  const begin=now();
  const exit=await run(module,file,noop,processOptions);
  const end=now();
  equal(exit,42);
  const charged=Number(core.threadInstructionCharge());
  check(charged>0 && slices.length);
  if (detail) {
    check(stats);
    // A fixed Tier 2 policy still repairs persistent split operands and
    // failed guards with a local baseline. Charge those entries separately
    // and reject any unrelated baseline, including one with zero retirements.
    const repairs=stats.entries.filter(e=>e.cache==="repair");
    const repairRetired=repairs.reduce((n,e)=>n+e.retired,0n);
    if (repairs.length) {
      check(stats.repairs>0n,"Unexpected repair without a recorded guard or split");
      check(repairs.every(e=>e.tier==="tier1"),"Unexpected repair tier");
    }
    // The engine handles INT3 with a Tier 1 builtin and verified service
    // thunks with a Tier 3 builtin. Neither is generated benchmark code.
    const thunks=stats.entries.filter(e=>e.cache==="host");
    check(thunks.every(e=>e.tier==="tier1" || e.tier==="aot"),"Unexpected host tier");
    const hostRetired=thunks.reduce((n,e)=>n+e.retired,0n);
    const hostEntries=thunks.reduce((n,e)=>n+e.calls,0n);
    const serviceRetired=thunks.reduce((n,e)=>e.tier==="aot" ? n+e.retired : n,0n);
    equal(stats.precompiledRetired,serviceRetired,"Unexpected DLL pack");
    const jitRetired=stats.retired-hostRetired;
    if (!broker?.pages?.promotions) {
      equal(stats.tier2Retired,tier===2 ? jitRetired-repairRetired : 0n,
        "Tier 2 retirement differs from JIT retirement excluding repairs");
      check(stats.entries.every(e=>e.tier==="tier"+tier || e.cache==="host" ||
        (tier===2 && e.cache==="repair")),"Unexpected translation tier");
    }
    const retired=Number(jitRetired);
    return {charged,modules:stats.installed,calls:Number(stats.calls-hostEntries),retired,baseline:stats.baseline,
      repairRetired:Number(repairRetired),tier2Retired:Number(stats.tier2Retired),misses:Number(stats.misses),repairs:Number(stats.repairs),
      transfers:stats.transfers,trials:stats.entries.filter(e=>e.trial).map(e=>({rva:e.rva,...e.trial})),
      hostCalls:Number(stats.builtinCalls),hostRetired:Number(hostRetired),outsideJit:charged-retired};
  }
  return sliceTimings(slices,charged,begin,end);
}

export function sliceTimings(slices,charged,begin,end) {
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
