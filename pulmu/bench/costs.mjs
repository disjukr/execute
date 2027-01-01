// SPDX-License-Identifier: MIT
// Counterfactuals for a frozen, private recording. These functions have
// no installation API. Regenerate the selected module locally, witness
// all inputs, then check the whole CPU frame and heap after every run.
import {execFileSync} from "node:child_process";
import {mkdtempSync,readFileSync,writeFileSync,rmSync,rmdirSync} from "node:fs";
import {join} from "node:path";
import {tmpdir} from "node:os";
import {assemble,directMemory} from "./cycle.mjs";
import {sameState} from "./replay.mjs";

const check=(ok,message)=>{ if (!ok) throw Error(message); };
const integer=(word,bits)=>BigInt.asUintN(bits,word);
const cases={
  19872:"(f32.convert_i64_s (local.get 1))",
  19584:"(f32.convert_i32_s (i32.wrap_i64 (local.get 1)))",
  18721:"add",18722:"sub",18723:"mul",
};

function floating(code) {
  const op=cases[code];
  check(op,"Unexpected guest FP operation");
  const asFloat=n=>"(f32.reinterpret_i32 (i32.wrap_i64 (local.get "+n+")))";
  const expr=op.startsWith("(")?op:"(f32."+op+" "+asFloat(1)+" "+asFloat(3)+")";
  return '(func $simple'+code+' (param i32 i64 i64 i64 i64 i64) (result i64) '+
    '(i64.extend_i32_u (i32.reinterpret_f32 '+expr+')))';
}

// The return flags of a scalar operation can be omitted only on the
// recorded inputs where every such flag was already sticky. Check the
// actual helper, including conversions of upper lanes that happen to be 0.
function fpProbe(fp,stats) {
  const definitions=Object.keys(cases).map(k=>floating(k)+' (export "'+k+'" (func $simple'+k+'))');
  const simple=new WebAssembly.Instance(new WebAssembly.Module(assemble(
    "(module "+definitions.join("\n")+")"))).exports;
  return (code,x,xh,y,yh,ctrl)=>{
    const op=~code;
    check(Object.hasOwn(cases,op) && ctrl===0x1fa0n,"Expected masked scalar single precision");
    const result=fp(code,x,xh,y,yh,ctrl);
    const bits=integer(result,32);
    check(simple[op](code,x,xh,y,yh,ctrl)===bits && (integer(result,64)>>32n & ~(32n<<16n))===0n,
      "Independent FP operation or sticky status mismatch");
    stats[op]=(stats[op]??0)+1;
    return result;
  };
}

export function disassemble(wasm) {
  // wasm2wat reads standard input as text on Windows.
  const dir=mkdtempSync(join(tmpdir(),"pulmu-cycle-"));
  const path=join(dir,"cycle.wasm"),out=join(dir,"cycle.wat");
  let raw;
  try {
    writeFileSync(path,wasm,{flag:"wx"});
    // WABT indents every instruction to its control depth. A repair
    // can print more than 8 MiB even from a 280 KiB module.
    execFileSync("wasm2wat",[path,"--enable-threads","--enable-memory64","--enable-tail-call",
      "--generate-names","-o",out],{windowsHide:true});
    raw=readFileSync(out,"utf8");
  } finally {
    rmSync(out,{force:true});
    rmSync(path,{force:true});
    rmdirSync(dir);
  }
  return raw.trimEnd().split(/\r?\n/).map(x=>x.trim());
}

function decode(wasm) {
  const lines=disassemble(wasm);
  const first=lines.findIndex(x=>x.startsWith("(func $f "));
  const last=lines.findIndex(x=>/^\(func \$f\d+ /.test(x));
  check(first>0 && last>first && lines.at(-1)==='(export "f" (func $f)))',
    "Unrecognized WABT cycle layout");
  const code=lines.slice(first,last);
  const rewrite=(body,imports=[],helpers=[])=>assemble([...lines.slice(0,first),...imports,
    ...body,...lines.slice(last,-1),...helpers,lines.at(-1)].join("\n"));
  const moves=new Map();
  let current;
  for (const line of lines.slice(last)) {
    if (line.startsWith("(func ")) current="call "+line.split(" ")[1];
    if (line==="return_call $env.m2)") moves.set(current,"load");
    if (line==="return_call $env.m6)") moves.set(current,"store");
  }
  return {code,rewrite,moves};
}

function movesLikeSlowAccess(code,i) {
  return /^call \$f\d+$/.test(code[i+4]);
}

// Match fp_normal and the inclusive leaf_inputs interval. The lower bound is
// exclusive of the smallest normal for products and quotients. The
// range variant narrows one or both ends for downstream operations.
// A stack span or a 64-bit exponent check must not count as binary32.
export function binary32Check(code,i) {
  // Typed leaves take the absolute value before reading the bits.
  // Older recordings and fp_normal mask the sign in an i64 instead.
  const typed=code[i]==="i32.gt_u";
  if (typed) {
    if (code[i-6]!=="f32.abs" || code[i-5]!=="i32.reinterpret_f32" ||
        code[i-2]!=="i32.sub") return;
  } else if (code[i]!=="i64.ge_u" && code[i]!=="i64.gt_u" ||
      code[i-6]!=="i64.const 2147483647" || code[i-5]!=="i64.and" ||
      code[i-2]!=="i64.sub") return;
  const literal=typed?/^i32\.const \d+$/:/^i64\.const \d+$/;
  if (!/^local\.tee /.test(code[i-4]) ||
      !literal.test(code[i-3]) || !literal.test(code[i-1])) return;
  const lower=Number(code[i-3].slice(10));
  const inclusive=typed || code[i]==="i64.gt_u";
  const width=Number(code[i-1].slice(10))+Number(inclusive);
  if (lower<0x800000 || !width || lower+width>0x7f800000) return;
  if (inclusive) return "f32LeafInputs";
  if (lower===0x800001 && width===0x7effffff) return "f32ProductChecks";
  if (lower===0x800000 && width===0x7f000000) return "f32NormalChecks";
  return "f32RangeChecks";
}

function controlGroup(code,i) {
  const before=code.slice(Math.max(i-6,0),i).join(" ");
  if (binary32Check(code,i-1) ||
      code[i-1]==="i32.and" && code[i-2]==="i32.eqz" &&
      code[i-3]==="i64.eqz" && binary32Check(code,i-5)) return "normal";
  if (/i64.const 32 i64.and i64.eqz i32.or$/.test(before) ||
      /i64.const (\d+) i64.and i64.const \1 i64.ne$/.test(before)) return "numeric";
  if (/^br_if \$B\d+$/.test(code[i]) && code[i-1]==="i64.eqz" &&
      /^local.get \$l\d+$/.test(code[i-2]) && code[i+1]===code[i-2]) return "span";
  if (/global.get \$env.leaseTags i32.eqz br_if \$B\d+ local.get \$l\d+ i64.eqz$/.test(before) ||
      /i64.eqz$/.test(before) && code[i+1]==="local.get $p0" && movesLikeSlowAccess(code,i)) return "span";
  if (/global.get \$env.epochAddress i64.atomic.load local.get \$l\d+ i64.ne$/.test(before)) return "epoch";
  if (/local.get \$l5 i64.const \d+ i64.lt_u$/.test(before)) return "budget";
  if (/global.get \$env.leaseTags i32.eqz$/.test(before)) return "lease";
  if (/i64.const 4095 i64.and i64.const \d+ i64.gt_u$/.test(before)) return "split";
  if (/i64.atomic.load|i32.const 1 i32.and$/.test(before)) return "version";
  return "other";
}

function layout({code,moves},plane) {
  const conditional=new Map(), access=new Map(), ops=new Map(),low=new Map();
  for (const [i,line] of code.entries()) {
    if (/^(?:if \$I|br_if \$B)/.test(line))
      conditional.set(i,{group:controlGroup(code,i),zero:0,one:0});
    if (line==="call $env.page" || (plane && moves.has(line)))
      access.set(i,{write:moves.get(line)==="store",page:line==="call $env.page",bases:new Map(),calls:0});
    if (!plane && line==="call $env.fp") {
      const op=code[i-7].match(/^i64.const (-\d+)$/);
      check(op && code[i-6]==="i32.wrap_i64" && Object.hasOwn(cases,~Number(op[1])),
        "Unexpected scalar helper arguments");
      ops.set(i,~Number(op[1]));
    }
  }
  check(conditional.size && access.size && (plane?!ops.size:ops.size),"Wrong calculation for decomposition");
  // PE32 windows can share the lease and table tests over several
  // straight-line probes. Match the failure edge, not a fixed distance
  // to the first test. A call or control join ends this proof.
  let lease;
  if (plane) for (const [i,line] of code.entries()) {
    if (/^(?:call|return|loop |block |if |br |br_table |end|else)/.test(line)) lease=undefined;
    if (line!=="global.get $env.lowPages") continue;
    if (code[i+1]==="i64.eqz" && code[i-3]==="global.get $env.leaseTags" &&
        code[i-2]==="i32.eqz" && /^br_if \$B\d+$/.test(code[i-1]) && code[i-1]===code[i+2]) {
      lease=[i-1,i+2];
      continue;
    }
    if (code[i+7]!=="i64.load32_u") continue;
    const addr=code[i+1];
    const limit=Number(code[i-3].split(" ")[1]);
    check(lease && code[lease[1]]===code[i-1] && code[i-1]===code[i+10] &&
      /^local.get \$l\d+$/.test(addr) && (code[i-6]===addr || code[i-6]===addr.replace("get","tee")) &&
      code[i-5]==="i64.const -4294963201" && code[i-4]==="i64.and" &&
      limit>0 && limit<4096 && code[i-2]==="i64.gt_u" && code[i+9]==="i64.eqz" &&
      code.slice(i+2,i+7).join(" ")==="i64.const 10 i64.shr_u i64.const -4 i64.and i64.add",
      "Unrecognized low memory address");
    for (const at of [...lease,i-1,i+10]) {
      check(conditional.has(at),"Unrecognized low memory guard");
      conditional.get(at).group="mapping";
    }
    low.set(i+7,{addr,limit,bases:new Map()});
  }
  check(!plane || (low.size && moves.size===2),"Missing PE32 page table");
  return {conditional,access,ops,low};
}

function witness(context,wat,map,plane) {
  const {module,part,wide,mode,windows}=context;
  const data=directMemory(module,part,wide,mode);
  const {env,frame,pages,epoch}=data;
  const inputs=wat.code.map((line,i)=>{
    if (map.conditional.has(i)) return "i32.const "+i+"\ncall $choice\n"+line;
    const load=map.low.get(i);
    if (load) return line+"\n"+load.addr+"\ni32.const "+i+"\ncall $low";
    const use=map.access.get(i);
    if (!use) return line;
    return "i32.const "+i+(use.page?"\ncall $page":"\ncall $move\n"+line);
  });
  const wasm=wat.rewrite(inputs,[
    '(import "check" "low" (func $low (param i64 i64 i32) (result i64)))',
    '(import "check" "choice" (func $choice (param i32 i32) (result i32)))',
    '(import "check" "page" (func $page (param i64 i32 i32) (result i64)))',
    '(import "check" "move" (func $move (param i64 i64 i64 i32) (result i64 i64 i64)))',
  ]);
  const stats={reads:0,writes:0,indexed:0,unindexed:0,helper:{},choices:{},lookups:0};
  function record(i,addr,permission) {
    const slot=map.access.get(i);
    const va=integer(addr,64), base=va&-4096n;
    const region=part.map.get(base);
    check(region && (permission===1 || permission===2) && (region.rights&permission),
      "Unverified data mapping");
    const physical=BigInt(pages[region.index].byteOffset);
    if (!slot.page) {
      check(va<=0xffffffffn && va-base<=4092n,"Split memory operation");
      if (region.cache!==7) ++stats.unindexed;
    }
    slot.bases.set(base,physical-base);
    ++slot.calls;
    if (permission===1) ++stats.reads;
    else ++stats.writes;
    return physical;
  }
  const imports={
    low(index,addr,i) {
      const slot=map.low.get(i);
      const base=addr&-4096n;
      const region=part.map.get(base);
      check(addr>=0n && addr<=0xffffffffn && addr-base<=BigInt(slot.limit) &&
        region?.cache===7 && index*4096n===BigInt(pages[region.index].byteOffset),"Unverified PE32 translation");
      slot.bases.set(base,index*4096n-base);
      ++stats.indexed;
      return index;
    },
    choice(value,i) {
      const group=map.conditional.get(i);
      if (value) ++group.one;
      else ++group.zero;
      return value;
    },
    page(addr,permission,i) {
      const physical=record(i,addr,permission);
      const result=env.page(addr,permission);
      check(result===physical,"Changed or aliased page");
      ++stats.lookups;
      return result;
    },
    move(frame,addr,value,i) {
      record(i,addr,map.access.get(i).write?2:1);
      return [frame,addr,value];
    },
  };
  if (!plane) env.fp=fpProbe(env.fp,stats.helper);
  const run=new WebAssembly.Instance(new WebAssembly.Module(wasm),{env,check:imports}).exports.f;
  function probe() {
    for (const w of windows) {
      data.reset(w);
      const retired=run(0n,context.head&-4096n,epoch,0n,w.budget);
      sameState({frame,pages,retired},w.expected,"instrumented Tier 2");
    }
  }
  if (data.scope) data.scope(probe);
  else probe();
  for (const {group,zero,one} of map.conditional.values()) if (zero+one) {
    const s=stats.choices[group]??={dynamic:0,constant:0,executions:0};
    if (zero && one) ++s.dynamic;
    else ++s.constant;
    s.executions+=zero+one;
  }
  stats.indexSites=[...map.low.values()].map(s=>s.bases.size);
  return stats;
}

function pointer(name,slot) {
  const {bases,page,write}=slot;
  const addr=page?"(local.get 0)":"(local.get 1)";
  const [[,initial],...others]=bases;
  let offset="(i64.const "+initial+")";
  for (const [base,delta] of others) if (delta!==initial) {
    offset=`(select (i64.const ${delta}) ${offset}
      (i64.eq (i64.and ${addr} (i64.const -4096)) (i64.const ${base})))`;
  }
  const translated="(i64.add "+addr+" "+offset+")";
  if (page)
    return `(func $${name} (param i64 i32) (result i64) (i64.and ${translated} (i64.const -4096)))`;
  const op=write?"(i64.store32 align=1 "+translated+" (local.get 2)) (i64.const 0)":
    "(i64.load32_u align=1 "+translated+")";
  return `(func $${name} (param i64 i64 i64) (result i64 i64) ${op} (i64.const 0))`;
}

// A constant guard may be erased only after visiting that site on these
// exact snapshots. Keep all loop backedges, service calls and stores.
// Erasing a guard alone must not be counted as erasing its input load.
function simplify(wat,map,options) {
  const helpers=new Set();
  const {fp,index,direct,privateAccess,epoch,budget,guards,normal,numeric,spans}=options;
  const body=wat.code.slice();
  for (const [i,site] of map.access) {
    if (!site.calls || !direct) continue;
    const name="address"+i;
    helpers.add(pointer(name,site));
    body[i]="call $"+name;
  }
  if (direct) for (const [i,{bases,addr}] of map.low) {
    if (!bases.size) continue;
    const [[,first],...others]=bases;
    let page="(i64.const "+(first>>12n)+")";
    for (const [base,delta] of others) if (delta!==first)
      page="(select (i64.const "+(delta>>12n)+") "+page+
        " (i64.eq (i64.and ("+addr+") (i64.const -4096)) (i64.const "+base+")))";
    body[i]="drop\n(i64.add (i64.shr_u ("+addr+") (i64.const 12)) "+page+")";
  }
  if (fp) for (const [i,op] of map.ops) {
    if (fp==="zero" && (op!==19584 || body[i-5]!=="i64.const 0")) continue;
    if (typeof fp==="number" && fp!==op) continue;
    helpers.add(floating(op));
    body[i]="call $simple"+op;
  }
  if (privateAccess) for (const [i,line] of wat.code.entries()) {
    if (line==="call $f4" || line==="i64.atomic.load") body[i]="drop\ni64.const 0";
    if (line==="call $f5") body[i]="drop\ndrop";
  }
  for (const [i,{group,zero,one}] of map.conditional) {
    if (group==="epoch" && epoch && zero && !one) {
      body[i-4]="";
      body[i-3]=body[i-2];
    } else if (group==="budget" && budget && zero && !one ||
               group==="mapping" && index && zero && !one ||
               group==="normal" && normal && (zero>0)!==(one>0) ||
               numeric && group==="numeric" && (zero>0)!==(one>0) ||
               spans && (group==="lease" || group==="span") && (zero>0)!==(one>0) ||
               guards && ["other","lease","span","split","numeric"].includes(group) && (zero>0)!==(one>0)) {
      body[i]="drop\ni32.const "+Number(!!one)+"\n"+body[i];
    }
  }
  return wat.rewrite(body,[],[...helpers]);
}

function cycleRow(context,name,bytes) {
  const {module,part,wide,mode,head}=context;
  const data=directMemory(module,part,wide,mode);
  const {env,epoch}=data;
  const start=performance.now();
  const f=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
  const base=head&-4096n;
  return {...data,name,installMs:performance.now()-start,bytes:bytes.length,
    run:budget=>f(0n,base,epoch,0n,budget)};
}

export function decompose(name) {
  check(["plane","triangle","vector","stereo"].includes(name),"Choose a call loop or a stereo calculation for --costs");
  return context=>{
    check(context.mode==="exclusive","Counterfactuals require an isolated exclusive replay");
    const plane=name!=="stereo";
    if (plane) check(!context.wide,"A low-page diagnostic requires a PE32 recording");
    const wat=decode(context.plan.wasm.fixed);
    const map=layout(wat,plane);
    const stats=witness(context,wat,map,plane);
    const effects=plane?{
      noMapChecks:{index:true},direct:{direct:true},memory:{index:true,direct:true},
      spans:{spans:true},address:{index:true,direct:true,spans:true},
      epoch:{epoch:true},budget:{budget:true},normal:{normal:true},numeric:{numeric:true,normal:true},
      checks:{guards:true},
      control:{normal:true,guards:true,budget:true,epoch:true},
      combined:{normal:true,guards:true,budget:true,epoch:true,index:true,direct:true},
    }:{
      direct:{direct:true},unlocked:{privateAccess:true},memory:{direct:true,privateAccess:true},
      zero:{fp:"zero"},signed32:{fp:19584},signed64:{fp:19872},scalar:{fp:true},budget:{budget:true},
      normal:{normal:true},checks:{guards:true},scalarMemory:{fp:true,direct:true,privateAccess:true},
      combined:{direct:true,privateAccess:true,fp:true,budget:true,guards:true,normal:true},
    };
    const rows=[];
    for (const [key,options] of Object.entries({reassembled:{},...effects})) {
      const bytes=simplify(wat,map,options);
      context.save?.({[key]:bytes});
      rows.push(cycleRow(context,key,bytes));
    }
    return {stats,rows};
  };
}
