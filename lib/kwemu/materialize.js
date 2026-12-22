import { copyFileSync, cpSync, existsSync, mkdirSync, readdirSync, rmSync } from "node:fs";
import { execFileSync } from "node:child_process";
import { join, resolve } from "node:path";
import { outputOf, runCommand } from "../build-tools.js";

const here = import.meta.dirname;
// Export only the emulator and its generic helpers, not unkernel's Linux guest.
const paths = [
  "LICENSE", "include/kw_emu.h",
  "src/a64", "src/a64_classify.zig", "src/cpu", "src/emu", "src/libkwemu.zig",
  "src/test_runner_wasm.zig", "src/tests_a64.zig", "src/tests_a64_wasm.zig",
  "src/tests_x64.zig", "src/tests_x64_wasm.zig", "src/x64", "src/x64_isa_audit.zig",
];

export function materializeKwemu(root, work) {
  const path = "vendor/unkernel";
  const upstream = join(root, path);
  const entry = /^160000 ([0-9a-f]+) 0\t/.exec(
    outputOf(["git", "ls-files", "--stage", "--", path], root),
  );
  if (!entry || !existsSync(join(upstream, ".git")))
    throw Error("Initialize pinned kwemu sources with: git submodule update --init vendor/unkernel");
  const pin = entry[1];
  const head = outputOf(["git", "rev-parse", "HEAD"], upstream).trim();
  if (head !== pin)
    throw Error(`Unkernel checkout is ${head}; expected ${pin}. Run git submodule update --init vendor/unkernel.`);

  const archive = join(work, "kwemu.tar");
  const source = join(work, "kwemu");
  mkdirSync(source);
  // Use Git objects, not working files: neither local edits nor checkout
  // newline settings can leak into the runtime or affect patch application.
  runCommand(["git", "archive", "--format=tar", "-o", archive, pin, ...paths], upstream);
  // GNU tar treats a Windows drive-letter archive path as a remote host.
  // The archive is next to the extraction directory, so keep its path relative.
  runCommand(["tar", "-xf", "../kwemu.tar"], source);
  rmSync(archive);
  const patches = join(here, "patches");
  for (const name of readdirSync(patches).filter(name => name.endsWith(".patch")).sort()) {
    // TMPDIR can be inside the checkout. Otherwise Git discovers the outer
    // repository and silently skips paths outside the invocation prefix.
    execFileSync("git", ["apply", "--whitespace=nowarn", join(patches, name)], {
      cwd: source, stdio: "inherit",
      env: { ...process.env, GIT_CEILING_DIRECTORIES: resolve(work) },
    });
  }
  for (const name of ["build.zig", "build.zig.zon"])
    copyFileSync(join(here, name), join(source, name));
  cpSync(join(here, "../pulmu/src"), join(source, "src/pulmu"), { recursive: true });
  copyFileSync(join(here, "../pulmu/kw.zig"), join(source, "src/pulmu-kw.zig"));
  return source;
}
