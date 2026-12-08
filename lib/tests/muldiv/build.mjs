import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { tmpdir } from "node:os";
import { spawnSync } from "node:child_process";

const out = resolve(process.argv[2] ?? "build/muldiv");
const scratch = mkdtempSync(join(tmpdir(), "execute-muldiv-build-"));
const run = (...args) => {
  const result = spawnSync(process.env.ZIG ?? "zig", args, { cwd: scratch, stdio: "inherit" });
  if (result.error) throw result.error;
  if (result.status !== 0) throw Error(`zig ${args[0]} exited ${result.status}`);
};
const regular = ["GetLastError", "SetLastError", "ExitProcess"];
try {
  mkdirSync(out, { recursive: true });
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-fno-stack-protector", "-Werror", "-c", join(import.meta.dirname, "probe.c"), "-o", "probe.obj");
  for (const provider of ["kernel32", "kernelbase", "api-ms-win-core-largeinteger-l1-1-0"]) {
    const imports = { kernel32: [...regular] };
    (imports[provider] ??= []).push("MulDiv");
    for (const [dll, symbols] of Object.entries(imports)) {
      writeFileSync(join(scratch, dll + ".def"), `LIBRARY ${dll}.dll\nEXPORTS\n${symbols.join("\n")}\n`);
      run("dlltool", "-m", "i386:x86-64", "-d", dll + ".def", "-l", dll + ".lib");
    }
    run("lld-link", "/machine:x64", "/entry:start", "/subsystem:console", "/fixed", "/nodefaultlib",
        "/out:" + join(out, "muldiv-" + provider + ".exe"), "probe.obj", ...Object.keys(imports).map(dll => dll + ".lib"));
  }
} finally {
  rmSync(scratch, { recursive: true, force: true });
}
