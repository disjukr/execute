// Explicit augmented Shell32 diagnostic. Nothing here participates in normal Shell32
// construction, built-in selection, or the app's loader configuration.
import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../../build-tools.js";
import { buildBuiltins, builtinExports } from "../../process/builtins-pe.js";
import { buildGui } from "../dlls/build.js";

const [, , target] = process.argv;
if (!target) throw new Error("usage: node lib/wine/shell-associations/build.js OUTPUT");
const out = resolve(target);
const zig = process.env.ZIG ?? "zig";
const here = import.meta.dirname;
const wine = resolve(here, "../../../vendor/wine");
const work = mkdtempSync(join(tmpdir(), "execute-shell-association-"));
const run = (...args) => runCommand([zig, ...args], work);
const cc = (input, output, ...defines) => run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
  "-fno-builtin", "-fno-stack-protector", ...defines, "-c", input, "-o", output);
function importLibrary(name, entries) {
  writeFileSync(join(work, name + ".def"), "LIBRARY " + name + ".dll\nEXPORTS\n" + entries.join("\n") + "\n");
  run("dlltool", "-m", "i386:x86-64", "-d", name + ".def", "-l", name + ".lib");
}
try {
  mkdirSync(out, { recursive: true });
  buildBuiltins(zig, wine, work); // ABI-identical Execute registry thunks.
  importLibrary("kernel32", builtinExports("kernel32"));
  importLibrary("ntdll", builtinExports("ntdll"));
  importLibrary("shell32", ["AssocGetPropListForExt @778 NONAME", "SHAddDefaultPropertiesByExt", "CommandLineToArgvW"]);
  buildGui(zig, wine, work, out, { shellAssociationsOnly:true });
  cc(resolve(here, "../../tests/shell-associations/fixture.c"), "fixture.obj");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
    "/out:shell-association.exe", "fixture.obj", "shell32.lib", "kernel32.lib");
  const defaults=resolve(here, "../../tests/shell-associations/default-properties.c");
  cc(defaults,"default-properties.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:default-properties.exe","default-properties.obj","shell32.lib","kernel32.lib");
  importLibrary("combase",["PropVariantClear"]);
  cc(defaults,"variant-clear.obj","-DEXECUTE_TEST_VARIANT_CLEAR");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:combase.dll","/def:combase.def","variant-clear.obj");
  for (const name of ["shell-association.exe","default-properties.exe"])
    copyFileSync(join(work,name),join(out,name));
  const tests=join(out,"tests");
  mkdirSync(tests,{recursive:true});
  copyFileSync(join(work,"combase.dll"),join(tests,"combase.dll"));
  copyFileSync(join(work,"ntdll.dll"),join(tests,"compact-ntdll-fixture.dll"));
} finally {
  rmSync(work, { recursive: true, force: true });
}
