// SPDX-License-Identifier: MIT
import { pulmuPageKey } from "../../runtime/memory/page-key.mjs";
import { samePassSite } from "../../tier3/promotion/feedback.mjs";
import { pulmuExecutableWindow } from "../../runtime/memory/page-cache.mjs";

// Persist only advisory decisions. The ordinary compiler still checks
// the complete live windows and emits the same guards on a warm run.
const choiceAge=7*86400000;
const choiceNames=["path","resident","feasible","continuation","window","function"];
const choiceBudgets=["path","bounded","extended","loop","function"];
const choiceResults=["trial","slower","guard","split","prefix"];
const choiceOffset=n=>Number.isInteger(n) && n>=0 && n<4096;
const choiceNumber=n=>Number.isFinite(n) && n>=0 && n<=1e9;

function selectionInput(profile,rva,key) {
  if (typeof key!=="string" || key.length>80) return;
  const [wide,shared,pages,length]=key.split("/").map(Number);
  if (!(wide===0 || wide===1) || shared!==2 || !Number.isSafeInteger(pages) || pages<=0) return;
  const bytes=pulmuExecutableWindow(profile.file,profile.sections,rva,length);
  return !!bytes && pulmuPageKey(bytes,!!wide,BigInt(pages),shared).key===key;
}

// A nomination is relative to a file-backed page. Restrict the first
// profile format to one image. No stack data or absolute PC is written.
function selectionRecord(profile,rva,key,row) {
  if (!row || typeof key!=="string" || !Number.isInteger(row.shape) || row.shape<0 ||
      row.shape>0xffffffff || !choiceOffset(row.pc) || !Number.isSafeInteger(row.peer) ||
      row.peer<0 || row.peer>=0x100000000 || !choiceNames.includes(row.applied) ||
      !choiceBudgets.includes(row.budget) || !choiceResults.includes(row.reason) ||
      !Number.isInteger(row.facts) || row.facts<0 || row.facts>255 ||
      !choiceNumber(row.before) || !choiceNumber(row.after) ||
      !choiceNumber(row.setupMs) || !choiceNumber(row.workerMs) ||
      !choiceNumber(row.recoveryMs) || !Number.isSafeInteger(row.work) ||
      row.work<0 || row.work>0xffffffff ||
      !Number.isSafeInteger(row.visits) || row.visits<2 || row.visits>0xffffffff ||
      !Number.isInteger(row.bias) || row.bias<0 || row.bias>17 ||
      !Array.isArray(row.pages) || row.pages.length<1 || row.pages.length>8) return;
  if ((row.reason==="trial" || row.reason==="slower") &&
      (!(row.before>0) || !(row.after>0) || row.work<8192)) return;
  if (row.reason==="slower" && !(row.after>row.before*1.25)) return;
  if (row.budget==="function" ? row.applied!=="function" || !key.startsWith("0/") ||
      row.facts<48 || row.facts>51 || row.peer!==rva+row.pc || row.pages.length!==1 :
      row.budget==="loop" ? row.applied!=="window" || row.peer!==rva+row.pc :
      row.applied==="window" || ["feasible","continuation","function"].includes(row.applied) && row.budget!=="extended" ||
      row.applied==="continuation" && (row.facts&188)!==188 ||
      row.applied==="function" && (!key.startsWith("0/") || (row.facts&52)!==48) ||
      row.applied==="resident" && row.budget==="path") return;
  const pages=[], seen=new Set();
  let covers=false, primary=false;
  for (const page of row.pages) {
    if (!Array.isArray(page) || page.length!==2) return;
    const [base,input]=page;
    if (!Number.isSafeInteger(base) || seen.has(base) || !selectionInput(profile,base,input) ||
        input.split("/").slice(0,3).join("/")!==key.split("/").slice(0,3).join("/")) return;
    if (base===rva && input===key) primary=true;
    if (base===Math.floor(row.peer/4096)*4096) covers=true;
    seen.add(base);
    pages.push([base,input]);
  }
  if (!primary || !covers) return;
  const {pc,peer,shape,budget,applied,facts,bias,visits,before,after,work,setupMs,workerMs,recoveryMs,reason}=row;
  const netMs=(before-after)*work*1e-6-setupMs-recoveryMs;
  return {pc,peer,shape,budget,applied,facts,bias,visits,pages,before,after,work,setupMs,workerMs,recoveryMs,reason,netMs};
}

// Scope and executable identity come from the loader, never the CPU
// message. Use the existing profile store, with a separate namespace
// so baseline warming and code packs cannot be enabled implicitly.
export function createPulmuSelections(version,ready) {
  const pending=new Set(), available=new Set();
  const stamp=profile=>"passes/1/"+profile.scope;
  const name=(rva,key)=>rva+"/"+key;
  const count=n=>Number.isInteger(n) && n>=0 && n<=255;
  const remember=(page,row)=>{
    const id=row.pc+"/"+row.peer;
    page.rows.delete(id);
    if (page.rows.size>=16) page.rows.delete(page.rows.keys().next().value);
    page.rows.set(id,row);
  };
  let timer;
  async function load(profile) {
    const records=await profile.cache.profiles?.(stamp(profile));
    if (!Array.isArray(records)) return;
    let deadline=performance.now()+4;
    for (const record of records.slice(0,2048)) {
      if (record?.version!==version || !Array.isArray(record.rows) || record.rows.length>16) continue;
      const {key,rva}=record;
      if (typeof key!=="string" || key.length>80 || !Number.isInteger(rva) ||
          rva<0 || rva>=0x100000000 || rva%4096) continue;
      const id=name(rva,key);
      if (profile.choices.has(id) || profile.choices.size>=2048) continue;
      const page={profile,key,rva,rows:new Map()};
      for (const row of record.rows) {
        if (!Number.isFinite(row?.at) || Math.abs(Date.now()-row.at)>choiceAge ||
            !count(row.wins) || !count(row.losses)) continue;
        const value=selectionRecord(profile,rva,key,row);
        if (value) remember(page,{...value,wins:row.wins,losses:row.losses,at:row.at});
      }
      if (page.rows.size) {
        profile.choices.set(id,page);
        available.add(key);
        ready(key);
      }
      if (performance.now()>=deadline) {
        await new Promise(resolve=>setTimeout(resolve,0));
        deadline=performance.now()+4;
      }
    }
  }
  async function flush() {
    clearTimeout(timer);
    timer=undefined;
    const groups=new Map();
    for (const {profile,key,rva,rows} of pending) {
      const {cache}=profile;
      if (!groups.has(cache)) groups.set(cache,[]);
      groups.get(cache).push([[stamp(profile),rva,key],{version,key,rva,rows:[...rows.values()]}]);
    }
    pending.clear();
    await Promise.allSettled([...groups].map(async ([cache,rows])=>cache.learn(rows)));
  }
  function covered(size,row) {
    return row.pages.every(([base,key])=>base+Number(key.split("/")[3])<=size);
  }
  function note({profile,rva,size},key,data) {
    if (!profile?.cache?.learn || !Number.isSafeInteger(data?.peer) ||
        !Array.isArray(data.pages) || data.pages.length>8) return;
    const pages=[];
    for (const page of data.pages) {
      if (!Array.isArray(page) || page.length!==2 || !Number.isSafeInteger(page[0])) return;
      pages.push([rva+page[0],page[1]]);
    }
    const row=selectionRecord(profile,rva,key,{...data,pages,peer:rva+data.peer});
    if (!row || !covered(size,row)) return;
    const id=name(rva,key), map=profile.choices;
    let page=map.get(id);
    if (!page) {
      if (map.size>=2048) return;
      map.set(id,page={profile,key,rva,rows:new Map()});
    }
    const prior=page.rows.get(row.pc+"/"+row.peer);
    const same=prior && prior.budget===row.budget && prior.applied===row.applied &&
      prior.facts===row.facts && samePassSite(prior,row);
    const win=row.reason==="trial" && row.netMs>0;
    const loss=row.reason!=="trial" || row.after>row.before;
    const wins=Math.min(255,(same?prior.wins:0)+Number(win));
    const losses=Math.min(255,(same?prior.losses:0)+Number(loss));
    remember(page,{...row,wins,losses,at:Date.now()});
    pending.add(page);
    timer ??= setTimeout(flush,250);
  }
  function query({profile,rva,size},key) {
    const page=profile.choices.get(name(rva,key));
    if (page) return [...page.rows.values()].filter(row=>covered(size,row)).map(row=>({...row,peer:row.peer-rva,
      pages:row.pages.map(([base,key])=>[base-rva,key])}));
  }
  return {load,note,query,flush,available};
}
