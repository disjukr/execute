import { execFileSync } from "node:child_process";
import { copyFileSync, mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { release } from "node:os";
import { join, resolve } from "node:path";
import { readSurface, savePng } from "./pixels.mjs";

const here = import.meta.dirname;
const work = resolve(here, "../../build/shell-reference");
mkdirSync(work, {recursive:true});
const cwd = mkdtempSync(join(work, "dialog-"));
const exe = join(cwd, "dialog.exe");
const sample = join(cwd, "sample");
mkdirSync(join(sample, "Documents"), {recursive:true});
mkdirSync(join(sample, "Pictures"));
writeFileSync(join(sample, "Notes.txt"), "Guest sample\r\n");
writeFileSync(join(sample, "README.txt"), "Windows shell reference".repeat(200));
writeFileSync(join(sample, "Example.csv"), "a,b");
copyFileSync(join(here, "controls.manifest"), join(cwd, "controls.manifest"));
writeFileSync(join(cwd, "controls.rc"), '1 24 "controls.manifest"\n');
execFileSync("zig", ["rc", "/fo", "controls.res", "controls.rc"], {cwd, stdio:"inherit"});
execFileSync("zig", ["cc", "-target", "x86_64-windows-gnu", "-O2", "-Wall", join(here,"dialog.c"),
  "controls.res", "-lole32", "-lshell32", "-lshlwapi", "-luuid", "-luser32", "-lgdi32", "-o", exe], {cwd, stdio:"inherit"});
console.log(cwd);
const log = execFileSync(exe, [], {cwd, encoding:"utf8", windowsHide:true, timeout:35000});
writeFileSync(join(cwd, "geometry.txt"), release()+"\n"+log);
for (const [, name, width, height] of log.matchAll(/^(open|save|folder) (\d+)x(\d+) /gm)) {
  console.log(name, width, height);
  savePng(join(cwd, name+".png"), readSurface(cwd, name, +width, +height));
}
