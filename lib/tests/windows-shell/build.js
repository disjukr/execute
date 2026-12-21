import { copyFileSync, mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildControlFixtures(zig, work, out) {
  const here = join(import.meta.dirname, "../fixtures");
  const run = (...args) => runCommand([zig, ...args], work);
  mkdirSync(out, {recursive: true});
  copyFileSync(join(here, "controls.manifest"), join(work, "controls.manifest"));
  writeFileSync(join(work, "controls.rc"), '1 24 "controls.manifest"\n');
  run("rc", "/fo", "controls.res", "controls.rc");
  writeFileSync(join(work, "dialog-ole.def"),
    "LIBRARY ole32.dll\nEXPORTS\nCoInitializeEx\nCoUninitialize\nCoCreateInstance\nCoTaskMemFree\n");
  run("lld-link", "/lib", "/machine:x64", "/def:dialog-ole.def", "/out:dialog-ole.lib");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-c", join(here, "shell-dialog.c"), "-o", "shell-dialog.obj");
  run("lld-link", "/machine:x64", "/subsystem:windows", "/entry:start", "/nodefaultlib", "/manifest:no",
    "/out:" + join(out, "shell-dialog.exe"), "shell-dialog.obj", "controls.res",
    "kernel32.lib", "user32.lib", "dialog-ole.lib");
  for (const [target, machine, prefix] of [["x86_64", "x64", ""], ["x86", "x86", "i386-"]]) {
    const name = prefix + "theme-button";
    run("cc", "-target", target + "-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-fno-stack-protector", "-c", join(here, "theme-button.c"), "-o", name + ".obj");
    run("lld-link", "/machine:" + machine, "/subsystem:console", "/entry:start", "/nodefaultlib",
      "/manifest:no", ...(prefix ? ["/safeseh:no", "/fixed"] : []),
      "/out:" + join(out, name + ".exe"), name + ".obj", "controls.res",
      prefix + "kernel32.lib", prefix ? "graphics-user32.lib" : "user32.lib",
      prefix + "gdi32.lib", prefix + "uxtheme.lib");
  }
}
