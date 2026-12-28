// SPDX-License-Identifier: MIT
// Warm both guest callers and callees before timing a bounded number
// of matched calls. Only the start/end markers cross the console API.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { readFileSync, mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { runInNewContext, runInThisContext } from "node:vm";

const {values}=parseArgs({options:{
  runtime:{type:"string"},work:{type:"string"},rounds:{type:"string"},
  calls:{type:"string"},isa:{type:"string"},trace:{type:"boolean"},
  help:{type:"boolean"},verify:{type:"boolean"},reverse:{type:"boolean"},out:{type:"string"},
}});
if (values.help) {
  console.log("node dev/bench-pulmu-boundaries.mjs --runtime DIR [--calls N] [--rounds N] [--isa i386|amd64] [--trace|--verify] [--reverse] [--work DIR] [--out FILE]");
  process.exit(0);
}
const rounds=Number(values.rounds??(values.verify?2:12));
const calls=Number(values.calls??(values.verify?6000:120000));
if (!values.runtime || ![rounds,calls].every(n=>Number.isSafeInteger(n)&&n>0) ||
    rounds>1000 || calls>0x7fffffff || (values.isa&&!["i386","amd64"].includes(values.isa)))
  throw Error("Supply a runtime, a valid ISA and positive bounded integer counts");

const folder=resolve(values.runtime,"assets");
const read=name=>readFileSync(join(folder,name));
const processModule=new WebAssembly.Module(read("process.wasm"));
const run=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
  .map(file=>read(file).toString("utf8")).join("\n")+"\nrunExecutable");

function build(wide) {
  const work=resolve(values.work??"build/pulmu-boundaries");
  mkdirSync(work,{recursive:true});
  const cwd=mkdtempSync(join(work,wide?"amd64-":"i386-"));
  const zig=(...args)=>execFileSync(process.env.ZIG??"zig",args,{cwd,windowsHide:true,stdio:"inherit"});
  const put=(name,bytes)=>writeFileSync(join(cwd,name),bytes);
  const target=wide?"x86_64-windows-msvc":"x86-windows-msvc";
  const link=["lld-link",wide?"/machine:x64":"/machine:x86","/nodefaultlib","/safeseh:no"];
  // Use plain import names for both widths. The fixture supplies
  // stdcall arguments explicitly, including cleanup by the PE32 DLL.
  const names=["ExitProcess","GetStdHandle","WriteFile","GetCurrentProcessId",
    "GetProcessHeap","HeapAlloc","HeapSize","HeapFree"];
  put("kernel.def","LIBRARY kernel32.dll\nEXPORTS\n"+names.join("\n")+"\n");
  zig("dlltool","-m",wide?"i386:x86-64":"i386","-d","kernel.def","-l","kernel.lib");
  const prefix=wide?"":"_", suffix=wide?"(%rip)":"";
  const slot=name=>"__imp_"+prefix+name+suffix;
  const call=name=>"call *"+slot(name);
  const addr=name=>name+suffix;
  // Both local and imported functions have the same two instructions.
  const bare="movl $42,%eax\n ret";
  const triple=wide?bare:"movl $42,%eax\n ret $12";
  const dll=`.text
.globl ${prefix}token
${prefix}token:
 ${bare}
.globl ${prefix}three
${prefix}three:
 ${triple}
`;
  put("ordinary.s",dll);
  zig("cc","-target",target,"-c","ordinary.s","-o","ordinary.obj");
  zig(...link,"/dll","/noentry","/export:token","/export:three",
      wide?"/base:0x181000000":"/base:0x52000000",
      "/implib:ordinary.lib","/out:boundary.dll","ordinary.obj");

  const args=wide?"movq head(%rip),%rcx\n xorl %edx,%edx\n movq item(%rip),%r8":
    "pushl item\n pushl $0\n pushl head";
  const variants=[
    ["inline","movl $42,%eax"],
    ["local","call same"],
    ["other","call peer"],
    ["table","call *"+addr("slot")],
    ["dll",call("token")],
    ["pid",call("GetCurrentProcessId"),addr("pid")],
    ["heap",call("GetProcessHeap"),addr("head")],
    ["dll3",args+"\n "+call("three")],
    ["size",args+"\n "+call("HeapSize"),addr("extent")],
  ];
  const lanes=variants.map(v=>v[0]);
  // Rotate the first lane per pair and reverse the second sample.
  // Every interval includes the same marker and compare/decrement loop.
  const order=[];
  for(let i=0;i<rounds+2;++i) {
    const sequence=lanes.map((_,k)=>(k+(i>>1))%lanes.length);
    if (Boolean(i%2)!==!!values.reverse) sequence.reverse();
    order.push(...sequence);
  }
  const print=wide?`movq std(%rip),%rcx
 leaq code(%rip),%rdx
 movl $1,%r8d
 leaq written(%rip),%r9
 movq $0,32(%rsp)`:`pushl $0
 pushl $written
 pushl $1
 pushl $code
 pushl std`;
  const source=`.text
.globl ${prefix}start
${prefix}start:
 ${wide?"subq $40,%rsp\n movl $-11,%ecx":"pushl $-11"}
 ${call("GetStdHandle")}
 ${wide?"movq %rax,std(%rip)":"movl %eax,std"}
 ${call("GetCurrentProcessId")}
 movl %eax,${addr("pid")}
 ${call("GetProcessHeap")}
 ${wide?"movq %rax,head(%rip)\n movq %rax,%rcx\n xorl %edx,%edx\n movl $64,%r8d":
 "movl %eax,head\n pushl $64\n pushl $0\n pushl %eax"}
 ${call("HeapAlloc")}
 ${wide?"testq %rax,%rax":"testl %eax,%eax"}
 jz allocationError
 ${wide?"movq %rax,item(%rip)":"movl %eax,item"}
 ${args}
 ${call("HeapSize")}
 cmpl $-1,%eax
 je sizeError
 movl %eax,${addr("extent")}
 xorl %edi,%edi
dispatch:
 ${wide?"leaq schedule(%rip),%rax\n movzbl (%rax,%rdi),%eax":"movzbl schedule(%edi),%eax"}
 movl %eax,${addr("code")}
 ${print}
 ${call("WriteFile")}
 testl %eax,%eax
 jz outputError
 incl %edi
 movl ${addr("code")},%eax
 cmpl $255,%eax
 je finished
 movl $${calls},%ebx
${variants.map(([,op,expected],i)=>`
 cmpl $${i},%eax
 jne lane${i}
 movl ${expected??"$42"},%esi
 .p2align 4
body${i}:
 ${op}
 cmpl %esi,%eax
 jne fail
 decl %ebx
 jne body${i}
 jmp dispatch
lane${i}:`).join("\n")}
allocationError:
 ${wide?"movl $2,%ecx":"pushl $2"}
 ${call("ExitProcess")}
sizeError:
 ${wide?"movl $3,%ecx":"pushl $3"}
 ${call("ExitProcess")}
outputError:
 ${wide?"movl $4,%ecx":"pushl $4"}
 ${call("ExitProcess")}
fail:
 ${wide?"movl $1,%ecx":"pushl $1"}
 ${call("ExitProcess")}
finished:
 ${args}
 ${call("HeapFree")}
 testl %eax,%eax
 jz fail
 ${wide?"movl $42,%ecx":"pushl $42"}
 ${call("ExitProcess")}
same:
 ${bare}
 .p2align 12
peer:
 ${bare}
.data
.p2align 3
slot: ${wide?".quad":".long"} peer
head: .quad 0
item: .quad 0
std: .quad 0
code: .long 0
pid: .long 0
extent: .long 0
written: .long 0
schedule: .byte ${order.join(",")},255
`;
  put("call.s",source);
  zig("cc","-target",target,"-c","call.s","-o","call.obj");
  zig(...link,"/subsystem:console","/entry:start","/out:call.exe","call.obj","kernel.lib","ordinary.lib");
  return {lanes,order,exe:readFileSync(join(cwd,"call.exe")),dll:readFileSync(join(cwd,"boundary.dll"))};
}

async function bench(wide) {
  const {lanes,order,exe,dll}=build(wide);
  const assets=["kernelbase.dll","ucrtbase.dll","combase.dll","shlwapi.dll","ole32.dll",
    "user32.dll","gdi32.dll","shell32.dll","rpcrt4.dll","version.dll","oleaut32.dll"];
  if(!wide) assets.push("wow64host.exe","i386-kernel32.dll","i386-ntdll.dll","i386-msvcrt.dll",
    "i386-combase.dll","i386-shell32.dll","i386-ole32.dll","i386-rpcrt4.dll","i386-advapi32.dll",
    "i386-shlwapi.dll","i386-gdi32.dll");
  const libraries=Object.fromEntries(assets.map(id=>[id,read(id)]));
  libraries["boundary.dll"]=dll;
  if(!wide) libraries["i386-boundary.dll"]=dll;
  let core;
  const empty=()=>{};
  const execution={attach(value){core=value;},beginMapping:empty,endMapping:empty,acquire:empty,
    release:empty,checkpoint:empty};
  const jit={hasNotifications:()=>false};
  let prev,index=0,finished=false,ticks=0,steps=0;
  const times=[],phases=[];
  function mark(bytes) {
    const now=performance.now();
    assert(!finished);
    assert.equal(bytes.length,1);
    const id=bytes[0];
    assert.equal(id,order[index]??255);
    const counters=[Number(core.builtinLeafCalls()),Number(core.pulmuLeafReturns()),
      Number(core.threadCycles()),...(values.verify||values.trace?[core.cpuMs(),core.serviceMs()]:[]),...(values.verify?[steps]:[])];
    if(prev) {
      const row=times.at(-1);
      row[lanes[prev.id]]=1e6*(now-prev.now)/calls;
      phases.at(-1)[lanes[prev.id]]=counters.map((v,i)=>v-prev.counters[i]);
    }
    if(id===255) { finished=true; return; }
    if(!(index%lanes.length)) { times.push({});phases.push({}); }
    ++index;
    prev={id,now,counters};
  }
  function request({op,bytes,timeout}) {
    if(op==="libraryOpen") return {status:2};
    if(op===7) return {status:0,values:[timeout]};
    if(op==="consoleAccess") return {status:0,values:[0]};
    if(op==="fileWrite") {
      mark(bytes);
      return {status:0,values:[bytes.length]};
    }
    throw Error("Unexpected boundary fixture request "+op);
  }
  const getI386Imports=()=>runInNewContext(read("wow64-imports.js")+"\nwow64Imports");
  const timing={bindCycles:empty,pause:empty,
    elapsed:()=>values.verify?++ticks:performance.now(),
    resume(){
      if(values.trace||values.verify) core.tracePulmu();
      // Verification drives the ordinary worker step until the final
      // marker. A deterministic clock charges one tick per service.
      if(values.verify) while(!finished) {
        ++steps;
        assert.equal(core.step(),0);
      }
    }};
  const result=await run(processModule,exe,mark,{libraries,execution,request,jit,timing,getI386Imports,systemDllPaths:true});
  assert.equal(result,42);
  assert.equal(index,order.length);
  assert(finished);
  const rows=times.slice(2);
  assert(rows.every(row=>lanes.every(id=>Number.isFinite(row[id]))));
  if(values.verify) {
    const samples=phases.slice(2);
    for(const row of samples) {
      for(const name of wide?["size"]:["pid","heap","size"]) {
        const plain=name==="size"?row.dll3:row.dll;
        // The marker is in the same service on both intervals.
        assert.equal(row[name][4]-plain[4],calls,name+" service accounting");
        // Each worker step is limited to 50,000 guest instructions
        // of ten virtual cycles each. A write marker ends its own step.
        const quanta=Math.ceil(row[name][2]/500000);
        assert.equal(row[name][5],quanta,name+" service steps");
      }
    }
    const fields=["amd64LeafCalls","fastReturns","threadCycles","cpuTicks","serviceTicks","steps"];
    console.log(wide?"AMD64":"i386",fields,samples[0]);
    return {fields,samples};
  }
  const median=a=>{const v=a.toSorted((x,y)=>x-y);return (v[v.length>>1]+v[(v.length-1)>>1])/2;};
  const stats=a=>{const mid=median(a);return [mid,median(a.map(v=>Math.abs(v-mid)))].map(x=>+x.toFixed(2));};
  const valuesFor=key=>rows.map(row=>row[key]);
  const baseline={local:"inline",other:"local",table:"other",dll:"table",pid:"dll",heap:"dll",size:"dll3"};
  const summary=lanes.map(id=>{
    const from=baseline[id], [ns,mad]=stats(valuesFor(id));
    const delta=from?stats(rows.map(row=>row[id]-row[from])):[];
    return {id,ns,mad,from,delta:delta[0],deltaMad:delta[1]};
  });
  console.log(wide?"AMD64":"i386");
  console.table(summary);
  // A builtin leaf can return through the process fast path. Guest
  // WoW64 gates are separate and are not counted as AMD64 builtins.
  return {times:rows,summary,order:order.slice(2*lanes.length).map(i=>lanes[i]),
    fields:["amd64LeafCalls","fastReturns","threadCycles",...(values.trace?["cpuMs","serviceMs"]:[])],
    counters:phases.slice(2)};
}
const result={runtime:values.runtime,verify:!!values.verify,rounds,calls,reverse:!!values.reverse,trace:!!values.trace};
for(const wide of [false,true]) {
  const name=wide?"amd64":"i386";
  if(!values.isa || values.isa===name) result[name]=await bench(wide);
}
if(values.out) writeFileSync(values.out,JSON.stringify(result)+"\n");
