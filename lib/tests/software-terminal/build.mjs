/* SPDX-License-Identifier: GPL-2.0-or-later */
import {copyFileSync,mkdirSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {indexOf,runCommand} from "../../build-tools.js";
if (process.argv.length!==3) throw Error("Usage: build.mjs OUTPUT");
const out=resolve(process.argv[2]), here=import.meta.dirname, work=mkdtempSync(join(tmpdir(),"execute-soft-raise-"));
const wine=process.env.WINE_SOURCE ?? resolve(here,"../../../vendor/wine");
const run=(...a)=>runCommand([process.env.ZIG??"zig",...a],work);
const provider="execute-software-terminal-fixture";
function def(dll,names,imports=true) {
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  if (imports) run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
function cc(src,obj) {
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-fomit-frame-pointer","-fno-optimize-sibling-calls","-c",src,"-o",obj);
}
try {
  const capture="RtlCaptureContext", ingress="ExecuteRtlRaiseIngressFixtureV1";
  const front="ExecuteRaiseSoftwareFixtureV1";
  const debug=readFileSync(join(wine,"dlls/kernelbase/debug.c"),"utf8");
  const start=indexOf(debug,"void WINAPI DECLSPEC_HOTPATCH RaiseException(");
  const original=debug.slice(start,indexOf(debug,"\n}",start)+2);
  if (original.split("RtlRaiseException( &record );").length!==2) throw Error("Unexpected Wine software Raise frontend");
  writeFileSync(join(work,"frontend.c"),["#include <windows.h>","void WINAPI "+ingress+"(EXCEPTION_RECORD *);",
    original.replace("DECLSPEC_HOTPATCH ","").replace(/\bRaiseException\b/g,front)
      .replace(/\bRtlRaiseException\b/g,ingress)].join("\n"));
  const amd64=readFileSync(join(wine,"dlls/ntdll/signal_x86_64.c"),"utf8");
  const asm=indexOf(amd64,"__ASM_GLOBAL_FUNC( RtlRaiseException,\n");
  const body=amd64.slice(amd64.indexOf("\n",asm)+1,indexOf(amd64,"/* does not return */ );",asm));
  const targets=new Map([[capture,capture],["dispatch_exception","fixture_dispatch"],
    ["NtRaiseException","fixture_debug_raise_rejected"],["RtlRaiseStatus","fixture_raise_status_rejected"]]);
  const touched=[];
  const exact=body.trimEnd().split("\n").map(line=>{
    const text=line.replace(/\s*\/\*.*\*\/\s*$/,"").trim();
    if (text.startsWith("__ASM_CFI(")) return ""; // DWARF-only.
    const literals=[...text.matchAll(/("(?:[^"\\]|\\.)*")/g)].map(([s])=>JSON.parse(s));
    if (text.startsWith("__ASM_SEH(") && literals.length===1) return literals[0];
    if (text.startsWith('"') && literals.length===1) return literals[0];
    if (text.startsWith('"') && text.includes("__ASM_NAME(") && (literals.length===2 || literals.length===3)) {
      const target=targets.get(literals[1]);
      if (!target) throw Error("Unexpected pinned AMD64 raise callee "+literals[1]);
      touched.push(literals[1]);
      return literals[0]+target+(literals[2]??"\n");
    }
    throw Error("Unexpected pinned AMD64 raise assembly line: "+line);
  }).join("");
  if (touched.join(",")!==[...targets.keys()].join(",") ||
      !exact.includes("movq %rax,0xf8(%rdx)") || !exact.includes("movq %rax,0x98(%rdx)"))
    throw Error("Unexpected AMD64 CONTEXT rewrite/dispatch order");
  writeFileSync(join(work,"ingress.S"),[".text",".globl "+ingress,
    ".seh_proc "+ingress,ingress+":",exact,".seh_endproc",""].join("\n"));
  def("kernel32",["ExitProcess","GetCommandLineW","GetCurrentThreadId","CreateThread","WaitForSingleObject","CloseHandle"]);
  def("ntdll",[capture,"RtlLookupFunctionEntry"]);
  def("msvcrt",["_cputs"]);
  def(provider,[front,ingress],false);
  cc(join(here,"dispatch.c"),"dispatch.obj"); cc("frontend.c","frontend.obj"); cc("ingress.S","ingress.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase","/timestamp:0",
    "/out:"+provider+".dll","/implib:"+provider+".lib","/def:"+provider+".def",
    "dispatch.obj","frontend.obj","ingress.obj","kernel32.lib","ntdll.lib","msvcrt.lib");
  const tests=here;
  cc(join(tests,"guest.c"),"guest.obj");cc(join(tests,"direct.S"),"direct.obj");
  run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed","/timestamp:0",
    "/out:"+provider+".exe","guest.obj","direct.obj",provider+".lib","kernel32.lib","ntdll.lib","msvcrt.lib");
  mkdirSync(out,{recursive:true});
  for (const ext of [".dll",".exe"]) copyFileSync(join(work,provider+ext),join(out,provider+ext));
} finally {rmSync(work,{recursive:true,force:true});}
