// SPDX-License-Identifier: MIT
// Require the embedded compiler before matching a guest syscall stop.
export function unhandledSyscall(module) {
  if (WebAssembly.Module.customSections(module, "execute.pulmu").length!==1)
    throw Error("Expected one embedded compiler");
  return /Pulmu event 1\b/;
}
