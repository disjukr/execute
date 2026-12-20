import { copyFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../build-tools.js";

export function buildDelayImportFixtures(zig, work, out) {
  const source = join(import.meta.dirname, "fixtures/delay-import.c");
  const run = (...args) => runCommand([zig, ...args], work);
  const cc = ["cc", "-target", "x86_64-windows-msvc", "-O2", "-ffreestanding", "-fno-stack-protector", "-c"];
  run(...cc, "-DBUILD_DELAY_DLL", source, "-o", "delay-target.obj");
  writeFileSync(join(work, "delay-target.def"), [
    "LIBRARY delay-target.dll", "EXPORTS", "delay_by_name @1", "delay_by_ordinal @23 NONAME",
  ].join("\n"));
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib",
      "/out:delay-target.dll", "/implib:delay-target.lib", "/def:delay-target.def",
      "delay-target.obj", "msvcrt.lib");
  copyFileSync(join(work, "delay-target.dll"), join(out, "delay-target.dll"));
  run(...cc, "-DBUILD_DELAY_DLL", "-DPACKAGE_COPY", source, "-o", "package-target.obj");
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib",
      "/out:package-target.dll", "/noimplib", "/def:delay-target.def", "package-target.obj", "msvcrt.lib");
  copyFileSync(join(work, "package-target.dll"), join(out, "package-target.dll"));
  run(...cc, "-DBUILD_DELAY_PARENT", source, "-o", "delay-parent.obj");
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib",
      "/out:delay-parent.dll", "/implib:delay-parent.lib", "/delayload:delay-target.dll",
      "delay-parent.obj", "delay-target.lib", "kernel32.lib", "msvcrt.lib");
  copyFileSync(join(work, "delay-parent.dll"), join(out, "delay-parent.dll"));
  run(...cc, "-DBUILD_DELAY_HOST", source, "-o", "delay-host.obj");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
      "/base:0x140000000", "/nodefaultlib", "/out:delay-host.exe",
      "delay-host.obj", "delay-parent.lib", "kernel32.lib", "msvcrt.lib");
  copyFileSync(join(work, "delay-host.exe"), join(out, "delay-host.exe"));
  run(...cc, "-DBUILD_DLL_SEARCH", source, "-o", "dll-search.obj");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
      "/base:0x140000000", "/nodefaultlib", "/out:dll-search.exe",
      "dll-search.obj", "delay-parent.lib", "kernel32.lib", "msvcrt.lib");
  copyFileSync(join(work, "dll-search.exe"), join(out, "dll-search.exe"));
  copyFileSync(join(import.meta.dirname, "fixtures/private-assembly.manifest"), join(work, "private-assembly.manifest"));
  writeFileSync(join(work, "private-assembly.rc"), '1 24 "private-assembly.manifest"\n');
  run("rc", "/fo", "private-assembly.res", "private-assembly.rc");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
      "/base:0x140000000", "/nodefaultlib", "/out:" + join(out, "private-assembly.exe"),
      "dll-search.obj", "delay-parent.lib", "kernel32.lib", "msvcrt.lib", "private-assembly.res");
  const workerStack = join(import.meta.dirname, "fixtures/worker-loader-stack.c");
  const workerStackCC = ["cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-stack-protector", "-c"];
  run(...workerStackCC, "-DBUILD_WORKER_LOADER_DLL", workerStack, "-o", "worker-loader-dll.obj");
  run("lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib", "/dynamicbase",
      "/out:"+join(out, "worker-loader-stack.dll"), "worker-loader-dll.obj", "kernel32.lib");
  run(...workerStackCC, workerStack, "-o", "worker-loader-exe.obj");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:"+join(out, "worker-loader-stack.exe"), "worker-loader-exe.obj", "kernel32.lib");
  for (const [name, flags] of [["delay-import", []], ["delay-import-crt", ["-DCRT_STYLE_DELAY"]]]) {
    run(...cc, ...flags, source, "-o", "delay-import.obj");
    run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
        "/base:0x140000000", "/nodefaultlib", "/delayload:delay-target.dll", "/out:" + name + ".exe",
        "delay-import.obj", "delay-target.lib", "kernel32.lib", "msvcrt.lib");
    copyFileSync(join(work, name + ".exe"), join(out, name + ".exe"));
  }
}
