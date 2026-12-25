import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { join, resolve, dirname } from "node:path";
import { createRequire } from "node:module";
import { amd64DeferredLibraries, amd64Libraries } from "./browser/amd64-libraries.js";
import { wow64Libraries } from "./browser/wow64-libraries.js";
import { createSectionLeases, reuseSectionLease } from "./browser/section-leases.js";
import { readCompositionTiming } from "./browser/process-group.js";
import { windowsPath } from "./browser/windows-path.ts";
import { prepareApiSetSchema } from "./browser/api-set-schema.js";
import { isI386, pulmuImageKey } from "./browser/pe.js";
import { packagePulmu } from "./pulmu/package.js";
import { packagePulmuCpu } from "./process/pulmu-aot.js";
import { pulmuTraining } from "./pulmu/training.js";
import { dxgiBcFormat, bcFamily, texelSize, textureRows, validVolume, validVolumeFormat, validBlockBox, volumeSpan, validVolumeUpload, volumeCopy, volumeLevel, volumeTargetFormat, validVolumeTarget, validMipRange, dxtFamily, fixedMipLayout, validFixedUpload } from "./browser/graphics/contract.js";
import { warpDriverVersion, systemWarpVersion } from "./browser/warp-driver.js";
import { tmpdir } from "node:os";
import { parseArgs } from "node:util";
import { indexOf, runCommand, readText } from "./build-tools.js";
import { buildWorkerModule } from "./process/process-memory.js";
import { buildBuiltins, builtinExports, services } from "./process/builtins-pe.js";
import { buildServer } from "./wine/server/build.js";
import { desktopImports, importCatalog } from "./wine/spec.js";
import { buildFullDwrite } from "./wine/dlls/dwrite/build.js";
import { buildWow64 } from "./wine/wow64/build.js";
import { buildShellExtensions } from "./wine/shell-extension/build.js";
import { generateWineWin32uServices } from "./wine/win32u/services.mjs";
import { buildDxgiFactory, buildD3D11Preview } from "./wine/dxgi/build.js";
import { buildVkGuest, buildVkHost } from "./wine/vulkan/build.mjs";
import { buildLegacyDevices } from "./wine/d3d9/legacy-build.mjs";
import { buildDxtDecoder } from "./wine/d3d9/build-dxt.mjs";
import { buildD3D9Fixture } from "./wine/d3d9/build-fixture.mjs";
import { buildGui } from "./wine/dlls/build.js";
import { compileNtdll } from "./wine/ntdll/build.js";
import { buildIcu } from "./wine/icu/build.js";
import { buildDesktop } from "./build-desktop.js";
import { buildFixtures } from "./tests/fixtures-build.js";
import { addPulmuCpu, writePulmuRunner } from "./process/pulmu-build.js";
import { materializeKwemu } from "./kwemu/materialize.js";

const { values, positionals } = parseArgs({
  allowPositionals: true,
  options: { "pulmu-cpu": { type: "boolean" }, "aot-profile": { type: "string" }, "with-d3d11-preview": { type: "boolean" }, "with-tests": { type: "boolean" }, "with-wine-gdi-catalog-fixture": { type: "boolean" }, "with-user32-notify-fixture": { type: "boolean" }, "with-wine-gdi-window-fixture": { type: "boolean" }, "with-visible-child-windows-fixture": { type: "boolean" }, "with-compact-gdi-alpha-fixture": { type: "boolean" }, "with-gdi-display-metrics-fixture": { type: "boolean" }, "with-user32-updown-fixture": { type: "boolean" }, "with-user32-owner-modal-fixture": { type: "boolean" }, "with-user32-edit-fixture": { type: "boolean" }, "with-user32-child-position-fixture": { type: "boolean" }, "with-user32-modeless-dialog-fixture": { type: "boolean" }, help: { type: "boolean", short: "h" } },
});
if (values.help || positionals.length !== 1) {
  console.log("Usage: node lib/build.js [--pulmu-cpu] [--aot-profile FILE] [--with-tests [--with-wine-gdi-catalog-fixture] [--with-user32-notify-fixture] [--with-wine-gdi-window-fixture] [--with-visible-child-windows-fixture] [--with-compact-gdi-alpha-fixture] [--with-gdi-display-metrics-fixture] [--with-user32-updown-fixture] [--with-user32-owner-modal-fixture] [--with-user32-edit-fixture] [--with-user32-child-position-fixture] [--with-user32-modeless-dialog-fixture]] OUTPUT");
  process.exit(values.help ? 0 : 2);
}
const profile = values["aot-profile"] === undefined ? undefined : pulmuTraining(JSON.parse(readFileSync(values["aot-profile"])));
const withTests = values["with-tests"];
const pulmuCpu = !!values["pulmu-cpu"];
const withWineGdiCatalogFixture = values["with-wine-gdi-catalog-fixture"];
const withUser32NotifyFixture = values["with-user32-notify-fixture"];
const withCompactGdiAlphaFixture = values["with-compact-gdi-alpha-fixture"];
const withGdiDisplayMetricsFixture = values["with-gdi-display-metrics-fixture"];
if (withGdiDisplayMetricsFixture && !withTests) throw Error("GDI display metrics fixture requires --with-tests");
if (withCompactGdiAlphaFixture && !withTests) throw Error("Compact GDI alpha fixture requires --with-tests");
if (withUser32NotifyFixture && !withTests) throw Error("USER32 notify fixture requires --with-tests");
const withWineGdiWindowFixture = values["with-wine-gdi-window-fixture"];
if (withWineGdiWindowFixture && !withTests) throw Error("Wine GDI window fixture requires --with-tests");
const withVisibleChildWindowsFixture = values["with-visible-child-windows-fixture"];
const withOwnerModalUser32Fixture = values["with-user32-owner-modal-fixture"];
if (withOwnerModalUser32Fixture && !withTests) throw Error("Modal owner USER32 fixture requires --with-tests");
if (withVisibleChildWindowsFixture && !withTests) throw Error("Visible child windows fixture requires --with-tests");
const withUpDownUser32Fixture = values["with-user32-updown-fixture"];
const withEditUser32Fixture = values["with-user32-edit-fixture"];
const withChildPositionFixture = values["with-user32-child-position-fixture"];
if (withChildPositionFixture && !withTests) throw Error("Child position USER32 fixture requires --with-tests");
const withModelessDialogFixture = values["with-user32-modeless-dialog-fixture"];
if (withModelessDialogFixture && !withTests) throw Error("Modeless dialog USER32 fixture requires --with-tests");
if (withEditUser32Fixture && !withTests) throw Error("Edit USER32 fixture requires --with-tests");
if (withUpDownUser32Fixture && !withTests) throw Error("UpDown USER32 fixture requires --with-tests");
if (withWineGdiCatalogFixture && !withTests) throw Error("Wine GDI catalog fixture requires --with-tests");
const here = import.meta.dirname;
const wine = join(here, "../vendor/wine");
if (!existsSync(join(wine, "VERSION")))
  throw Error("Initialize Wine with: git submodule update --init vendor/wine vendor/unkernel");
const zig = process.env.ZIG ?? "zig";
const declarations = readText(join(here,"process/process-services.h"));
const transportOperations = Array.from(declarations.matchAll(/^    ([A-Z][A-Z_0-9]*) = (\d+)/gm));
const guiOpcodes = new Map();
for (const [, name, value] of transportOperations) {
  if (!name.startsWith("GUI_")) continue;
  const opcode = Number(value);
  if (guiOpcodes.has(opcode))
    throw Error(`Duplicate GUI opcode ${opcode}: ${guiOpcodes.get(opcode)} and ${name}`);
  guiOpcodes.set(opcode,name);
}
const out = resolve(positionals[0]);
const assets = join(out, "assets");
mkdirSync(assets, { recursive: true });
const work = mkdtempSync(join(tmpdir(), "execute-build-"));
try {
  function run(...argv) {
    runCommand(argv, work);
  }
  const vendor = pulmuCpu ? undefined : materializeKwemu(join(here, ".."), work);
  if (vendor) {
    runCommand([zig, "build", "install", "pulmu-test", "--prefix", join(work, "zig-out")], vendor);
    copyFileSync(join(work, "zig-out/bin/pulmu.wasm"), join(assets, "pulmu.wasm"));
  }
  buildServer(zig, wine, work, join(assets, "process-server.wasm"));
  buildBuiltins(zig, wine, work);
  // Subsequent guest builds can reuse these filenames in the work directory.
  const embedded = Object.fromEntries(Object.keys(services).map(name =>
    [name+".dll",readFileSync(join(work,name+".dll"))]));
  const win32uServices = generateWineWin32uServices(wine, work);
  buildDxtDecoder(zig, wine, work, assets);
  const nativeObjects = compileNtdll(zig, wine, work);
  run(
    zig,
    "cc",
    "-target",
    "wasm64-freestanding",
    "-matomics",
    "-mbulk-memory",
    "-O2",
    "-fno-builtin",
    "-nostdlib",
    ...(pulmuCpu ? ["-DEXECUTE_PULMU_CPU"] : ["-I", join(vendor, "include"), "-DKW_SHARED_X64_DECODE=1"]),
    "-I.",
    ...(withTests ? ["-DEXECUTE_TEST_RASTER"] : []),
    ...(withWineGdiCatalogFixture ? ["-DEXECUTE_TEST_WINE_GDI_CATALOG=1"] : []),
    join(here, "process/core.c"),
    join(here, "process/memory.c"),
    join(here, "process/d3dx.c"),
    ...nativeObjects,
    ...(pulmuCpu ? [] : ["zig-out/lib/libkwemu-shared-x64.a", "-Wl,--export=setSharedJitThreshold"]),
    "-Wl,--no-entry,--export-memory,--export=__stack_pointer,--export-table,--strip-all",
    "-Wl,-z,stack-size=1048576",
    "-o",
    "core.wasm",
  );
  run("wat2wasm", join(here, "process/thread.wat"), "-o", "thread.wasm");
  run(
    "wasm-merge",
    "thread.wasm",
    "thread",
    "core.wasm",
    "core",
    "wine.wasm",
    "wine",
    "--all-features",
    "-o",
    "merged.wasm",
  );
  // Keep the large single-caller interpreter out of the hot block
  // dispatcher. Inlining it prevents the browser from optimizing the
  // dispatch loop independently, even when most blocks run in the JIT.
  run("wasm-opt", "merged.wasm", "--all-features",
    "-O2", "--one-caller-inline-max-function-size=2400", "-o", "process.wasm");
  for (const dll of Object.keys(services)) {
    const exports = builtinExports(dll).join("\n");
    writeFileSync(
      join(work, "imports.def"),
      `LIBRARY ${dll}.dll
EXPORTS
${exports}
`,
    );
    run(zig, "dlltool", "-m", "i386:x86-64", "-d", "imports.def", "-l", dll + ".lib");
  }
  buildWorkerModule(work, join(assets, "process.wasm"));
  const cpuModule = pulmuCpu ? addPulmuCpu(assets) : undefined;
  buildGui(zig, wine, work, assets, {scaledDibFixture:withTests,
    user32NotifyFixture:withUser32NotifyFixture,wineGdiWindowFixture:withWineGdiWindowFixture,
    visibleChildWindowsFixture:withVisibleChildWindowsFixture,compactGdiAlphaFixture:withCompactGdiAlphaFixture,gdiDisplayMetricsFixture:withGdiDisplayMetricsFixture,upDownUser32Fixture:withUpDownUser32Fixture,ownerModalUser32Fixture:withOwnerModalUser32Fixture,editUser32Fixture:withEditUser32Fixture,childPositionFixture:withChildPositionFixture,modelessDialogFixture:withModelessDialogFixture});
  if (!withChildPositionFixture) rmSync(join(assets,"user32-child-position-fixture.dll"),{force:true});
  if (!withModelessDialogFixture) rmSync(join(assets,"user32-modeless-dialog-fixture.dll"),{force:true});
  if (!withEditUser32Fixture) rmSync(join(assets,"user32-edit-fixture.dll"),{force:true});
  if (!withUpDownUser32Fixture) rmSync(join(assets,"user32-updown-fixture.dll"),{force:true});
  if (!withOwnerModalUser32Fixture) rmSync(join(assets,"user32-owner-modal-fixture.dll"),{force:true});
  if (!withVisibleChildWindowsFixture) rmSync(join(assets,"user32-visible-children-fixture.dll"),{force:true});
  if (!withWineGdiWindowFixture) rmSync(join(assets,"user32-wine-gdi-window-fixture.dll"),{force:true});
  if (!withCompactGdiAlphaFixture) rmSync(join(assets,"gdi32-compact-alpha-fixture.dll"),{force:true});
  if (!withGdiDisplayMetricsFixture) rmSync(join(assets,"gdi32-display-metrics-fixture.dll"),{force:true});
  if (!withUser32NotifyFixture) rmSync(join(assets,"user32-notify-fixture.dll"),{force:true});
  if (!withTests) rmSync(join(assets,"gdi32-scaled-backing-fixture.dll"),{force:true});
  run(process.execPath, join(here, "wine/comctl32-capsule/build.mjs"), join(assets, "comctl32.dll"));
  await buildIcu(zig, wine, join(work, "icu"), join(assets, "icu.dll"));
  for (const script of ["file-dialog/build-legacy-fixture.js", "property-system/build.js", "winrt/build.js"]) {
    const gates = script === "winrt/build.js" ? [join(work, "guest-gui.obj")] : [];
    run(process.execPath, join(here, "wine", script), assets, "--runtime-only", ...gates);
  }
  // Keep the browser DLLs separate so native DXGI remains available for other guests.
  buildD3D11Preview(zig,wine,join(work,"preview"),join(assets,"d3d11"));
  buildDxgiFactory(zig, wine, join(work, "dxgi"), join(assets, "dxgi.dll"), { runtime: true });
  buildD3D9Fixture(zig, work, { runtime: true });
  copyFileSync(join(work, "d3d9.dll"), join(assets, "d3d9.dll"));
  buildLegacyDevices(zig, work, assets);
  buildVkGuest(zig, work, assets);
  buildWow64(zig, wine, work, assets);
  buildShellExtensions(zig, work, assets, withTests ? join(out,"tests") : undefined);
  buildFullDwrite(zig, wine, work, assets, {i386:true});
  writeFileSync(join(assets,"amd64-imports.js"),importCatalog(wine,false,desktopImports));
  // Incremental builds may still have this asset from older WoW64 bundles.
  rmSync(join(assets, "i386-display.dll"), { force: true });
  const require = createRequire(import.meta.url);
  const synth = dirname(require.resolve("webaudio-tinysynth/package.json"));
  copyFileSync(join(synth, "webaudio-tinysynth.min.js"), join(assets, "webaudio-tinysynth.min.js"));
  const licenses = join(out, "licenses");
  mkdirSync(licenses, { recursive: true });
  await buildVkHost(assets,licenses);
  copyFileSync(join(wine, "libs/icucommon/LICENSE"), join(licenses, "ICU.txt"));
  const fmaf = readText(join(wine, "libs/musl/src/math/fmaf.c"));
  writeFileSync(join(licenses, "musl-fmaf.txt"), fmaf.slice(0, indexOf(fmaf, "#include <fenv.h>")));
  for (const [source, name] of [
    [join(here, "../LICENSE"), "LICENSE"],
    [join(here, "../LICENSES/GPL-3.0-only.txt"), "GPL-3.0-only.txt"],
    [join(synth, "LICENSE"), "TinySynth"],
    [join(wine, "LICENSE"), "Wine"],
    [join(wine, "libs/compiler-rt/LICENSE.TXT"), "compiler-rt.txt"],
    [join(wine, "libs/png/LICENSE"), "libpng.txt"],
    [join(wine, "libs/zlib/LICENSE"), "zlib.txt"],
    [join(wine, "libs/symcrypt/LICENSE.txt"), "SymCrypt"],
    [join(wine, "COPYING.LIB"), "Wine-LGPL"],
    [join(wine, "libs/musl/COPYRIGHT"), "musl"],
    [join(here, "wine/dlls/Wine-Ctype.txt"), "Wine-Ctype"],
    [join(here, "../LICENSES/Unicode-3.0.txt"), "Unicode-3.0.txt"],
    ...(vendor ? [[join(vendor, "LICENSE"), "kwemu"]] : [[join(here, "../pulmu/LICENSE"), "Pulmu"]]),
  ]) {
    copyFileSync(source, join(licenses, name));
  }
  await buildDesktop(out, withTests);
  if (withTests) mkdirSync(join(out,"tests"),{recursive:true});
  const report = withTests ? join(out,"tests/pulmu-libraries.json") : undefined;
  const {libraries,manifest,totals} = pulmuCpu
    ? packagePulmuCpu(assets,{work,module:cpuModule,embedded,profile,report})
    : packagePulmu(assets,{work,wine,embedded,profile,oracle:join(work,"zig-out/bin/pulmu-oracle.wasm"),report});
  if (pulmuCpu) console.log("Pulmu compiled",totals.covered,"of",totals.entries,"DLL entries,",totals.verified,"verified blocks,",totals.compressed,"compressed bytes");
  else console.log("Pulmu verified",totals.verified,"DLL entries,",totals.compressed,"compressed bytes");
  // Classic Workers use importScripts. Emit the same PE classifier used by the ESM entry.
  const textureHelpers = [bcFamily,texelSize,textureRows,validVolume,volumeSpan].map(fn=>fn.toString());
  const pageSharing = pulmuCpu ? ["pulmu-page-cache.js","pulmu-history.js","pulmu-pages.js","pulmu-baseline.js"].map(file =>
    readText(join(here,"process",file)).replace(/^import .*;\r?$/gm,"").replace(/^export /gm,"")).join("\n") : "";
  writeFileSync(join(assets, "server-worker.js"), [pageSharing, windowsPath, warpDriverVersion, systemWarpVersion,
    createSectionLeases.toString(), readCompositionTiming.toString(),
    `const standalonePulmu = ${pulmuCpu};`,
    `const amd64Libraries = ${JSON.stringify(amd64Libraries)};`,
    `const amd64DeferredLibraries = ${JSON.stringify(amd64DeferredLibraries)};`,
    `const wow64Libraries = ${JSON.stringify(wow64Libraries)};`,
    readText(join(here,"browser/click-focus.js")).replace("export function createClickFocus","function createClickFocus"),
    readText(join(here,"browser/guest-console.js")).replace("export function createConsoleDriver","function createConsoleDriver"),
    readText(join(here,"browser/guest-pipes.js")).replace("export function createGuestPipes","function createGuestPipes"),
    readText(join(here,"browser/disk-completion.js")).replace("export function createDiskCompletions","function createDiskCompletions"),
    readText(join(here,"browser/guest-sections.js")).replace("export function createGuestSectionTable","function createGuestSectionTable"),
    readText(join(here,"browser/data-protection.js")).replace(/^export /gm,""),
    readText(join(here,"browser/video-codecs.js")).replace(/^export /gm,""),
    readText(join(here,"browser/loopback.js")).replace(/^export /gm,""),
    readText(join(here,"browser/shared-jit.js")).replace("export function createSharedJitCache","function createSharedJitCache"),
    "const precompiledLibraries = " + JSON.stringify(libraries) + ";",
    "const pulmuManifest = " + JSON.stringify(manifest) + ";",
    readText(join(here,"pulmu/packs.js")).replace(/^export /gm,""),
    readText(join(here,"pulmu/scheduler.js")).replace(/^export /gm,""),
    readText(join(here,"pulmu/broker.js")).replace(/^export /gm,""),
    readText(join(here,"pulmu/startup.js")).replace(/^export /gm,""),
    ...textureHelpers,validVolumeFormat.toString(),validBlockBox.toString(),
    validVolumeUpload.toString(),volumeLevel.toString(),volumeCopy.toString(),volumeTargetFormat.toString(),validVolumeTarget.toString(),validMipRange.toString(),
    readText(join(here,"browser/server-worker.js"))].join("\n"));
  writeFileSync(join(assets, "pe.js"), [isI386, pulmuImageKey].map(fn=>fn.toString()).join("\n") + "\n");
  writeFileSync(join(assets, "api-set-schema.js"), prepareApiSetSchema.toString() + "\n");
  const operations = transportOperations.map(([, name, value]) => `const ${name} = ${value};`);
  writeFileSync(join(assets, "process-services.js"), [...operations, ...win32uServices,
    readText(join(here,"browser/object-rpc.js")),
    reuseSectionLease.toString(),
    ...textureHelpers,
    dxgiBcFormat.toString(),dxtFamily.toString(),fixedMipLayout.toString(),validFixedUpload.toString(),
    readText(join(here,"browser/frame-clock.js"))].join("\n"));
  writeFileSync(join(assets, "process-worker.js"), [pageSharing,
    readText(join(here,"pulmu/client.js")).replace(/^export /gm,""),
    readText(join(here,"browser/process-worker.js")),
  ].join("\n"));
  if (!pulmuCpu) {
    // Version the cache with the actual compiler (including the pinned
    // kwemu layout), dispatch ABI and tier definitions. No timestamps.
    const pulmuBuild = createHash("sha256").update("amd64:memory64:simd:shared:v2")
      .update(readFileSync(join(assets,"pulmu.wasm"))).update(readText(join(here,"process/pulmu.h")))
      .update(readText(join(here,"pulmu/compile.js"))).digest("hex");
    writeFileSync(join(assets, "pulmu-worker.js"), [
      "const pulmuBuild = " + JSON.stringify(pulmuBuild) + ";",
      readText(join(here,"pulmu/cache.js")).replace(/^export /gm,""),
      readText(join(here,"pulmu/compile.js")).replace(/^export /gm,""),
      readText(join(here,"pulmu/profile.js")).replace(/^export /gm,""),
      readText(join(here,"pulmu/worker.js")),
    ].join("\n"));
  }
  for (const name of ["run.js", "gdiplus-text.js", "threads.js", "pcm-loop.js"]) {
    copyFileSync(join(here, "browser", name), join(assets, name));
  }
  if (pulmuCpu) {
    writePulmuRunner(assets);
    for (const name of ["pulmu.wasm","pulmu-worker.js"]) rmSync(join(assets,name),{force:true});
  }
  if (withTests) {
    for (const name of ["process-group.js","network-host.js","openal.js","stream-stretch.js"])
      copyFileSync(join(here,"browser",name),join(out,name));
    buildFixtures(zig, work, join(out, "tests"), wine);
  }
} finally {
  rmSync(work, { recursive: true, force: true });
}
