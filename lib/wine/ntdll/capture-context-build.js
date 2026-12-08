import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf, readText, runCommand } from "../../build-tools.js";

export const captureContextExports = ["RtlCaptureContext"];

// Read the real AMD64 machine state inside the guest. The Wasm service thunk
// would overwrite RAX before entry; even an otherwise correct gate cannot
// recover it. The pinned Wine implementation needs no imports.
export function buildCaptureContext(zig, wine, work) {
  const source = readText(join(wine, "dlls/ntdll/signal_x86_64.c"));
  const name = captureContextExports[0];
  const start = indexOf(source, "__ASM_GLOBAL_FUNC( " + name + ",\n");
  const end = indexOf(source, '"ret" );', start);
  const body = source.slice(source.indexOf("\n", start) + 1, end);
  const instructions = body.trimEnd().split("\n").map((line) => {
    // COFF does not use Wine's DWARF stack annotations.
    if (/^\s*__ASM_CFI\("[^"\\]*(?:\\.[^"\\]*)*"\)\s*$/.test(line)) return "";
    const asm = line.match(/^\s*("[^"\\]*(?:\\.[^"\\]*)*")\s*(?:\/\*.*\*\/)?\s*$/);
    if (!asm) throw Error("Unexpected Wine " + name + " assembly: " + line);
    return JSON.parse(asm[1]);
  }).join("");
  writeFileSync(join(work, "capture-context.S"), `
.text
.globl ${name}
${name}:
${instructions}ret
`);
  runCommand([
    zig, "cc", "-target", "x86_64-windows-msvc",
    "-c", "capture-context.S", "-o", "capture-context.obj",
  ], work);
  return "capture-context.obj";
}
