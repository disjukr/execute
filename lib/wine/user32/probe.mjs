import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

// A loader/startup probe only. Actual window rendering and input are tested
// separately against the browser display backend.
const [runtime, wine, fixture, ...dependencies] = process.argv.slice(2);
if (!runtime || !wine || !fixture) {
  console.error("Usage: node probe.mjs EXECUTE_ASSETS WINE_BUILD PROBE_EXE [EXTRA_WINE_DLL ...]");
  process.exit(2);
}
const read = (path) => readFileSync(path);
const assets = (name) => read(join(runtime, name));
const run = runInThisContext(
  ["pe.js", "api-set-schema.js", "run.js"].map((name) => assets(name).toString())
    .concat("runExecutable").join("\n"),
);
const module = new WebAssembly.Module(assets("process.wasm"));
// Additional modules allow an explicit experiment without ever replacing the
// packaged defaults. They come from the same build, not the system DLL path.
if (dependencies.some((name) => !/^[a-z0-9_-]+$/.test(name))) {
  throw Error("Pass extra Wine DLL module names without extensions");
}
const libraries = Object.fromEntries(["user32", "win32u", "gdi32", ...dependencies].map((name) => [
  name + ".dll", read(join(wine, "dlls", name, "x86_64-windows", name + ".dll")),
]));
libraries["kernelbase.dll"] = assets("kernelbase.dll");

const result = run(module, read(fixture), () => {}, { libraries });
if (result !== 42) throw Error("Window startup probe exited with status " + result);
console.log("Upstream Wine USER32 guest startup and window lifecycle passed");
