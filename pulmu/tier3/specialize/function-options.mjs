// SPDX-License-Identifier: MIT

// A larger graph can reuse each preceding version when proof fails.
export const pulmuCyclePasses = Object.freeze(["spine", "fork", "checked", "deferred", "deep", "complete", "reuse", "offset", "translations", "resident", "comparisons", "stamps", "pinned", "publish", "fields", "regions", "writes", "feasible", "restore", "ranges", "continuation", "intervals"]);

// Bits 24..31 of the compiler request. The broker, caller and code
// generator must agree on which graph is valid for the selected layout.
export function pulmuFunctionBits(mode, hotPath, callLoop, page=false) {
  if (!mode) return 0;
  const count=typeof mode==="string" && mode.startsWith("count-");
  const emit=count ? 2 : 1;
  switch (count ? mode.slice(6) : mode) {
    case true: return hotPath || page ? 1 : 0;
    case "count": return !count && (hotPath || page) ? 2 : 0;
    case "loop": return hotPath ? 4 | emit : 0;
    case "local": return hotPath ? 8 | 4 | emit : 0;
    case "retry": return hotPath ? 16 | 8 | 4 | emit : 0;
    default: {
      // Verified calls have cumulative edge budgets even before
      // branch samples justify selecting a weighted path.
      const i=pulmuCyclePasses.indexOf(count ? mode.slice(6) : mode);
      // State 2 consumes the loop's own pages. Its unused page bit
      // extends the pass index above the three high request bits.
      // The next seven passes use the nonzero high bits with an
      // otherwise unused combination of page and state.
      if (i>=16) return (callLoop || hotPath) && i<23 ? ((i-15)<<5) | emit : 0;
      const region=hotPath && pulmuCyclePasses[i]==="regions";
      return (callLoop || region) && i>=0 ? ((i & 7) << 5) | ((i & 8) >> 1) | 16 | emit : 0;
    }
  }
}

// The CPU sends one analysis budget to the compiler. Decoded IR and
// the actual path determine which proof to attempt. Only a successful
// proof can change the emitted code. A profile is never a guard.
const pulmuBudgets = ["", "path", "bounded", "extended", "loop", "function"];

export function pulmuPassBudget(plan) {
  return plan?.version===1 && typeof plan.reason==="string" && plan.reason.length>0 ?
    Math.max(0,pulmuBudgets.indexOf(plan.budget)) : 0;
}

export function pulmuPassRequest({longMode,callLoop,hotPath,loopBody,visits,independent}) {
  // A cold entry is not a reason to compile its entire containing
  // function. A hot inner loop may qualify on its own counter.
  if (!(visits>=2)) return;
  if (independent) return longMode ? undefined : {version:1,budget:"function",reason:"repeated-entry"};
  if (loopBody) return longMode ? {version:1,budget:"loop",reason:"repeated-backedge"} : undefined;
  if (longMode) return hotPath ? {version:1,budget:"path",reason:"observed-transfer"} : undefined;
  if (callLoop || hotPath) return {version:1,budget:"extended",
    reason:callLoop ? "observed-call" : "weighted-path"};
}

// Private call groups use an ordered list: the shared callee,
// then each calling block. The compiler derives the continuations.
// They never share a cache key with ranked paths or a page job.
export const pulmuCallPolicies=Object.freeze(["dispatch","call","return","values","live","flags","simd","x87","hold","stack","pages","budget","exit","adaptive","lazy","cold","words","reals","inline","bounds","slots","sparse"]);

export function adaptivePulmuCall(mode) {
  return mode==="adaptive" || mode==="lazy" || mode==="cold" || mode==="words" || mode==="reals" || inlinePulmuCall(mode);
}

export function inlinePulmuCall(mode) {
  return mode==="inline" || mode==="bounds" || mode==="slots" || mode==="sparse";
}

// Guarded indirect calls have one caller and at most two predicted targets.
// The prediction must never enable the fixed-target inline transforms.
function validIndirectCall(job) {
  if(job.callPrefix || job.callRoots!==undefined || job.callChain!==undefined)return false;
  if(job.indirectCall==="pair")return job.directCalls==="return" && job.entries?.length===3 &&
    typeof job.entries[1]==="bigint" && (job.entries[1]<0n || job.entries[1]>=4096n) &&
    typeof job.entries[2]==="bigint" && job.entries[2]!==job.entries[0] &&
    job.entries[2]>=0n && job.entries[2]<4096n;
  return job.indirectCall===true && job.entries?.length===2 &&
    ["dispatch","call","return","values","live","adaptive"].includes(job.directCalls);
}

function validCallChain(job) {
  return job.callChain===true && !job.callPrefix && job.callRoots===undefined &&
    ["dispatch","return","live"].includes(job.directCalls) &&
    job.entries?.length>=3 && job.entries.length<=5;
}

// Relative block visits on the callee page, rounded once per request.
// Only relative frequency matters above the initial evidence floor.
// Canonical order keeps equivalent profiles in the same worker cache.
export function pulmuInlineHeat(votes,offset) {
  const start=votes.get(offset)?.visits;
  if(!start || start<8 || votes.size>128)return;
  const scale=Math.max(1,start/256);
  const rows=[...votes].sort(([a],[b])=>a-b);
  return BigUint64Array.from(rows,([pc,{visits,size}])=>
    BigInt(pc+Math.max(1,Math.round(Math.min(visits,start)/scale))*4096+size*2**26));
}

function validInlineHeat(job) {
  const heat=job.inlineHeat;
  if(heat===undefined)return true;
  if(!inlinePulmuCall(job.directCalls) || !(heat instanceof BigUint64Array) ||
      !heat.length || heat.length>128)return false;
  let previous=-1,head=false;
  for(const word of heat) {
    const offset=Number(word&4095n),visits=Number(word>>12n&16383n);
    if(offset<=previous || !visits || visits>256 || !(word>>26n) || word>>34n)return false;
    if(BigInt(offset)===job.entries?.[0] && visits>=8)head=true;
    previous=offset;
  }
  return head;
}

export function validPulmuCalls(job) {
  if(!validInlineHeat(job))return false;
  if(job.indirectCall!==undefined && !validIndirectCall(job))return false;
  if (job.callChain!==undefined && !validCallChain(job)) return false;
  const {windows,entries,callPrefix,callRoots}=job;
  if (callRoots!==undefined && (!callPrefix || !Number.isInteger(callRoots) ||
      callRoots<2 || callRoots>4 || !(entries?.length>callRoots))) return false;
  if (callPrefix!==undefined && callPrefix!==true) return false;
  if (callPrefix && (!(entries?.length>=3 && entries.length<=34) ||
      typeof entries[1]!=="bigint" || entries[1]>>12n===0n ||
      entries.slice(2).some(pc=>typeof pc!=="bigint" || pc>>12n!==entries[1]>>12n))) return false;
  return pulmuCallPolicies.includes(job.directCalls) && job.tier==="tier3" &&
    job.shared===2 && job.atomicEpoch===true && typeof job.longMode==="boolean" &&
    windows?.length>0 && windows.length<=8 && windows[0].delta===0n &&
    entries?.length>=2 && (callPrefix || entries.length<=5) && entries[0]>=0n && entries[0]<4096n &&
    entries.every(pc=>typeof pc==="bigint") && new Set(entries).size===entries.length &&
    job.edges?.length===0 && !job.advice && !job.weights && !job.hotPath && !job.pairCount &&
    !job.callLoop && !job.loopBody && !job.fpFunctions && !job.passPlan && !job.installed;
}

// Adaptive code still has one concrete convention per shared body.
// Validate both the request identity and the selected ABI. The five
// counts describe the full live signature before any narrowing.
export function pulmuCallChoice(module) {
  const rows=WebAssembly.Module.customSections(module,"pulmu:choice");
  if (rows.length!==1 || rows[0].byteLength!==7) return;
  const [version,mode,inputs,results,typedInputs,typedResults,kept]=new Uint8Array(rows[0]);
  if (version!==1 || mode<3 || mode>9 || inputs>22 || results>22 ||
      typedInputs>48 || typedResults>48 || kept>86) return;
  const sections=WebAssembly.Module.customSections(module,"pulmu:abi");
  if (mode<5) {
    if (sections.length) return;
  } else {
    if (sections.length!==1) return;
    const contract=new Uint8Array(sections[0]);
    const format=mode<7 ? mode-4 : mode===9 ? 4 : 3;
    if (contract[0]!==format || contract.length<9) return;
    if (mode>5 && (inputs>2 || results>1 || typedInputs>2 || typedResults>1 || kept>2)) return;
  }
  const decision={version,applied:pulmuCallPolicies[mode-1],inputs,results,typedInputs,typedResults,kept};
  const clones=WebAssembly.Module.customSections(module,"pulmu:inline");
  if(clones.length) {
    if(clones.length!==1 || clones[0].byteLength!==5)return;
    const [kind,blocks,steps,exits,confidence]=new Uint8Array(clones[0]);
    if(kind!==1 || !blocks || blocks>12 || steps<blocks || steps>44 ||
        exits>2*blocks || confidence<75 || confidence>100)return;
    decision.inline={blocks,steps,exits,confidence};
  }
  return decision;
}

// Reply labels are signed displacements relative to the callee page.
// The policy and tracing bit are part of the executable receipt.
export function validPulmuCallResult(request,module,starts) {
  const pair=request.indirectCall==="pair";
  const count=pair?1:request.callPrefix?(request.callRoots??1):request.entries.length-1;
  if (starts?.length!==(request.callPrefix?count+2:2*count+1) ||
      starts[0]!==request.entries[0]) return false;
  // The first three positions are target, public PC and continuation.
  // Aliases are other public entries of the very same sending function.
  if (request.callPrefix) for (let i=1;i<=count;++i) {
    if (starts[i===1?1:i+1]!==request.entries[i]) return false;
  }
  if (request.indirectCall!==undefined &&
      (!validIndirectCall(request) || starts[1]!==request.entries[1])) return false;
  if (request.callChain!==undefined) {
    if (!validCallChain(request)) return false;
    for (let i=1;i<=count;++i) if(starts[2*i-1]!==request.entries[i]) return false;
    const abi=WebAssembly.Module.customSections(module,"pulmu:abi");
    if (request.directCalls==="dispatch" ? abi.length!==0 :
        abi.length!==1 || abi[0].byteLength!==1+4*(count+2) || new Uint8Array(abi[0])[0]!==7) return false;
  }
  const sections=WebAssembly.Module.customSections(module,"pulmu:calls");
  if (sections.length!==1 || sections[0].byteLength!==(pair?36:request.indirectCall?28:4))return false;
  if (request.indirectCall) {
    const receipt=new DataView(sections[0]),width=request.longMode?64:32;
    for(let i=0;i<(pair?4:3);++i) {
      const label=receipt.getBigUint64(4+8*i,true);
      if(BigInt.asIntN(width,label)!==(i===3?request.entries[2]:starts[i]))return false;
    }
  }
  const [version,mode,sites,counters]=new Uint8Array(sections[0]);
  return version===(pair?6:request.indirectCall?5:request.callChain?4:request.callRoots?3:request.callPrefix?2:1) && pulmuCallPolicies[mode-1]===request.directCalls &&
    count===sites && counters===(request.countPasses?count*2:0) &&
    (!adaptivePulmuCall(request.directCalls) || !!pulmuCallChoice(module)) &&
    (inlinePulmuCall(request.directCalls) || !WebAssembly.Module.customSections(module,"pulmu:inline").length);
}

// Disjoint from manual experiments and unprofiled, shared page jobs.
// The same validation is used on both sides of the compiler broker.
export function validPulmuPlan(job) {
  const budget=pulmuPassBudget(job.passPlan);
  if (!budget || job.tier!=="tier3" || !job.windows?.length || job.shared!==2 ||
      job.fpFunctions || !job.atomicEpoch) return false;
  if (budget===5) return job.longMode===false && !job.loopBody && !job.callLoop && !job.hotPath &&
    job.windows.length===1 && job.windows[0].delta===0n && job.entries?.length===1 &&
    typeof job.entries[0]==="bigint" && job.entries[0]>=0n && job.entries[0]<4096n &&
    job.edges?.length===0 && !job.weights && !job.advice;
  if (budget===4) return !!(job.longMode && job.loopBody===true &&
    !job.hotPath && !job.callLoop && job.windows.length===1 &&
    job.entries.length===1 && !job.edges.length && job.weights?.length===1);
  return !job.loopBody && (budget===1 || !job.longMode) &&
    !!(job.hotPath || (job.callLoop && !job.longMode));
}

// Check the generated receipt against the request when installing a
// worker result. The code uses the usual public PC and deopt ABI.
export function pulmuPassResult(module,plan) {
  const sections=WebAssembly.Module.customSections(module,"pulmu:passes");
  if (sections.length!==1 || sections[0].byteLength!==5) return;
  const [version,budget,facts,attempt,actual]=new Uint8Array(sections[0]);
  if (version!==1 || !budget || budget!==pulmuPassBudget(plan) ||
      (actual && actual!==attempt && !(attempt===21 && actual===18))) return;
  const mode=n=>n===0 ? "path" : n===128 && budget===4 ? "window" :
    n===64 && ((budget===3 && (facts&52)===48) || (budget===5 && facts>=48 && facts<=51)) ? "function" :
    budget===3 && n===21 && (facts&188)===188 ? "continuation" :
    budget===3 && n===18 ? "feasible" : (budget===2 || budget===3) && n===10 ? "resident" : undefined;
  const tried=mode(attempt),applied=mode(actual);
  if (!tried || !applied || (budget===4 && applied!=="window") || (budget===5 && applied!=="function")) return;
  return {version,budget:plan.budget,reason:plan.reason,tried,applied,facts,
    reads:!!(facts&1),writes:!!(facts&2),closed:!!(facts&4),call:!!(facts&8),
    returns:!!(facts&16),x87:!!(facts&32),multipleCalls:!!(facts&64),graph:!!(facts&128)};
}
