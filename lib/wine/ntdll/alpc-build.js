import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const alpcAttributeExports=["AlpcGetHeaderSize","AlpcGetMessageAttribute","AlpcInitializeMessageAttribute"];

export function buildAlpcAttributes(zig,wine,work) {
  const source=readText(join(wine,"dlls/ntdll/alpc.c"));
  writeFileSync(join(work,"alpc-attributes.c"),[
    source.slice(0,indexOf(source,"#include")),
    "#define __fastfail execute_alpc_attributes_header_fastfail",
    '#include "ntstatus.h"',
    '#include "windef.h"',
    '#include "winternl.h"',
    "#define TRACE(...) ((void)0)",
    source.slice(indexOf(source,"SIZE_T WINAPI AlpcGetHeaderSize(")),
  ].join("\n"));
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-D_NTSYSTEM_","-D__WINESRC__","-I",join(wine,"include"),
    "-c","alpc-attributes.c","-o","alpc-attributes.obj"],work);
  return "alpc-attributes.obj";
}
