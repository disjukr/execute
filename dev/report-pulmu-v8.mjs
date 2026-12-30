// SPDX-License-Identifier: MIT
// Windows x64 V8 disassembly and --prof ticks. All addresses reported to
// the caller are relative to a named function, never process addresses.
import {createReadStream,readFileSync} from "node:fs";
import {createInterface} from "node:readline";
import {join} from "node:path";
import {createHash} from "node:crypto";

function check(ok,message) {
  if (!ok) throw Error(message);
}

function instructions(text,bytes) {
  const rows=[];
  let origin;
  for (const line of text.split("\n")) {
    const m=/^(?:0x)?([a-f0-9]{8,16})\s+([a-f0-9]+)\s+([a-f0-9]+)\s+(?:REX\.W )?(\S+)\s*(.*)$/i.exec(line);
    if (!m) continue;
    const [,address,delta,code,op,operands]=m;
    const pc=parseInt(address,16),offset=parseInt(delta,16);
    origin??=pc;
    check(Number.isSafeInteger(pc) && pc===origin+offset && offset<bytes &&
          (!rows.length || offset>rows.at(-1).offset),"Inconsistent V8 instruction address");
    const args=operands.split(/\s{2}/)[0];
    const target=op.startsWith("j") && /<\+0x([\da-f]+)>/i.exec(operands);
    rows.push({offset,op,args,size:code.length/2,ticks:0,target:target?parseInt(target[1],16):undefined});
  }
  check(rows.length && rows[0].offset===0,"No recognizable V8 instructions");
  return {origin,rows};
}

// Identify only memory bounds checks with an explicit wide constant
// immediately feeding the compare. Protected operations remain separate.
function blocks(rows,bytes,protectedOffsets) {
  const leaders=new Set([0]);
  const stack=/\[rbp-0x([\da-f]+)\]/i;
  for (let i=0;i<rows.length;i++) {
    const {op,target}=rows[i];
    if (target!==undefined) leaders.add(target);
    if (/^(?:j\w+|ret\w*|int3|ud2)$/.test(op) && i+1<rows.length) leaders.add(rows[i+1].offset);
  }
  const result=[];
  for (const [i,row] of rows.entries()) {
    const {op,args,offset}=row;
    if (leaders.has(offset)) result.push({offset,ops:[]});
    result.at(-1).ops.push(row);
    const slot=stack.exec(args);
    if (slot && !op.startsWith("lea")) {
      if (args.startsWith("[rbp-") && /^(?:v?mov|pop)/.test(op)) row.store=slot[1];
      else row.load=slot[1];
    }
    if (protectedOffsets.has(offset)) row.protected=true;
    if (op==="cmpq" && i && i+1<rows.length && /^j(?:nc|ae|a|c|b|be)$/.test(rows[i+1].op)) {
      const before=rows[i-1];
      const base=/^(\w+),(?:0x)?([\da-f]{9,16})$/i.exec(before.args);
      if (before.op==="movq" && base && args.split(",").includes(base[1]) &&
          Math.abs(parseInt(base[2],16)-2**34)<=0x10000) row.bound=true;
    }
  }
  for (const [i,block] of result.entries()) block.end=result[i+1]?.offset??bytes;
  return result;
}

export function disassembly(text,label,index) {
  const tiers=[];
  for (const section of text.replaceAll("\r","").split("--- WebAssembly code ---").slice(1)) {
    const body=section.split("--- End code ---")[0];
    if (body.match(/^name: (.+)$/m)?.[1]!==label) continue;
    check(Number(body.match(/^index: (\d+)$/m)?.[1])===index,"Wrong V8 function index");
    const compiler=body.match(/^compiler: (\w+)$/m)?.[1];
    const bytes=Number(body.match(/^Instructions \(size = (\d+)\)/m)?.[1]);
    const slots=Number(body.match(/Safepoints \(stack slots = (\d+)/)?.[1]);
    check((compiler==="Liftoff" || compiler==="TurboFan") && bytes>0,"Missing V8 compiler or body size");
    const protectedOffsets=new Set();
    for (const line of body.split("Protected instructions:")[1]?.split("\n\n")[0].split("\n")??[]) {
      const at=/^\s*([a-f0-9]+)\s*$/i.exec(line);
      if (at) protectedOffsets.add(parseInt(at[1],16));
    }
    const {origin,rows}=instructions(body.split("\n\n")[0],bytes);
    // A source entry can pinpoint a checked memory access or call.
    // Do not extrapolate the mapping to adjacent arithmetic or blocks.
    const sources=new Map();
    for (const line of body.split("Source positions:")[1]?.split("\n\n")[0].split("\n")??[]) {
      const at=/^\s*([a-f0-9]+)\s+(\d+)(?:\s+statement)?\s*$/i.exec(line);
      if (at) sources.set(parseInt(at[1],16),Number(at[2]));
    }
    // On x64 V8 records the displacement byte of a near call.
    // Ignore stub calls and unrelated numeric targets.
    const localCalls=new Set();
    for(const line of body.split("RelocInfo")[1]?.split("\n")??[]) {
      const at=/^\s*(?:0x)?([a-f0-9]+)\s+internal wasm call\s*$/i.exec(line);
      if(at)localCalls.add(parseInt(at[1],16)-origin-1);
    }
    for (const row of rows) {
      row.wasm=sources.get(row.offset);
      if (row.op==="call" && row.size===5 && localCalls.has(row.offset)) row.internal=true;
    }
    tiers.push({label,compiler,bytes,slots,origin,rows,blocks:blocks(rows,bytes,protectedOffsets)});
  }
  check(tiers.length,"No V8 disassembly for "+label);
  return tiers;
}

export function classify(ops) {
  const count=fn=>ops.reduce((n,op)=>n+Number(Boolean(fn(op))),0);
  const writes=new Set(ops.flatMap(r=>r.store?[r.store]:[]));
  return {instructions:ops.length,bytes:ops.reduce((n,r)=>n+r.size,0),
    samples:ops.reduce((n,r)=>n+r.ticks,0),
    conditional:count(r=>/^j(?!mp)/.test(r.op)),jumps:count(r=>r.op==="jmp"),
    calls:count(r=>r.op==="call"),indirectCalls:count(r=>r.op==="call" && !/^(?:0x)?[\da-f]{8,}$/i.test(r.args)),
    stackWrites:count(r=>r.store),stackReads:count(r=>r.load),
    readWrittenSlots:new Set(ops.flatMap(r=>writes.has(r.load)?[r.load]:[])).size,
    selfMoves32:count(r=>r.op==="movl" && /^(\w+),\1$/.test(r.args)),
    pageShifts:count(r=>/^shr[ql]$/.test(r.op) && /,(?:10|12)$/.test(r.args)),
    explicitBounds:count(r=>r.bound),protectedAccess:count(r=>r.protected),
    popcounts:count(r=>r.op.includes("popcnt")),conversions:count(r=>r.op.match(/cvt[lq]?si2ss/)),
    // x86 ordinary loads of atomic values can be plain MOV. Count
    // only the instructions that explicitly synchronize here.
    locked:count(r=>r.op==="lock" || /^(?:xchg|cmpxchg)/.test(r.op)),
    bitMoves:count(r=>/^v?mov[dq]$/.test(r.op) && /xmm/.test(r.args) &&
      !r.args.includes("[") && !/^xmm\d+,xmm/.test(r.args)),
    scalarMath:count(r=>/^v?(?:add|sub|mul|div)ss$/.test(r.op))};
}

function atOffset(rows,off) {
  let lo=0,hi=rows.length;
  while (lo+1<hi) {
    const mid=(lo+hi)>>1;
    if (rows[mid].offset>off) hi=mid;
    else lo=mid;
  }
  return rows[lo];
}

// Match only flat PC samples. A tick inside an imported helper does not
// prove that the caller's next instruction executed. Block coverage is a
// sampled subset, not an estimate of dynamic instruction counts.
export async function attachTicks(tiers,lines) {
  const active=new Set(),helpers=new Map(),samples=new Map();
  const labels=new Set(tiers.map(t=>t.label));
  for await (const line of lines) {
    if (line.startsWith("code-creation,")) {
      const [,,,,address,size,label,,state]=line.split(",",9);
      const origin=Number(address);
      helpers.delete(origin);
      const aux=/^(pulmuCycle_\w+)_aux(\d+)$/.exec(label);
      if (aux && labels.has(aux[1])) {
        helpers.set(origin,{end:origin+Number(size),label:aux[1],index:Number(aux[2]),state});
      }
      for (const tier of tiers) if (tier.origin===Number(address)) {
        if (label===tier.label) active.add(tier);
        else active.delete(tier);
      }
    } else if (line.startsWith("code-delete,")) {
      const origin=Number(line.split(",")[1]);
      helpers.delete(origin);
      for (const t of active) if (t.origin===origin) active.delete(t);
    } else if (line.startsWith("tick,")) {
      const address=Number(line.slice(5,line.indexOf(",",5)));
      for (const [start,h] of helpers) {
        if (address<start || address>=h.end) continue;
        const key=h.label+"#"+h.index+"#"+h.state;
        if (!samples.has(key)) samples.set(key,{label:h.label,index:h.index,optimized:h.state==="*",samples:0});
        ++samples.get(key).samples;
      }
      for (const tier of active) {
        const offset=address-tier.origin;
        if (offset>=0 && offset<tier.bytes) ++atOffset(tier.rows,offset).ticks;
      }
    }
  }
  return [...samples.values()];
}

// Only count a proven x64 qword store of a register made while
// preparing this call and a matching load in its straight-line return
// sequence. Exclude outgoing pushes, older slots and multi-value results
// that only appear after CALL. Stop at an ambiguous stack write. This
// lower bound need not identify every value spilled by the allocator.
function callMoves(before,after) {
  const slots=new Map(),savedReloads=[];
  const gpr="r(?:[abcd]x|[sd]i|[89]|1[0-5])";
  const move=new RegExp("^"+gpr+","+gpr+"$");
  const save=new RegExp("^\\[rbp-0x([0-9a-f]+)\\],("+gpr+")$");
  const load=new RegExp("^("+gpr+"),\\[rbp-0x([0-9a-f]+)\\]$");
  const clobber=({op,args})=>args.startsWith("[rbp") && !/^(cmp|test|push)/.test(op);
  let registerMoves=0;
  for(const row of before) {
    const store=row.op==="movq" && save.exec(row.args);
    if(store && !(parseInt(store[1],16)&7))
      slots.set(parseInt(store[1],16),{save:row.offset,from:store[2]});
    else if(clobber(row)) slots.clear();
    else if((row.op==="movq" || row.op==="movl") && move.test(row.args)) ++registerMoves;
  }
  for(const row of after) {
    if(clobber(row))break;
    const read=row.op==="movq" && load.exec(row.args);
    if(!read)continue;
    const slot=parseInt(read[2],16);
    if(slots.has(slot)) {
      savedReloads.push({slot,...slots.get(slot),reload:row.offset,to:read[1]});
      slots.delete(slot);
    }
  }
  return {registerMoves,savedReloads};
}

// V8 source positions are relative to the beginning of the Wasm
// body (including its local declarations). A call position can point
// at the first argument move. Require one internal relocation before
// the next source position or branch in that same basic block.
export function directSites(bytes,index,tier) {
  const first=WebAssembly.Module.imports(new WebAssembly.Module(bytes)).filter(t=>t.kind==="function").length;
  let pos=8;
  function word() {
    let value=0;
    for(let shift=0;shift<35 && pos<bytes.length;shift+=7) {
      const c=bytes[pos++];
      value+=(c&127)*2**shift;
      if(c<128)return value;
    }
    throw Error("Invalid Wasm word");
  }
  function body() {
    while(pos<bytes.length) {
      const section=bytes[pos++],length=word(),end=pos+length;
      if(section===10) {
        const count=word();
        for(let i=0;i<count;i++) {
          const size=word();
          if(i+first===index)return {start:pos,end:pos+size};
          pos+=size;
        }
      }
      pos=end;
    }
    throw Error("Unknown Wasm function index");
  }
  const {start,end}=body(),sites=[];
  for(const {ops} of tier.blocks) {
    for(let i=0;i<ops.length;i++) {
      const source=ops[i].wasm;
      if(source===undefined || start+source>=end || bytes[start+source]!==0x10)continue;
      pos=start+source+1;
      const target=word();
      if(target<first || pos>end)continue;
      let j=i;
      while(j+1<ops.length && ops[j+1].wasm===undefined)++j;
      const sequence=ops.slice(i,j+1),calls=sequence.filter(r=>r.op==="call");
      if(calls.length!==1 || !calls[0].internal)continue;
      const before=sequence.slice(0,sequence.indexOf(calls[0]));
      const {stackReads,stackWrites}=classify(before);
      sites.push({source,target,offset:calls[0].offset,stackReads,stackWrites,
        ...callMoves(before,sequence.slice(before.length+1)),
        pushes:before.filter(r=>r.op==="push").length,setup:before.length});
    }
  }
  return sites;
}

export async function reportV8(dir,proof) {
  const path=file=>join(dir,file);
  const text=readFileSync(path("v8.txt"),"utf8");
  const functions=proof.inspection.map(({label,index,sha256,done})=>{
    check(/^pulmuCycle_\w+$/.test(label),"Unexpected V8 function name");
    const wasm=readFileSync(path("wasm/"+label.slice("pulmuCycle_".length)+".wasm"));
    check(createHash("sha256").update(wasm).digest("hex")===sha256,"Wasm identity mismatch");
    const tiers=disassembly(text,label,index);
    const optimized=tiers.findLast(t=>t.compiler==="TurboFan");
    const calls=optimized && directSites(wasm,index,optimized);
    return {label,index,sha256,done,tiers,...(calls?.length && {directSites:calls})};
  });
  const lines=createInterface({input:createReadStream(path("profile.log")),crlfDelay:Infinity});
  const helpers=await attachTicks(functions.flatMap(fn=>fn.tiers),lines);
  for (const fn of functions) {
    const optimized=fn.tiers.findLast(t=>t.compiler==="TurboFan");
    check(optimized,"TurboFan was not observed for "+fn.label);
    const hit=optimized.blocks.filter(b=>b.ops.some(r=>r.ticks));
    fn.helpers=helpers.filter(h=>h.label===fn.label);
    fn.covered=classify(hit.flatMap(b=>b.ops));
    fn.blocks=hit.map(({offset,end,ops})=>({offset,end,...classify(ops)})).sort((a,b)=>b.samples-a.samples);
    fn.sites=hit.map(({offset,ops})=>({
      offset,sources:ops.filter(r=>r.wasm!==undefined).map(r=>[r.offset,r.wasm,r.op]),
      ticks:ops.filter(r=>r.ticks).map(r=>[r.offset,r.ticks,r.op]),
    }));
    fn.tiers=fn.tiers.map(t=>({compiler:t.compiler,codeBytes:t.bytes,slots:t.slots,...classify(t.rows)}));
  }
  return {engine:proof.engine,arch:proof.arch,sha256:proof.sha256,functions};
}
