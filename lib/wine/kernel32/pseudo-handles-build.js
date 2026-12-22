import {writeFileSync} from "node:fs";
import {join} from "node:path";
import {readText, runCommand} from "../../build-tools.js";

export const pseudoHandleExports = ["GetCurrentThread", "GetCurrentProcess"];

export function buildKernel32PseudoHandles(zig, wine, work) {
  const leaves = [["thread.c", "GetCurrentThread"], ["process.c", "GetCurrentProcess"]];
  const bodies = leaves.map(([file, name]) => {
    const text = readText(join(wine, "dlls/kernel32", file));
    const symbol = "KERNEL32_" + name;
    const part = new RegExp("^HANDLE WINAPI " + symbol + "\\(void\\)\\s*\\{[^{}]*^}", "m").exec(text);
    if (!part) throw Error("Missing pinned Wine pseudo-handle getter: " + symbol);
    return text.slice(0, text.indexOf("#include")) + part[0].replace(symbol, name);
  });
  writeFileSync(join(work, "kernel32-pseudo-handles.c"), [
    "#define _KERNEL32_", "#include <windows.h>", ...bodies,
  ].join("\n\n"));
  runCommand([zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-stack-protector",
    "-fomit-frame-pointer",
    "-c","kernel32-pseudo-handles.c","-o","kernel32-pseudo-handles.obj"],work);
  return ["kernel32-pseudo-handles.obj"];
}
