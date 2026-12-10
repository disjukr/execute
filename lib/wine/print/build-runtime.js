import { copyFileSync } from "node:fs";
import { join } from "node:path";
import { runCommand } from "../../build-tools.js";

export function buildWinspool(zig, work, assets) {
  const run = (...args) => runCommand([zig, ...args], work);
  const objects = ["printer-profile", "winspool-opt-in", "winspool-runtime"].map(name => {
    const object = name + ".obj";
    run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-fno-stack-protector", "-c", join(import.meta.dirname, name + ".c"), "-o", object);
    return object;
  });
  run("lld-link", "/dll", "/noentry", "/machine:x64", "/nodefaultlib", "/dynamicbase",
    "/out:winspool.drv", "/implib:winspool.lib",
    "/def:" + join(import.meta.dirname, "winspool-runtime.def"), ...objects, "ntdll.lib", "kernel32.lib", "guest-gui.obj");
  copyFileSync(join(work, "winspool.drv"), join(assets, "winspool.drv"));
}
