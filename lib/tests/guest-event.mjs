// SPDX-License-Identifier: MIT
// The syscall event must be reported by the CPU actually embedded in this build.
export function unhandledSyscall(module) {
  return WebAssembly.Module.customSections(module, "execute.pulmu").length
    ? /Pulmu event 1\b/ : /kwemu event 1\b/;
}
