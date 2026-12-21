/* SPDX-License-Identifier: GPL-2.0-or-later */
import {readText,runCommand,indexOf} from "../../build-tools.js";
import {join} from "node:path";
import {writeFileSync} from "node:fs";

export function buildKernelbaseSoftwareRaise(zig,wine,work) {
  const source=readText(join(wine,"dlls/kernelbase/debug.c"));
  const start=indexOf(source,"void WINAPI DECLSPEC_HOTPATCH RaiseException(");
  const body=source.slice(start,indexOf(source,"\n}",start)+2);
  if (body.split("RtlRaiseException( &record );").length!==2)
    throw Error("Unexpected pinned KernelBase Raise record constructor");
  const native=readText(join(wine,"dlls/ntdll/signal_x86_64.c"));
  const breakpoint=/__ASM_GLOBAL_FUNC\( DbgBreakPoint, "([^"]+)"/.exec(native)?.[1];
  if (breakpoint!=="int $3; ret") throw Error("Unexpected pinned Wine AMD64 breakpoint");
  writeFileSync(join(work,"software-raise-kernelbase.c"),[
    "#include <windows.h>",
    "#define DECLSPEC_HOTPATCH",
    "__declspec(dllimport) void WINAPI RtlRaiseException(EXCEPTION_RECORD *);",
    /* Same deliberate non-epilogue return-site pad as Wine's SEH wrapper.
     * The real software dispatch never returns; the unwinder sees the NOP. */
    '#define RtlRaiseException(record) do { RtlRaiseException(record); __asm__ volatile("nop"); } while (0)',
    "BOOL guest_vectored_raise(EXCEPTION_RECORD *);",
    body.replace("RtlRaiseException( &record );", "if (!guest_vectored_raise(&record)) RtlRaiseException( &record );"),
    // Wine KernelBase jumps directly to this exact leaf sequence.
    '__asm__(".globl DebugBreak\\n.seh_proc DebugBreak\\nDebugBreak:\\n.seh_endprologue\\n'+
      breakpoint+'\\n.seh_endproc");',
    "",
  ].join("\n"));
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-fomit-frame-pointer","-c","software-raise-kernelbase.c",
    "-o","software-raise-kernelbase.obj"],work);
  return "software-raise-kernelbase.obj";
}
export const softwareRaiseExports=["RtlRaiseException","RtlUnhandledExceptionFilter"];
export function buildSoftwareRaise(zig,wine,work) {
  const source=readText(join(wine,"dlls/ntdll/signal_x86_64.c"));
  const start=indexOf(source,"__ASM_GLOBAL_FUNC( RtlRaiseException,\n");
  const body=source.slice(source.indexOf("\n",start)+1,indexOf(source,"/* does not return */ );",start));
  const targets=new Map([["RtlCaptureContext","RtlCaptureContext"],
    ["dispatch_exception","execute_route_software_raise"],
    ["NtRaiseException","ExecuteUnsupportedSoftwareRaise"],
    ["RtlRaiseStatus","ExecuteUnsupportedSoftwareRaise"]]);
  const seen=[];
  const instructions=body.trimEnd().split("\n").map(line=>{
    const text=line.replace(/\s*\/\*.*\*\/\s*$/,"").trim();
    if (text.startsWith("__ASM_CFI(")) return "";
    const lits=[...text.matchAll(/("(?:[^"\\]|\\.)*")/g)].map(([literal])=>JSON.parse(literal));
    if (text.startsWith("__ASM_SEH(") && lits.length===1) return lits[0];
    if (text.startsWith('"') && lits.length===1) return lits[0];
    if (text.startsWith('"') && text.includes("__ASM_NAME(") && (lits.length===2 || lits.length===3)) {
      const callee=lits[1], target=targets.get(callee);
      if (!target) throw Error("Unexpected pinned AMD64 raise callee "+callee);
      seen.push(callee);
      const instruction=lits[0]+target+(lits[2]??"\n");
      const site={dispatch_exception:"ExecuteSoftwareRaiseTrustedReturn",
        NtRaiseException:"ExecuteSoftwareRaiseDebuggerReturn",RtlRaiseStatus:"ExecuteSoftwareRaiseErrorReturn"}[callee];
      return instruction+(site?"\n.globl "+site+"\n"+site+":\n":"");
    }
    throw Error("Unexpected pinned AMD64 Raise assembly line: "+line);
  }).join("");
  if (seen.join(",")!==[...targets.keys()].join(",") ||
      !instructions.includes("movq %rax,0xf8(%rdx)") ||
      !instructions.includes("movq %rax,0x98(%rdx)"))
    throw Error("Unexpected AMD64 software Raise CONTEXT/dispatch ordering");
  writeFileSync(join(work,"software-raise.S"),[".text",".globl RtlRaiseException",
    ".seh_proc RtlRaiseException","RtlRaiseException:",instructions,".seh_endproc","",
    /* Give all guest frames a chance to handle the exception. Preserve
     * the original record and CONTEXT for the terminal gate after an
     * exhausted search, including the original trusted return PC. */
    ".seh_proc execute_route_software_raise",
    "execute_route_software_raise:",
    "subq $56,%rsp",
    ".seh_stackalloc 56",
    ".seh_endprologue",
    "movq %rcx,32(%rsp)",
    "movq %rdx,40(%rsp)",
    "call execute_dispatch_guest_raise",
    "movq 32(%rsp),%rcx",
    "movq 40(%rsp),%rdx",
    "movl $1,%r8d",
    "addq $56,%rsp",
    "jmp ExecuteDispatchSoftwareRaise",
    ".seh_endproc","",
    /* Native RTL's non-debugger disposition. This entry does not call the
     * Win32 process filter. STATUS_POSSIBLE_DEADLOCK alone can continue. */
    ".globl RtlUnhandledExceptionFilter",
    "RtlUnhandledExceptionFilter:",
    "movq (%rcx),%rdx",
    "xorl %eax,%eax",
    "cmpl $0xc0000194,(%rdx)",
    "sete %al",
    "negl %eax",
    "ret",""].join("\n"));
  runCommand([zig,"cc","-target","x86_64-windows-msvc","-c","software-raise.S",
    "-o","software-raise.obj"],work);
  return "software-raise.obj";
}

export function linkedExceptionRva(image,mapText,name) {
  const match=[...mapText.matchAll(/^\s+[0-9a-f]+:[0-9a-f]+\s+(\w+)\s+([0-9a-f]+)\s/igm)].filter(m=>m[1]===name);
  if (match.length!==1) throw Error("Expected a unique AMD64 exception symbol for "+name);
  const opt=image.readUInt32LE(0x3c)+24;
  if (image.readUInt16LE(opt)!==0x20b) throw Error("AMD64 exception dispatch requires a PE32+ image");
  const base=image.readBigUInt64LE(opt+24), address=BigInt("0x"+match[0][2]), rva=address-base;
  if (rva<=0n || rva>=BigInt(image.readUInt32LE(opt+56)))
    throw Error("AMD64 exception symbol outside the linked NTDLL");
  return Number(rva);
}
