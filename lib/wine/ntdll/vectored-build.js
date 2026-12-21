// SPDX-License-Identifier: GPL-2.0-or-later
import { join } from "node:path";
import { indexOf, readText } from "../../build-tools.js";

export const vectoredExports = [
  "RtlAddVectoredExceptionHandler", "RtlRemoveVectoredExceptionHandler",
  "RtlAddVectoredContinueHandler", "RtlRemoveVectoredContinueHandler",
];

// Both architectures keep Wine's registration lists and callback lifetime
// rules in their own guest address space. No host-side function pointers.
export function vectoredHandlers(wine, arch) {
  const source = readText(join(wine, "dlls/ntdll/exception.c"));
  const x86 = arch === "i386";
  function routine(signature) {
    const start = source.lastIndexOf("\n", indexOf(source, signature)) + 1;
    return source.slice(start, indexOf(source, "\n}", start) + 2);
  }
  const call = indexOf(source, "extern LONG WINAPI call_vectored_handler(");
  const listMacros = [];
  if (x86) {
    const header = readText(join(wine, "include/winternl.h"));
    for (const name of ["InsertHeadList", "InsertTailList", "RemoveEntryList"]) {
      const start = indexOf(header, "#define " + name + "(");
      listMacros.push(header.slice(start, indexOf(header, "\n", start)));
    }
  }
  const code = [
    ...listMacros,
    source.slice(indexOf(source, "typedef struct\n{\n    LIST_ENTRY"),
      indexOf(source,"static RTL_CRITICAL_SECTION vectored_handlers_section;")),
    "static RTL_CRITICAL_SECTION vectored_handlers_section = { .LockCount = -1 };",
    routine("static VECTORED_HANDLER *add_vectored_handler("),
    routine("static ULONG remove_vectored_handler("),
    x86 ? routine("static inline LONG call_vectored_handler(") :
      source.slice(call, indexOf(source, "\n#else", call)),
    routine("static LONG call_vectored_handlers(")
      .replace("call_vectored_handlers( EXCEPTION_RECORD","call_vectored_handlers( LIST_ENTRY *mark, EXCEPTION_RECORD")
      .replace("PLIST_ENTRY mark, entry;", "PLIST_ENTRY entry;")
      .replace("    mark = &vectored_exception_handlers;\n", ""),
    ...vectoredExports.map(name => {
      const fn = routine(" " + name + "(").replace("DECLSPEC_HOTPATCH ", "");
      return x86 ? fn.replace(name, "Port" + name.slice(3)) : fn;
    }),
  ].join("\n\n");
  return x86 ? code : code.replaceAll("GetProcessHeap()", "NtCurrentTeb()->Peb->ProcessHeap");
}
