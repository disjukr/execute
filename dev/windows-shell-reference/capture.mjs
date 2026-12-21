// Keep local measurements out of the package and source tree.
import { readSurface, savePng, sheet } from "./pixels.mjs";
import { execFileSync } from "node:child_process";
import { copyFileSync, mkdirSync, writeFileSync } from "node:fs";
import { release } from "node:os";
import { join, resolve } from "node:path";

const here = import.meta.dirname;
const work = resolve(here, "../../build/shell-reference");
mkdirSync(work, { recursive: true });

function compile(...args) {
  execFileSync("zig", args, { cwd: work, stdio: "inherit" });
}

copyFileSync(join(here, "controls.manifest"), join(work, "controls.manifest"));
writeFileSync(join(work, "controls.rc"), '1 24 "controls.manifest"\n');
compile("rc", "/fo", "controls.res", "controls.rc");
for (const mode of ["v6", "legacy"]) {
  const cwd = join(work, mode);
  mkdirSync(cwd, { recursive: true });
  const exe = join(cwd, "buttons.exe");
  compile("cc", "-target", "x86_64-windows-gnu", "-O2", "-Wall",
    join(here, "buttons.c"), ...(mode === "v6" ? ["controls.res"] : []),
    "-lcomctl32", "-luxtheme", "-luser32", "-lgdi32", "-o", exe);
  const log = execFileSync(exe, [], { cwd, encoding: "utf8", windowsHide: true });
  console.log(mode, release(), log.split("\n").find(line => line.startsWith("system ")));
  writeFileSync(join(cwd, "buttons.txt"), release() + "\n" + log);
  const dpi = Number(log.match(/system dpi=(\d+)/)[1]);
  const read = (name, scale = dpi) => readSurface(cwd, name, Math.round(80 * scale / 96), Math.round(24 * scale / 96));
  const names = ["normal", "hot", "pressed", "disabled", "default", "focus"];
  const rows = [names.map(name => read(name)),
    ["focus-text", "space-down", "space-up", "explorer", "classic", "owner"].map(name => read(name))];
  for (const [, value] of log.matchAll(/^messageFont (\d+) /gm)) {
    const scale = Number(value);
    if (mode === "v6" && dpi === scale) {
      const different = names.slice(0, -1).map((_, index) => {
        const background = read("theme-" + scale + "-" + (index + 1) + "-2");
        return rows[0][index].pixels.filter((c, i) => c !== background.pixels[i]).length;
      });
      console.log("HWND vs. theme, changed pixels", different);
    }
    rows.push(names.map((_, i) => read("text-" + scale + "-" + (i + 1), scale)));
  }
  savePng(join(cwd, "buttons.png"), sheet(rows));
}
