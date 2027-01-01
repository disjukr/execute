import { createHash } from "node:crypto";
import { collectPulmu } from "./pulmu-trace.ts";
import { buildApiSetSchema } from "../wine/ntdll/api-set-build.js";
import { readFileSync, writeFileSync, mkdirSync, copyFileSync } from "node:fs";
import { join, dirname } from "node:path";
import { indexOf, readWords, runCommand } from "../build-tools.js";
import { buildDelayImportFixtures } from "./delay-import-build.js";
import { addressWords, graphicsSource, sumWords } from "./fixtures/spirv.js";
import { buildControlFixtures } from "./windows-shell/build.js";
import { buildKernelBaseErrorModeFixtures } from "./kernelbase-error-mode/build.mjs";
import { buildKernelBaseHeapQueryFixtures } from "./kernelbase-heap-query/build.mjs";
import { buildKernelBaseHeapWalkFixtures } from "./kernelbase-heap-walk/build.mjs";
import { buildKernelBaseHeapAllocationFixtures } from "./kernelbase-heap-allocation/build.mjs";
import { buildKernelBaseModuleLookupFixtures } from "./kernelbase-module-lookup/build.mjs";
import { buildKernel32PseudoHandleFixtures } from "./kernel32-pseudo-handles/build.mjs";
// Compile Windows programs used by runtime regression tests.

const here = join(import.meta.dirname, "fixtures");
export function buildPulmuFixture(zig, work, out, name) {
  const imports = name === "pulmu-accessors" ? ["ntdll.lib","kernel32.lib"] : name === "pulmu-leaf" ? ["ntdll.lib"] : [];
  runCommand([zig, "cc", "-target", "x86_64-windows-msvc", "-c", join(here, name+".s"), "-o", name+".obj"], work);
  runCommand([zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/nodefaultlib",
      "/out:" + join(out,name+".exe"), name+".obj", ...imports], work);
}

export function buildFixtures(zig, work, out, wine) {
  mkdirSync(out, { recursive: true });
  buildDelayImportFixtures(zig, work, out);
  buildControlFixtures(zig, work, out);
  for (const name of ["pulmu", "pulmu-cycle", "pulmu-leaf", "pulmu-accessors", "pulmu-hot", "pulmu-inline", "pulmu-retarget", "pulmu-pages", "pulmu-dispatch", "pulmu-guards", "pulmu-vary"]) {
    buildPulmuFixture(zig, work, out, name);
  }
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-c",
      join(here, "pulmu-threads.c"), "-o", "pulmu-threads.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start_threads", "/nodefaultlib",
      "/out:" + join(out,"pulmu-threads.exe"), "pulmu-threads.obj", "pulmu.obj", "kernel32.lib");
  for (const x86 of [false, true]) {
    const name = x86 ? "pulmu-mappings32" : "pulmu-mappings";
    run(zig, "cc", "-target", x86 ? "x86-windows-gnu" : "x86_64-windows-gnu", "-O2",
        "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-c",
        join(here, "pulmu-mappings.c"), "-o", name + ".obj");
    run(zig, "lld-link", x86 ? "/machine:x86" : "/machine:x64", "/subsystem:console",
        "/entry:start", "/nodefaultlib", ...(x86 ? ["/safeseh:no"] : []),
        "/out:" + join(out, name + ".exe"), name + ".obj", x86 ? "i386-kernel32.lib" : "kernel32.lib");
  }
  // ntdll also exports CRT functions. Name the import libraries explicitly
  // so a test cannot silently exercise a different DLL.
  for (const [name, imports] of Object.entries({
    "pulmu-heap":["kernel32.lib", "ntdll.lib"],
    "pulmu-locks":["kernel32.lib", "ntdll.lib"],
    "pulmu-waits":["guest-gui.obj", "kernel32.lib"],
    "pulmu-crt":["ucrtbase.lib"],
    "pulmu-pack":["ucrtbase.lib"],
    "pulmu-link":["kernelbase.lib"],
    "pulmu-branch":["shlwapi.lib"],
    "pulmu-math":["ucrtbase.lib"],
    "pulmu-thunk":["ucrtbase.lib"],
    "pulmu-alloc":["ucrtbase.lib", "kernel32.lib"],
  })) {
    run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin", "-c",
        join(here, name+".c"), "-o", name+".obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/nodefaultlib",
        "/out:" + join(out,name+".exe"), name+".obj", ...imports);
  }
  copyFileSync(join(dirname(here), "pulmu.html"), join(out, "pulmu.html"));
  writeFileSync(join(out, "pulmu-trace.js"), "export " + collectPulmu.toString() + "\n");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-c",
      join(here,"media-foundation.c"),"-o","media-foundation.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"media-foundation.exe"),"media-foundation.obj","mfplat.lib","mf.lib","kernel32.lib","msvcrt.lib");
  buildKernelBaseErrorModeFixtures(zig, work, out);
  buildKernelBaseHeapQueryFixtures(zig, work, out);
  buildKernelBaseHeapWalkFixtures(zig, work, out);
  buildKernelBaseHeapAllocationFixtures(zig, work, out);
  buildKernelBaseModuleLookupFixtures(zig, work, out);
  function run(...argv) {
    runCommand(argv, work);
  }
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-c",
      join(here,"text-services.c"),"-o","text-services.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"text-services.exe"),"text-services.obj","msctf.lib","oleaut32.lib","kernel32.lib","ntdll.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-c",
      join(here,"guest-hotpaths.c"),"-o","guest-hotpaths.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"guest-hotpaths.exe"),"guest-hotpaths.obj","kernelbase.lib","kernel32.lib","ucrtbase.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-fms-extensions","-fexceptions",
      "-funwind-tables","-ffreestanding","-idirafter",join(wine,"include"),"-c",join(here,"bundled-dlls.c"),"-o","bundled-dlls.obj");
  const readbacks=["ddraw-readback","d3d8-readback"];
  for (const name of readbacks) run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,name+".c"),"-o",name+".obj");
  run(zig,"rc","/fo","bundled-icons.res","--",join(here,"tray.rc"));
  run(zig,"rc","/fo","bundled-dialogs.res","--",join(here,"dialog-resources.rc"));
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"bundled-dlls.exe"),"bundled-dlls.obj",...readbacks.map(name=>name+".obj"),"bundled-icons.res","bundled-dialogs.res","kernel32.lib","user32.lib","msvcrt.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-c",
      join(here,"pointer-devices.c"),"-o","pointer-devices.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"pointer-devices.exe"),"pointer-devices.obj","kernel32.lib","user32.lib","imm32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fomit-frame-pointer","-c",
      join(here,"ucrt-throw-probe.c"),"-o","ucrt-throw-probe.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"ucrt-throw-probe.exe"),"ucrt-throw-probe.obj","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,"message-box.c"),"-o","message-box.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"message-box.exe"),"message-box.obj","kernel32.lib","user32.lib");
  for (const fixture of ["wasapi", "shell-move", "file-lifetime"]) {
    run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,fixture+".c"),"-o",fixture+".obj");
    run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,fixture+".exe"),fixture+".obj","kernel32.lib");
  }
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,"kernelbase-failfast.c"),"-o","kernelbase-failfast.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"kernelbase-failfast.exe"),"kernelbase-failfast.obj","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,"package-graph.c"),"-o","package-graph.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"package-graph.exe"),"package-graph.obj","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,"file-section.c"),"-o","file-section.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"file-section.exe"),"file-section.obj","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
      join(here,"xaml-kernel-path.c"),"-o","xaml-kernel-path.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"xaml-kernel-path.exe"),"xaml-kernel-path.obj","kernel32.lib");
  // An opt-in test DLL until the printing and dialog providers are complete.
  writeFileSync(join(work, "comdlg32-common-test.def"),
      "LIBRARY comdlg32.dll\nEXPORTS\nGetFileTitleW\nCommDlgExtendedError\n" +
      "TestSetCommonDialogError=COMDLG32_SetCommDlgExtendedError\n");
  // Reuse the pinned Wine result vectors without its Win32 test runner.
  const pathTests = readFileSync(join(wine, "dlls/kernelbase/tests/path.c"), "utf8");
  writeFileSync(join(work, "wine-pathcch-tests.inc"), [
    pathTests.slice(0, indexOf(pathTests, "#include")),
    ...["addextension", "append", "removebackslashex", "removeextension", "removefilespec"].map(name => {
      const start = indexOf(pathTests, `struct ${name}_test\n`);
      const table = indexOf(pathTests, `${name}_tests`, start);
      const end = indexOf(pathTests, "\n};", table);
      return pathTests.slice(start, end + 3);
    }),
  ].join("\n"));
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-iquote", ".", "-c", join(here, "kernelbase-pathcch.c"), "-o", "kernelbase-pathcch.obj");
  writeFileSync(join(work, "api-set-pathcch.def"),
      "LIBRARY api-ms-win-core-path-l1-1-0.dll\nEXPORTS\n" +
      "PathAllocCanonicalize\nPathAllocCombine\nPathCchAddBackslash\nPathCchAddBackslashEx\nPathCchAddExtension\n" +
      "PathCchAppend\nPathCchAppendEx\nPathCchCanonicalize\nPathCchCanonicalizeEx\nPathCchCombine\nPathCchCombineEx\n" +
      "PathCchFindExtension\nPathCchIsRoot\nPathCchRemoveBackslash\nPathCchRemoveExtension\nPathCchRemoveFileSpec\nPathCchSkipRoot\nPathCchStripPrefix\nPathCchStripToRoot\nPathIsUNCEx\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "api-set-pathcch.def", "-l", "api-set-pathcch.lib");
  writeFileSync(join(work, "api-set-shlwapi-legacy.def"),
      "LIBRARY api-ms-win-core-shlwapi-legacy-l1-1-0.dll\nEXPORTS\n" +
      "PathFindExtensionW\nPathFindFileNameW\nPathFindNextComponentW\n" +
      "PathGetDriveNumberW\nPathIsFileSpecW\nPathIsRelativeW\nPathIsUNCServerW\nPathIsUNCW\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "api-set-shlwapi-legacy.def", "-l", "api-set-shlwapi-legacy.lib");
  for (const [name, imports] of [
    ["kernelbase-pathcch", []],
    ["api-set-pathcch", ["api-set-pathcch.lib", "api-set-shlwapi-legacy.lib"]],
  ])
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"),
        "kernelbase-pathcch.obj", ...imports, "kernelbase.lib", "kernel32.lib");
  const ordinalTests = readFileSync(join(wine, "dlls/kernel32/tests/locale.c"), "utf8");
  const ordinalStart = indexOf(ordinalTests, "    static const WCHAR abc123aBcW[] =",
      indexOf(ordinalTests, "static void test_FindStringOrdinal(void)"));
  writeFileSync(join(work, "wine-ordinal-tests.inc"), [
    ordinalTests.slice(0, indexOf(ordinalTests, "#include")),
    ordinalTests.slice(ordinalStart, indexOf(ordinalTests, "\n    INT ret;", ordinalStart)),
  ].join("\n"));
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-iquote", ".",
      "-c", join(here, "kernelbase-ordinal.c"), "-o", "kernelbase-ordinal.obj");
  for (const [name, contract, symbol] of [
    ["core-string", "api-ms-win-core-string-l1-1-0", "CompareStringOrdinal\nGetStringTypeW"],
    ["core-libraryloader", "api-ms-win-core-libraryloader-l1-2-0", "FindStringOrdinal"],
  ]) {
    writeFileSync(join(work, name + ".def"), `LIBRARY ${contract}.dll\nEXPORTS\n${symbol}\n`);
    run(zig, "dlltool", "-m", "i386:x86-64", "-d", name + ".def", "-l", name + ".lib");
  }
  for (const [name, imports] of [
    ["kernelbase-ordinal", []],
    ["api-set-ordinal", ["core-string.lib", "core-libraryloader.lib"]],
  ])
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
        "/nodefaultlib", "/out:" + join(out, name + ".exe"), "kernelbase-ordinal.obj",
        ...imports, "kernelbase.lib", "kernel32.lib", "ntdll.lib");
  // Independent flattened reference in test PE data: no runtime getter,
  // generated packed arrays or locale adapter participates in this oracle.
  const sort = readFileSync(join(wine, "nls/sortdefault.nls"));
  const ctypeStart = sort.readUInt32LE(8);
  const ctypeIndex = ctypeStart + sort.readUInt16LE(ctypeStart + 2) + 2;
  const flatCtype = Buffer.alloc(65536 * 6);
  for (let c = 0; c < 65536; ++c) {
    const row = ctypeIndex + sort.readUInt16LE(ctypeIndex + ((c >>> 8) << 1));
    const leaf = ctypeIndex + sort.readUInt16LE(row + (((c >>> 4) & 15) << 1));
    const entry = ctypeStart + 4 + sort[leaf + (c & 15)] * 6;
    sort.copy(flatCtype, c * 6, entry, entry + 6);
  }
  if (createHash("sha256").update(flatCtype).digest("hex") !==
      "3a86c2f66777be7ab263c859cb3e6fbc90d0ecae5a95b5ad50513c843570fe9a")
    throw Error("Unexpected flattened Wine ctype test reference");
  writeFileSync(join(work, "wine-ctype-reference.inc"),
      Array.from({ length: 65536 }, (_, c) =>
        "{" + [0, 2, 4].map(i => flatCtype.readUInt16LE(c * 6 + i)).join(",") + "},").join("\n"));
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-iquote", ".",
      "-c", join(here, "kernelbase-ctype.c"), "-o", "kernelbase-ctype.obj");
  for (const [name, imports] of [["kernelbase-ctype", []], ["api-set-ctype", ["core-string.lib"]]])
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
        "/nodefaultlib", "/out:" + join(out, name + ".exe"), "kernelbase-ctype.obj",
        ...imports, "kernelbase.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "kernelbase-codepage.c"), "-o", "kernelbase-codepage.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
      "/out:" + join(out, "kernelbase-codepage.exe"), "kernelbase-codepage.obj", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-c", join(here, "../../wine/dlls/comdlg32-common.c"), "-o", "comdlg32-common-library.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/entry:Comdlg32Initialize", "/nodefaultlib",
      "/def:comdlg32-common-test.def", "/implib:comdlg32-common-test.lib",
      "/out:" + join(out, "comdlg32-common-fixture.dll"), "comdlg32-common-library.obj", "kernel32.lib");
  for (const [name, flags] of [["comdlg32-common", []], ["comdlg32-common-thread", ["-DCOMDLG_THREADS"]]]) {
    run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
        ...flags, "-c", join(here, "comdlg32-common.c"), "-o", name + ".obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
        "/out:" + join(out, name + ".exe"), name + ".obj", "comdlg32-common-test.lib", "kernel32.lib", "msvcrt.lib");
  }
  const winCc = [
    zig,
    "cc",
    "-target",
    "x86_64-windows-msvc",
    "-O2",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-c",
  ];
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-argv.c"), "-o", "shell-argv.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-argv.exe"),
      "shell-argv.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-fileinfo.c"), "-o", "shell-fileinfo.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-fileinfo.exe"),
      "shell-fileinfo.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-drop.c"), "-o", "shell-drop.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-drop.exe"),
      "shell-drop.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-drag-accept.c"), "-o", "shell-drag-accept.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-drag-accept.exe"),
      "shell-drag-accept.obj", "shell32.lib", "user32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-reveal.c"), "-o", "shell-reveal.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-reveal.exe"),
      "shell-reveal.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-known-folders.c"), "-o", "shell-known-folders.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-known-folders.exe"),
      "shell-known-folders.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-c", join(here, "shell-known-folder-item.c"), "-o", "shell-known-folder-item.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-known-folder-item.exe"),
      "shell-known-folder-item.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-c", join(here, "shell-known-folder-pidl.c"), "-o", "shell-known-folder-pidl.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-known-folder-pidl.exe"),
      "shell-known-folder-pidl.obj", "shell32.lib", "kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
      "-c",join(here,"custom-cursor.c"),"-o","custom-cursor.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"custom-cursor.exe"),"custom-cursor.obj","kernel32.lib","user32.lib","gdi32.lib");
  writeFileSync(join(work,"color-test.def"),"LIBRARY comdlg32.dll\nEXPORTS\nChooseColorW\nChooseColorA\nCommDlgExtendedError\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","color-test.def","-l","color-test.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
      "-c",join(here,"choose-color.c"),"-o","choose-color.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"choose-color.exe"),"choose-color.obj","color-test.lib","kernel32.lib","user32.lib");
  writeFileSync(join(work,"spirv-sum.inc"),sumWords.join(","));
  writeFileSync(join(work,"spirv-address.inc"),addressWords.join(","));
  writeFileSync(join(work,"spirv-graphics.inc"),graphicsSource());
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-idirafter",join(wine,"include"),
      "-iquote",work,"-c",join(here,"vulkan-requirements.c"),"-o","vulkan-requirements.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"vulkan-requirements.exe"),"vulkan-requirements.obj","kernel32.lib");
  for (const [name, flags] of [["shell-exec", []], ["shell-exec-child", ["-DSHELL_EXEC_CHILD"]]]) {
    run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
        ...flags, "-c", join(here, "shell-exec.c"), "-o", name + ".obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"),
        name + ".obj", "shell32.lib", "kernel32.lib", "msvcrt.lib");
  }
  writeFileSync(join(work,"shell-path-ordinal.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalCreatePath @28 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-path-ordinal.def","-l","shell-path-ordinal.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-path-ordinal.c"),"-o","shell-path-ordinal.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-path-ordinal.exe"),"shell-path-ordinal.obj",
    "shell-path-ordinal.lib","shell32.lib","kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-items.c"), "-o", "shell-items.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-items.exe"),
      "shell-items.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-item-array.c"), "-o", "shell-item-array.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-item-array.exe"),
      "shell-item-array.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-c", join(here, "shell-single-item-array.c"), "-o", "shell-single-item-array.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
      "/nodefaultlib", "/out:" + join(out, "shell-single-item-array.exe"),
      "shell-single-item-array.obj", "shell32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-recent.c"), "-o", "shell-recent.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-recent.exe"),
      "shell-recent.obj", "shell32.lib", "kernel32.lib", "msvcrt.lib");
  writeFileSync(join(work,"shell-change-notify.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalNotifyRegister @2 NONAME\nOrdinalNotifyDeregister @4 NONAME\n"
    +"OrdinalNotifyLock @644 NONAME\nOrdinalNotifyUnlock @645 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-change-notify.def","-l","shell-change-notify-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-change-notify.c"),"-o","shell-change-notify.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-change-notify.exe"),"shell-change-notify.obj",
    "shell32.lib","shell-change-notify-ord.lib","user32.lib","kernel32.lib");
  writeFileSync(join(work,"shell-watch-notify.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalWatchRegister @2 NONAME\nOrdinalWatchDeregister @4 NONAME\n"
    +"OrdinalWatchLock @644 NONAME\nOrdinalWatchUnlock @645 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-watch-notify.def","-l","shell-watch-notify-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-watch-notify.c"),"-o","shell-watch-notify.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-watch-notify.exe"),"shell-watch-notify.obj",
    "shell32.lib","shell-watch-notify-ord.lib","user32.lib","kernel32.lib","msvcrt.lib");
  writeFileSync(join(work,"shell-cabinet-state.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalReadCabinetState @654 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-cabinet-state.def","-l","shell-cabinet-state-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-cabinet-state.c"),"-o","shell-cabinet-state.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-cabinet-state.exe"),"shell-cabinet-state.obj",
    "shell32.lib","shell-cabinet-state-ord.lib","kernel32.lib");
  writeFileSync(join(work,"shell-settings.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalShellSettings @68 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-settings.def","-l","shell-settings-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-settings.c"),"-o","shell-settings.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-settings.exe"),"shell-settings.obj",
    "shell32.lib","shell-settings-ord.lib","kernel32.lib");
  writeFileSync(join(work,"shell-path-alloc.def"),"LIBRARY shell32.dll\nEXPORTS\nOrdinalPathAlloc @853 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-path-alloc.def","-l","shell-path-alloc-ord.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-path-idlist.c"), "-o", "shell-path-idlist.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-path-idlist.exe"),
      "shell-path-idlist.obj", "shell32.lib", "shell-path-alloc-ord.lib", "kernel32.lib");
  writeFileSync(join(work, "shell-policy-ordinal.def"),
      "LIBRARY shell32.dll\nEXPORTS\nOrdinalRestricted @100 NONAME\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "shell-policy-ordinal.def", "-l", "shell-policy-ordinal.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-restricted.c"), "-o", "shell-restricted.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-restricted.exe"),
      "shell-restricted.obj", "shell-policy-ordinal.lib", "kernel32.lib");
  writeFileSync(join(work, "shell-simple-ordinal.def"),
      "LIBRARY shell32.dll\nEXPORTS\nOrdinalSimpleIDList @162 NONAME\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "shell-simple-ordinal.def", "-l", "shell-simple-ordinal.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-simple-idlist.c"), "-o", "shell-simple-idlist.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-simple-idlist.exe"),
      "shell-simple-idlist.obj", "shell-simple-ordinal.lib", "shell32.lib", "kernel32.lib");
  writeFileSync(join(work, "shell-temp-ordinal.def"),
      "LIBRARY shell32.dll\nEXPORTS\nOrdinalTemporary @714 NONAME\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "shell-temp-ordinal.def", "-l", "shell-temp-ordinal.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-temporary.c"), "-o", "shell-temporary.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-temporary.exe"),
      "shell-temporary.obj", "shell-temp-ordinal.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "shell-csidl.c"), "-o", "shell-csidl.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "shell-csidl.exe"),
      "shell-csidl.obj", "shell32.lib", "kernel32.lib");
  writeFileSync(join(work,"shell-clone-special-ordinal.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalCloneSpecial @89 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-clone-special-ordinal.def","-l","shell-clone-special-ordinal.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-clone-special.c"),"-o","shell-clone-special.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-clone-special.exe"),"shell-clone-special.obj","shell-clone-special-ordinal.lib",
    "shell32.lib","kernel32.lib");
  const cwdCC=[zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector","-c"];
  for (const [name,flags] of [["shell-cwd",[]],["shell-cwd-child",["-DCWD_FIXTURE_CHILD"]]]) {
    run(...cwdCC, ...flags, join(here, "shell-cwd.c"), "-o", name+".obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out,name+".exe"),
      name+".obj", "shell32.lib", "kernel32.lib");
  }
  run(...cwdCC, "-DCWD_FIXTURE_DLL", join(here, "shell-cwd.c"), "-o", "shell-cwd-dll.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
    "/out:" + join(out,"cwd-test.dll"), "shell-cwd-dll.obj");
  for (const [name,flags] of [["shell-array-parent",[]],["shell-parent-array-allocator",["-DBUILD_PARENT_ARRAY_ALLOCATOR"]]]) {
    run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",...flags,
      "-c",join(here,"shell-array-parent.c"),"-o",name+".obj");
    const binary=flags.length ? ["/dll","/noentry"] : ["/subsystem:console","/entry:start","/fixed"];
    run(zig,"lld-link","/machine:x64",...binary,"/nodefaultlib",
      "/out:"+join(out,name+(flags.length?".dll":".exe")),name+".obj",
      ...(flags.length?[]:["shell32.lib"]),"kernel32.lib");
  }
  writeFileSync(join(work,"shell-drive-type.def"),"LIBRARY shell32.dll\nEXPORTS\nOrdinalDriveType @64 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-drive-type.def","-l","shell-drive-type-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-drive-type.c"),"-o","shell-drive-type.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-drive-type.exe"),"shell-drive-type.obj","shell-drive-type-ord.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"urlmon-security.c"),"-o","urlmon-security.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"urlmon-security.exe"),"urlmon-security.obj","kernel32.lib");
  writeFileSync(join(work,"shell-explorer-role.def"),
    "LIBRARY shell32.dll\nEXPORTS\nOrdinalDesktopExplorerRole @942 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-explorer-role.def","-l","shell-explorer-role-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-explorer-role.c"),"-o","shell-explorer-role.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-explorer-role.exe"),"shell-explorer-role.obj","shell-explorer-role-ord.lib","kernel32.lib");
  writeFileSync(join(work,"shell-explorer-forward.def"),
    "LIBRARY Windows.Storage.dll\nEXPORTS\nGlobal_WindowsStorage_esServerMode=NeverLoadGuestRole.Mode\n");
  for (const mode of [1,2,3,4]) {
    run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-DBUILD_ROLE_PROVIDER","-DROLE_PROVIDER_KIND="+mode,
      "-c",join(here,"shell-explorer-role.c"),"-o","shell-explorer-provider.obj");
    run(zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
      ...(mode===4 ? ["/def:shell-explorer-forward.def"] : []),
      "/out:"+join(out,"windows-storage-role-"+mode+".dll"),"shell-explorer-provider.obj");
  }
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"shell-bind-parent.c"),"-o","shell-bind-parent.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"shell-bind-parent.exe"),"shell-bind-parent.obj","shell32.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-bind-to-object.c"),"-o","shell-bind-to-object.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-bind-to-object.exe"),"shell-bind-to-object.obj","shell32.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-item-with-parent.c"),"-o","shell-item-with-parent.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-item-with-parent.exe"),"shell-item-with-parent.obj","shell32.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-desktop-folder.c"),"-o","shell-desktop-folder.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-desktop-folder.exe"),"shell-desktop-folder.obj","shell32.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-c",join(here,"shell-bind-folder-idlist-parent.c"),"-o","shell-bind-folder-idlist-parent.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-bind-folder-idlist-parent.exe"),"shell-bind-folder-idlist-parent.obj",
    "shell32.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-DEXECUTE_TEST_BIND_PARENT_EX","-c",join(here,"shell-bind-folder-idlist-parent.c"),"-o","shell-bind-folder-idlist-parent-ex.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"shell-bind-folder-idlist-parent-ex.exe"),"shell-bind-folder-idlist-parent-ex.obj",
    "shell32.lib","kernel32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"shell-pidl-array.c"),"-o","shell-pidl-array.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"shell-pidl-array.exe"),"shell-pidl-array.obj","shell32.lib","kernel32.lib");
  writeFileSync(join(work, "shell-pidl-equal.def"),
      "LIBRARY shell32.dll\nEXPORTS\nTestILIsEqual @21 NONAME\nTestILIsParent @23 NONAME\nTestILFindChild @24 NONAME\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","shell-pidl-equal.def","-l","shell-pidl-equal-ord.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"shell-pidl-equal.c"),"-o","shell-pidl-equal.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,"shell-pidl-equal.exe"),"shell-pidl-equal.obj","shell-pidl-equal-ord.lib",
      "shell32.lib","kernel32.lib");
  writeFileSync(join(work, "shell-ordinals.def"),
      "LIBRARY shell32.dll\nEXPORTS\nILFindLastID @16 NONAME\nILRemoveLastID @17 NONAME\nILClone @18 NONAME\nILCloneFirst @19 NONAME\nILCombine @25 NONAME\nILGetSize @152 NONAME\nILGetNext @153 NONAME\nILFree @155 NONAME\nSHFree @195 NONAME\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "shell-ordinals.def", "-l", "shell-ordinals.lib");
  for (const [name, flag] of [["shell-pidls", []], ["shell-pidls-com", ["-DUSE_TASK_ALLOCATOR"]]]) {
    run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
        ...flag, "-c", join(here, "shell-pidls.c"), "-o", name + ".obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"),
        name + ".obj", "shell-ordinals.lib", "kernel32.lib");
  }
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-DBUILD_TASK_ALLOCATOR", "-c", join(here, "shell-pidls.c"), "-o", "shell-allocator.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
      "/out:" + join(out, "shell-allocator.dll"), "shell-allocator.obj");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "registry.c"), "-o", "registry.obj");
  run(zig, "rc", "/fo", "registry.res", "--", join(here, "registry.rc"));
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/base:0x140010000", "/nodefaultlib", "/out:registry.exe",
      "registry.obj", "registry.res", "kernel32.lib", "advapi32.lib");
  copyFileSync(join(work, "registry.exe"), join(out, "registry.exe"));
  // Import the Unicode setter through the registry contract used by System32 DLLs.
  // Keep the ANSI calls on ADVAPI32 to exercise both routes in the same PE.
  writeFileSync(join(work, "registry-l2.def"),
    "LIBRARY api-ms-win-core-registry-l2-1-0.dll\nEXPORTS\nRegSetValueW\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "registry-l2.def", "-l", "registry-l2.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "provider-writes.c"), "-o", "provider-writes.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "provider-writes.exe"),
      "provider-writes.obj", "kernel32.lib", "registry-l2.lib", "advapi32.lib");
  run(zig, "cc", "-target", "x86-windows-gnu", "-O2", "-ffreestanding",
      "-DEXECUTE_REGISTRY32", "-c", join(here, "registry.c"), "-o", "registry32.obj");
  run(zig, "lld-link", "/machine:x86", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "registry32.exe"),
      "registry32.obj", "i386-kernel32.lib", "i386-advapi32.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-com.c"),"-o","wow64-com.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-com.exe"),"wow64-com.obj",
      "i386-kernel32.lib","i386-ole32.lib","i386-rpcrt4.lib");
  writeFileSync(join(work,"embedded-object.def"),[
    "LIBRARY ole32.dll","EXPORTS","OleInitialize","OleUninitialize","CoRegisterClassObject",
    "CoRevokeClassObject","CreateILockBytesOnHGlobal","StgCreateDocfileOnILockBytes",
    "OleIsRunning","OleSetContainedObject","OleLockRunning","OleCreate","OleRun","",
  ].join("\n"));
  run(zig,"dlltool","-m","i386:x86-64","-d","embedded-object.def","-l","embedded-object.lib");
  for (const wow of [false,true]) {
    run(zig,"cc","-target",wow ? "x86-windows-gnu" : "x86_64-windows-gnu","-O2","-ffreestanding",
        "-fno-builtin","-fno-stack-protector","-c",join(here,"embedded-object.c"),"-o","embedded-object.obj");
    run(zig,"lld-link",wow ? "/machine:x86" : "/machine:x64","/subsystem:console","/entry:start",
        "/fixed","/nodefaultlib",...(wow ? ["/safeseh:no"] : []),
        "/out:"+join(out,wow ? "wow64-embedded-object.exe" : "embedded-object.exe"),"embedded-object.obj",
        ...(wow ? ["i386-kernel32.lib","i386-ole32.lib"] : ["kernel32.lib","embedded-object.lib"]));
  }
  for (const server of [false,true]) {
    run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
        ...(server ? ["-DTEST_CLASS_SERVER"] : []),"-c",join(here,"wow64-winrt.c"),"-o","wow64-winrt.obj");
    run(zig,"lld-link","/machine:x86","/nodefaultlib","/safeseh:no",
        ...(server ? ["/dll","/noentry","/base:0x60500000","/export:DllGetActivationFactory=_DllGetActivationFactory@8",
                       "/out:"+join(out,"winrt-probe.dll")] :
                     ["/subsystem:console","/entry:start","/fixed","/out:"+join(out,"wow64-winrt.exe")]),
        "wow64-winrt.obj","i386-kernel32.lib");
  }
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-startup.c"),"-o","wow64-startup.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-startup.exe"),"wow64-startup.obj",
      "i386-kernel32.lib","i386-shell32.lib","i386-winmm.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-process.c"),"-o","wow64-process.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-process.exe"),"wow64-process.obj",
      "i386-kernel32.lib","i386-shell32.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-registry.c"),"-o","wow64-registry.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-registry.exe"),"wow64-registry.obj",
      "i386-kernel32.lib","i386-advapi32.lib","i386-iphlpapi.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-crt.c"),"-o","wow64-crt.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-crt.exe"),"wow64-crt.obj",
      "i386-kernel32.lib","i386-msvcrt.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-offline.c"),"-o","wow64-offline.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-offline.exe"),"wow64-offline.obj",
      "i386-kernel32.lib","i386-iphlpapi.lib","i386-ws2_32.lib","i386-wininet.lib","i386-shlwapi.lib");
  for (const [dll,entry] of [["kernel32","FatalAppExitA"],["vulkan-1","vkEnumerateInstanceVersion"],
                              ["windowscodecs","WICConvertBitmapSource"],
                              ["api-ms-win-crt-stdio-l1-1-0","_fgetchar"],
                              ["dsound","DirectSoundCreate8 @11 NONAME"],["oleaut32","LoadTypeLib @161 NONAME"]]) {
    writeFileSync(join(work,"defer-"+dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+entry+"\n");
    run(zig,"dlltool","-m","i386:x86-64","-d","defer-"+dll+".def","-l","defer-"+dll+".lib");
  }
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"winsock-offline.c"),"-o","winsock-offline.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"winsock-offline.exe"),"winsock-offline.obj","kernel32.lib","ws2_32.lib");
  for (const x86 of [false,true]) {
    run(zig,"cc","-target",x86 ? "x86-windows-gnu" : "x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-c",join(here,"winsock-host.c"),"-o","winsock-host.obj");
    run(zig,"lld-link","/subsystem:console","/entry:start","/nodefaultlib",
        ...(x86 ? ["/machine:x86","/fixed","/safeseh:no","/out:"+join(out,"wow64-network.exe"),
                    "i386-kernel32.lib","i386-ws2_32.lib","i386-iphlpapi.lib"] :
                  ["/machine:x64","/out:"+join(out,"winsock-host.exe"),"kernel32.lib","ws2_32.lib","iphlpapi.lib"]),
        "winsock-host.obj");
  }
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"desktop-imports.c"),"-o","desktop-imports.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"desktop-imports.exe"),"desktop-imports.obj","kernel32.lib",
      "defer-kernel32.lib","defer-vulkan-1.lib","defer-dsound.lib","defer-windowscodecs.lib");
  // Exercise exactly the same imports one level down the dependency graph.
  run(zig,"lld-link","/machine:x64","/dll","/noentry","/export:start","/nodefaultlib",
      "/out:"+join(out,"desktop-backend.dll"),"/implib:desktop-backend.lib",
      "desktop-imports.obj","kernel32.lib","defer-kernel32.lib","defer-vulkan-1.lib","defer-dsound.lib","defer-windowscodecs.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"desktop-backend.c"),"-o","desktop-backend.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:entry","/nodefaultlib",
      "/out:"+join(out,"desktop-backend.exe"),"desktop-backend.obj","desktop-backend.lib");
  writeFileSync(join(work,"wic-com.def"),"LIBRARY ole32.dll\nEXPORTS\nCoInitializeEx\nCoCreateInstance\nCoUninitialize\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","wic-com.def","-l","wic-com.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"windowscodecs.c"),"-o","wic-test.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"windowscodecs.exe"),"wic-test.obj","kernel32.lib","msvcrt.lib","wic-com.lib","windowscodecs.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-DTEST_PLUGIN","-c",join(here,"desktop-backend.c"),"-o","desktop-plugin.obj");
  run(zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
      "/out:"+join(out,"desktop-plugin.dll"),"desktop-plugin.obj","defer-kernel32.lib","defer-oleaut32.lib",
      "defer-api-ms-win-crt-stdio-l1-1-0.lib");
  // Link the constructor by ordinal and the enumerator by name.
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"wow64-dsound.c"),"-o","amd64-dsound.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"amd64-dsound.exe"),"amd64-dsound.obj","kernel32.lib","defer-dsound.lib","dsound.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"gdi-images.c"),"-o","gdi-images.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"gdi-images.exe"),"gdi-images.obj","kernel32.lib","msimg32.lib","gdi32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"amd64-wininet.c"),"-o","amd64-wininet.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"amd64-wininet.exe"),"amd64-wininet.obj","kernel32.lib","wininet.lib","wintrust.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"amd64-dbghelp.c"),"-o","amd64-dbghelp.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"amd64-dbghelp.exe"),"amd64-dbghelp.obj","kernel32.lib","dbghelp.lib");
  // These link inputs deliberately have no implementing PE in the fixture.
  for (const [dll,entry] of [["kernel32","GetLargePageMinimum@0"],["d3d9","Direct3DCreate9@4"],
                              ["dbghelp","MiniDumpReadDumpStream@20"],
                              ["oleaut32","SysAllocString@4 @2 NONAME"]]) {
    writeFileSync(join(work,"lazy-"+dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+entry+"\n");
    run(zig,"dlltool","-m","i386","-k","-d","lazy-"+dll+".def","-l","lazy-"+dll+".lib");
  }
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"wow64-imports.c"),"-o","wow64-imports.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"wow64-imports.exe"),"wow64-imports.obj",
      "i386-kernel32.lib","lazy-kernel32.lib","lazy-d3d9.lib","lazy-oleaut32.lib");
  copyFileSync(join(here, "activation-context.manifest"), join(work, "activation-context.manifest"));
  writeFileSync(join(work, "activation-context.rc"), '1 24 "activation-context.manifest"\n');
  run(zig, "rc", "/fo", "activation-context.res", "activation-context.rc");
  // All DLLs deliberately collide with the EXE's base. The static DLL
  // contributes the import library, the others must load only on demand.
  const moduleCc=["cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",join(here,"wow64-module.c"),"-o","wow64-module.obj"];
  for (const [index,lib] of ["wow-static","wow-dynamic","wow-reject"].entries()) {
    const forwards=index===0 ? "Relay=kernel32.GetCurrentProcessId\nDynamic=wow-dynamic.Probe\n"+
      "Ordinal=wow-dynamic.#12\nCycle=wow-static.Cycle\n" : "";
    writeFileSync(join(work,lib+".def"),"LIBRARY "+lib+".dll\nEXPORTS\nProbe @12\n"+forwards);
    run(zig,...moduleCc,"-DMODULE_KIND="+(index+1));
    run(zig,"lld-link","/machine:x86","/dll","/entry:DllMain","/base:0x400000","/dynamicbase",
        "/nodefaultlib","/safeseh:no","/def:"+lib+".def","/implib:"+lib+".lib",
        "/out:"+join(out,lib+".dll"),"wow64-module.obj","i386-kernel32.lib","lazy-kernel32.lib","lazy-dbghelp.lib");
  }
  run(zig,...moduleCc);
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/base:0x400000",
      "/nodefaultlib","/safeseh:no","/out:"+join(out,"wow64-module.exe"),
      "wow64-module.obj","wow-static.lib","i386-kernel32.lib");
  // Use the normal resource compiler for palette, truncated and ARGB DIBs.
  for (const [file,width,height,depth,palette,rows] of [
    ["palette-strip",3,2,4,[0xff0000,0x0000ff],[0x1011,0]],
    ["short-strip",1,2,24,[],[0xff00]],
    ["alpha-strip",1,1,32,[],[0x7f123456]],
  ]) {
    const data=Buffer.alloc(54+4*(palette.length+rows.length));
    data.write("BM");
    data.writeUInt32LE(data.length,2);
    data.writeUInt32LE(54+palette.length*4,10);
    data.writeUInt32LE(40,14);
    data.writeUInt32LE(width,18);
    data.writeUInt32LE(height,22);
    data.writeUInt16LE(1,26);
    data.writeUInt16LE(depth,28);
    data.writeUInt32LE(height*4,34);
    data.writeUInt32LE(palette.length,46);
    [...palette,...rows].forEach((v,i)=>data.writeUInt32LE(v,54+i*4));
    writeFileSync(join(work,file+".bmp"),data);
  }
  // A 2 x 2 indexed icon with an AND mask over the bottom-right blue pixel.
  {
    const icon=Buffer.alloc(22+64);
    [0,1,1,0x0202,2,1,8].forEach((v,i)=>icon.writeUInt16LE(v,i*2));
    [64,22,40,2,4,0x00080001,0,8,0,0,2,0,
      0xff0000,0x0000ff,0x0100,0x0100,0x40,0].forEach((v,i)=>icon.writeUInt32LE(v,14+i*4));
    writeFileSync(join(work,"palette-icon.ico"),icon);
  }
  run(zig,"rc","/fo","wow64-imagelist.res","--",join(here,"wow64-imagelist.rc"));
  for (const [name,source] of [["gdi-fonts","wow64-fonts.c"],["gdi-emf","wow64-emf.c"],["ole-storage","wow64-storage.c"],["icon-planes","wow64-imagelist.c"],["gdiplus-png","wow64-png.c"],["ole-rot","wow64-rot.c"]]) {
    run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        "-fno-stack-protector","-c",join(here,source),"-o",name+".obj");
    run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
        "/out:"+join(out,name+".exe"),name+".obj","kernel32.lib",...(name==="gdi-fonts" || name==="gdi-emf" ? ["gdi32.lib"] : []),
        ...(name==="gdi-fonts" ? ["user32.lib"] : []),
        ...(name==="icon-planes" ? ["gdi32.lib","user32.lib","wow64-imagelist.res"] : []));
  }
  for (const name of ["wow64-arithmetic","wow64-actctx","wow64-automation","wow64-memory","wow64-exception","wow64-clocks","wow64-locale","wow64-sync","wow64-package","wow64-profile","wow64-fonts","wow64-emf","wow64-storage","wow64-imagelist","wow64-png","wow64-rot","wow64-text-services","wow64-oleacc","wow64-mime","wow64-urlmon-security","wow64-trace","wow64-crypto","wow64-mfplat","wow64-psapi","wow64-workstation","wow64-waits","wow64-threads","wow64-multimedia","wow64-dsound","wow64-openal"]) {
    run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
        ...(name==="wow64-exception" ? ["-fno-omit-frame-pointer","-iquote",".","-idirafter",join(wine,"include")] : []),
        "-fno-stack-protector","-c",join(here,name==="wow64-urlmon-security" ? "urlmon-security.c" :
            name==="wow64-text-services" ? "text-services.c" : name+".c"),
        "-o",name+".obj");
    run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
        "/safeseh:no","/out:"+join(out,name+".exe"),name+".obj","i386-kernel32.lib",
        ...(name==="wow64-actctx" ? ["/manifest:no","activation-context.res"] : []),
        ...(name==="wow64-mime" ? ["i386-ole32.lib"] : []),
        ...(name==="wow64-trace" ? ["i386-advapi32.lib"] : []),
        ...(name==="wow64-psapi" ? ["i386-psapi.lib"] : []),
        ...(name==="wow64-workstation" ? ["i386-wkscli.lib","i386-netutils.lib"] : []),
        ...(name==="wow64-fonts" || name==="wow64-emf" ? ["i386-gdi32.lib"] : []),
        ...(name==="wow64-fonts" ? ["graphics-user32.lib"] : []),
        ...(name==="wow64-text-services" ? ["i386-msctf.lib","i386-oleaut32.lib","i386-msvcrt.lib"] : []),
        ...(name==="wow64-oleacc" ? ["graphics-user32.lib"] : []),
        ...(name==="wow64-imagelist" ? ["graphics-user32.lib","i386-gdi32.lib","i386-comctl32.lib","wow64-imagelist.res"] : []),
        ...(name==="wow64-crypto" ? ["i386-advapi32.lib","i386-bcrypt.lib","i386-msvcrt.lib"] : []),
        ...(name==="wow64-threads" ? ["/section:.shared,RWS","i386-advapi32.lib","i386-wtsapi32.lib"] : []),
        ...(name==="wow64-dsound" ? ["i386-dsound.lib"] : []),
        ...(name==="wow64-openal" ? ["i386-openal32.lib"] : []),
        ...(name==="wow64-threads" || name==="wow64-multimedia" ? ["i386-winmm.lib"] : []));
  }
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"wow64-memory-walk.c"),"-o","wow64-memory-walk.obj");
  for (const wide of [false,true]) {
    const name=wide ? "wow64-memory-walk-wide.exe" : "wow64-memory-walk.exe";
    run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
        "/safeseh:no",wide ? "/largeaddressaware" : "/largeaddressaware:no","/out:"+join(out,name),
        "wow64-memory-walk.obj","i386-kernel32.lib");
  }
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"gdi-regions.c"),"-o","gdi-regions32.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/safeseh:no","/out:"+join(out,"gdi-regions32.exe"),"gdi-regions32.obj","i386-kernel32.lib","i386-gdi32.lib");
  run(...winCc.map(arg => arg === "x86_64-windows-msvc" ? "x86_64-windows-gnu" : arg), join(here,"kernel32-fls.c"), "-o", "kernel32-fls-fixture.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"kernel32-fls.exe"),"kernel32-fls-fixture.obj","kernel32.lib");
  run(...winCc, "-DTLS_DLL", join(here, "static-tls.c"), "-o", "tls-dll.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib",
      "/out:" + join(out, "static-tls.dll"), "/implib:static-tls.lib",
      "tls-dll.obj", "msvcrt.lib");
  run(...winCc, join(here, "static-tls.c"), "-o", "tls-exe.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "static-tls.exe"),
      "tls-exe.obj", "static-tls.lib", "kernel32.lib", "msvcrt.lib", "ntdll.lib");
  run(...winCc, "-DBUILD_DELAY_HELPER", join(here, "delay-import.c"), "-o", "tls-delay-helper.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/delayload:static-tls.dll", "/out:" + join(out, "static-tls-delay.exe"),
      "tls-exe.obj", "tls-delay-helper.obj", "static-tls.lib", "kernel32.lib", "msvcrt.lib", "ntdll.lib");
  run(zig, "cc", "-target", "x86_64-windows-msvc", "-c",
      join(here, "main-stack.s"), "-o", "main-stack.obj");
  for (const [arch,obj,lib] of [["x86","wow64-arithmetic","i386-kernel32"],["x64","main-stack","kernel32"]]) {
    for (const name of ["parameterized-iid","shell-task-allocator","shlwapi-strret","legacy-string"]) {
      run(zig,"cc","-target",arch==="x86"?"x86-windows-gnu":"x86_64-windows-gnu",
          "-O2","-ffreestanding","-fno-builtin","-fno-stack-protector","-c",
          join(here,name+".c"),"-o",name+".obj");
      run(zig,"lld-link","/machine:"+arch,"/subsystem:console","/entry:start","/fixed","/nodefaultlib",
          "/safeseh:no","/out:"+join(out,name+"-"+arch+".exe"),name+".obj",lib+".lib");
    }
    if (arch==="x86") {
      const compile=(name,...flags)=>run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding",
        "-fno-builtin","-fno-stack-protector",...flags,"-c",join(here,name+".c"),"-o",name+"32.obj");
      compile("shell-array-parent","-DBUILD_PARENT_ARRAY_ALLOCATOR");
      run(zig,"lld-link","/lldmingw","/machine:x86","/dll","/noentry","/nodefaultlib","/safeseh:no","/kill-at",
        "/out:"+join(out,"shell-parent-array-allocator32.dll"),"shell-array-parent32.obj","i386-kernel32.lib");
      compile("shell-desktop-folder");
      run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
        "/safeseh:no","/out:"+join(out,"shell-desktop-folder32.exe"),"shell-desktop-folder32.obj",
        "i386-shell32.lib","i386-kernel32.lib");
    }
    run(zig, "lld-link", "/machine:"+arch, "/subsystem:console", "/entry:start", "/align:8192",
        "/fixed", "/nodefaultlib", "/safeseh:no", "/out:"+join(out,"pe-alignment-"+arch+".exe"),
        obj+".obj", lib+".lib");
  }
  run(...winCc, join(here, "x87-startup.c"), "-o", "x87-startup.obj");
  for (const [name, entry] of [["x87-main-startup", "start"], ["x87-thread-startup", "threaded_start"]]) {
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:" + entry,
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"), "x87-startup.obj", "kernel32.lib");
  }
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:large",
      "/fixed", "/nodefaultlib", "/stack:8388608,4096", "/out:" + join(out, "main-stack-large.exe"),
      "main-stack.obj", "kernel32.lib");
  for (const [name, entry] of [["main-stack", "start"], ["main-stack-guard", "guard"], ["main-stack-overflow", "overflow"]]) {
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:" + entry,
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"), "main-stack.obj", "kernel32.lib");
  }
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "dwm-api.c"), "-o", "dwm-api.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "dwm-api.exe"),
      "dwm-api.obj", "kernel32.lib", "dwmapi.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-DDWM_BROWSER", "-c", join(here, "dwm-api.c"), "-o", "dwm-browser.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "dwm-browser.exe"),
      "dwm-browser.obj", "kernel32.lib", "user32.lib", "gdi32.lib", "dwmapi.lib", "msvcrt.lib");
  run(zig, "c++", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-fno-exceptions", "-fno-rtti", "-c", join(here, "dcomp-browser.cpp"), "-o", "dcomp-browser.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "dcomp-browser.exe"),
      "dcomp-browser.obj", "kernel32.lib", "user32.lib", "gdi32.lib", "dcomp.lib", "msvcrt.lib", "ntdll.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gui-basics.c"), "-o", "gui-basics.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gui-basics.exe"),
      "gui-basics.obj", "kernel32.lib", "user32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "window-band.c"), "-o", "window-band.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "window-band.exe"),
      "window-band.obj", "kernel32.lib", "user32.lib");
  // Exercise the same API-set import as Windows App Runtime, not a loader override.
  writeFileSync(join(work, "window-destroy-api.def"),
    "LIBRARY api-ms-win-rtcore-ntuser-private-l1-1-0.dll\nEXPORTS\nIsWindowInDestroy\n");
  run(zig, "dlltool", "-m", "i386:x86-64", "-d", "window-destroy-api.def",
    "-l", "window-destroy-api.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
    "-c", join(here, "window-destroy.c"), "-o", "window-destroy.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
    "/fixed", "/nodefaultlib", "/out:" + join(out, "window-destroy.exe"),
    "window-destroy.obj", "window-destroy-api.lib", "user32.lib", "kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-msvc", "-I.", "-c",
      join(here, "win32u-window.S"), "-o", "win32u-window-asm.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
      "/out:" + join(out, "win32u.dll"), "/implib:fixture-win32u.lib",
      "/export:NtUserCallHwnd", "/export:NtUserCallHwndParam", "/export:NtUserSetWindowLong",
      "/export:NtUserSetWindowLongPtr", "/export:NtUserRegisterWindowMessage",
      "/export:NtUserGetClipboardFormatName", "/export:NtUserGetProcessDpiAwarenessContext",
      "/export:NtUserGetAsyncKeyState", "/export:NtUserGetCursorPos",
      "/export:NtUserGetClassName", "/export:NtUserGetForegroundWindow", "/export:NtUserGetThreadState",
      "/export:NtUserInternalGetWindowText", "/export:NtUserMessageCall", "/export:NtUserGetAncestor",
      "/export:NtUserGetGUIThreadInfo", "/export:NtUserCallNoParam", "/export:NtUserGetKeyboardState",
      "/export:NtUserGetKeyState", "/export:NtUserSetFocus", "/export:NtUserBuildHwndList",
      "/export:NtUserQueryWindow", "/export:NtUserGetProp", "/export:NtUserSetProp", "/export:NtUserRemoveProp",
      "/export:NtUserCallTwoParam", "/export:NtDxgkIsFeatureEnabled", "/export:NtDxgkEnumAdapters3",
      "win32u-window-asm.obj");
  for (const flavor of ["compact","wine"]) {
    const wine=flavor==="wine";
    run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-iquote", ".",
      ...(wine ? ["-DTEST_WINE_WIN32U"] : []), "-c", join(here, "clipboard-formats.c"), "-o", "clipboard-formats.obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:"+join(out,`clipboard-formats-${flavor}.exe`),
      "clipboard-formats.obj", "kernel32.lib", ...(wine ? ["fixture-win32u.lib"] : ["user32.lib"]));
  }
  for (const [api, flavor] of ["style","identity","geometry","properties","monitor"].flatMap(api =>
    ["compact","wine"].map(flavor => [api,flavor]))) {
    const wine = flavor === "wine";
    const source = "window-" + api;
    run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-iquote", ".",
      ...(wine ? ["-DTEST_WINE_WIN32U"] : []), "-c", join(here, source+".c"), "-o", source+".obj");
    run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, `${source}-${flavor}.exe`),
      ...(api==="identity" ? ["/export:FocusProbeProc", "/implib:focus-probe.lib", "guest-gui.obj"] : []), source+".obj", "user32.lib", "kernel32.lib", "msvcrt.lib", ...(wine ? ["fixture-win32u.lib"] : []));
  }
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-iquote", ".",
      "-iquote", join(here, "../../process"),
      "-c", join(here, "dialog-control-text.c"), "-o", "dialog-control-text.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/export:DlgTextProbeProc", "/implib:dialog-control-text.lib",
      "/out:" + join(out, "dialog-control-text.exe"),
      "dialog-control-text.obj", "guest-gui.obj", "kernel32.lib", "user32.lib");
  run(...winCc.map(arg => arg === "x86_64-windows-msvc" ? "x86_64-windows-gnu" : arg),
      "-iquote", ".", join(here, "win32u-window.c"), "-o", "win32u-window.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "win32u-window.exe"),
      "win32u-window.obj", "kernel32.lib", "fixture-win32u.lib");
  run(...winCc, join(here, "win32u-input-query.c"), "-o", "win32u-input-query.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "win32u-input-query.exe"),
      "win32u-input-query.obj", "kernel32.lib", "fixture-win32u.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "win32u-input-browser.c"), "-o", "win32u-input-browser.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "win32u-input-browser.exe"),
      "win32u-input-browser.obj", "kernel32.lib", "user32.lib", "msvcrt.lib", "fixture-win32u.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "user-pfn.c"), "-o", "user-pfn-test.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "user-pfn.exe"),
      "user-pfn-test.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc.map(arg => arg === "x86_64-windows-msvc" ? "x86_64-windows-gnu" : arg),
      join(here, "process-environment.c"), "-o", "process-environment.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "process-environment.exe"),
      "process-environment.obj", "kernel32.lib", "ntdll.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-regions.c"), "-o", "gdi-regions.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-regions.exe"),
      "gdi-regions.obj", "kernel32.lib", "gdi32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-clipping.c"), "-o", "gdi-clipping.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-clipping.exe"),
      "gdi-clipping.obj", "kernel32.lib", "gdi32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-DTEST_WGL_PROVIDER",
      "-c",join(here,"wgl-upload.c"),"-o","wgl-provider.obj");
  run(zig,"lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
      "/out:"+join(out,"wgl-upload.dll"),"wgl-provider.obj","kernel32.lib","gdi32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
      "-c",join(here,"wgl-upload.c"),"-o","wgl-upload.obj");
  run(zig,"lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib",
      "/out:"+join(out,"wgl-upload.exe"),"wgl-upload.obj","kernel32.lib","gdi32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-dc-state.c"), "-o", "gdi-dc-state.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-dc-state.exe"),
      "gdi-dc-state.obj", "kernel32.lib", "gdi32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-logical-font.c"), "-o", "gdi-logical-font.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-logical-font.exe"),
      "gdi-logical-font.obj", "kernel32.lib", "gdi32.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-font-metrics.c"), "-o", "gdi-font-metrics.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-font-metrics.exe"),
      "gdi-font-metrics.obj", "kernel32.lib", "gdi32.lib");
  copyFileSync(join(here, "execute-metrics.ttf"), join(out, "execute-metrics.ttf"));
  const composite=join(here,"gdi-composite-outline");
  copyFileSync(join(composite,"fixture.ttf"),join(out,"composite.ttf"));
  for (const name of ["wow64-composite","gdi-composite","gdi-composite-window"]) {
    const x86=name==="wow64-composite", window=name.endsWith("-window");
    run(zig,"cc","-target",x86 ? "x86-windows-gnu" : "x86_64-windows-gnu","-O2","-ffreestanding",
        "-fno-builtin","-fno-stack-protector",...(window ? ["-DPROBE_WINDOW"] : []),
        "-c",join(composite,"probe.c"),"-o",name+".obj");
    run(zig,"lld-link",x86 ? "/machine:x86" : "/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
        "/out:"+join(out,name+".exe"),name+".obj",
        ...(x86 ? ["/fixed","/safeseh:no","i386-kernel32.lib","i386-gdi32.lib"] : ["kernel32.lib","gdi32.lib"]),
        ...(window ? ["user32.lib"] : []));
  }
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
      "-c",join(here,"dwrite-metadata.c"),"-o","dwrite-metadata.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start",
      "/fixed","/nodefaultlib","/out:"+join(out,"dwrite-metadata.exe"),"dwrite-metadata.obj","kernel32.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-stack-protector",
      "-c",join(here,"dwrite-metadata.c"),"-o","dwrite-metadata32.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/safeseh:no",
      "/fixed","/nodefaultlib","/out:"+join(out,"wow64-dwrite.exe"),"dwrite-metadata32.obj","i386-kernel32.lib");
  for (const [name,flags] of [["gdi-font-render",[]],
                             ["gdi-font-installed",["-DEXECUTE_GDI_INSTALLED_FONTS"]],
                             ["gdi-font-render-window",["-DEXECUTE_GDI_TEXT_WINDOW"]]]) {
    run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
        ...flags,"-c",join(here,"gdi-font-render.c"),"-o",name+".obj");
    run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start",
        "/fixed","/nodefaultlib","/out:"+join(out,name+".exe"),name+".obj",
        "kernel32.lib","gdi32.lib",...(flags.length ? ["user32.lib"] : []));
  }
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-scaled-dib.c"), "-o", "gdi-scaled-dib.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-scaled-dib.exe"),
      "gdi-scaled-dib.obj", "kernel32.lib", "gdi32-scaled-backing-fixture.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "gdi-region-window.c"), "-o", "gdi-region-window.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:windows", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "gdi-region-window.exe"),
      "gdi-region-window.obj", "kernel32.lib", "gdi32.lib", "user32.lib");
  run(...winCc, join(here, "rtl-function-table.c"), "-o", "rtl-function-table.obj");
  run(zig, "cc", "-target", "x86_64-windows-msvc", "-c",
      join(here, "rtl-function-table.S"), "-o", "rtl-function-table-seh.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-function-table.exe"),
      "rtl-function-table.obj", "rtl-function-table-seh.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-function-entry.c"), "-o", "rtl-function-entry.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-function-entry.exe"),
      "rtl-function-entry.obj", "rtl-function-table-seh.obj", "kernel32.lib", "ntdll.lib");
  // RtlWalkHeap has a different ABI from Win32 PROCESS_HEAP_ENTRY.
  // Keep the fixture's definition tied to this exact pinned Wine source.
  const wineHeap = readFileSync(join(here, "../../../vendor/wine/dlls/ntdll/heap.c"), "utf8");
  const heapEntry = indexOf(wineHeap, "struct rtl_heap_entry\n");
  const heapEntryEnd = indexOf(wineHeap, "#define RTL_HEAP_ENTRY_LFH", heapEntry);
  writeFileSync(join(work, "rtl-heap-entry.h"), wineHeap.slice(0, indexOf(wineHeap, "#include")) +
    wineHeap.slice(heapEntry, indexOf(wineHeap, "\n", heapEntryEnd)));
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-D_NTSYSTEM_", "-D__WINESRC__", "-I", work, "-I", join(here, "../../../vendor/wine/include"),
      "-c", join(here, "rtl-heap-inspect.c"), "-o", "rtl-heap-inspect.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-heap-inspect.exe"),
      "rtl-heap-inspect.obj", "kernel32.lib", "ntdll.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
      "-D_NTSYSTEM_", "-D__WINESRC__", "-I", join(here, "../../../vendor/wine/include"),
      "-c", join(here, "rtl-context-data.c"), "-o", "rtl-context-data.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-context-data.exe"),
      "rtl-context-data.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-stack-walk.c"), "-o", "rtl-stack-walk.obj");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O1", "-fms-extensions", "-fexceptions",
      "-funwind-tables", "-ffreestanding", "-c", join(here,"rtl-access-violation.c"), "-o", "rtl-access-violation.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/nodefaultlib",
      "/out:" + join(out,"rtl-access-violation.exe"), "rtl-access-violation.obj", "kernel32.lib", "ucrtbase.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O1", "-fms-extensions", "-fexceptions",
      "-funwind-tables", "-ffreestanding", "-c", join(here,"rtl-unwind-finally.c"), "-o", "rtl-unwind-finally.obj");
  run(...winCc, join(here,"rtl-unwind-finally.S"), "-o", "rtl-unwind-entry.obj");
  run(...winCc, "-fexceptions", "-fcxx-exceptions", join(here,"rtl-unwind-cxx.cpp"), "-o", "rtl-unwind-cxx.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/nodefaultlib",
      "/out:" + join(out,"rtl-unwind-finally.exe"), "rtl-unwind-entry.obj", "rtl-unwind-finally.obj",
      "rtl-unwind-cxx.obj", "ntdll.lib", "kernel32.lib", "ucrtbase.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"slc-policy.c"),"-o","slc-policy.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"slc-policy.exe"),"slc-policy.obj","kernel32.lib","slc.lib","ntdll.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"msvcrt-startup.c"),"-o","msvcrt-startup.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"msvcrt-startup.exe"),"msvcrt-startup.obj","kernel32.lib","msvcrt.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"desktop-ansi.c"),"-o","desktop-ansi.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"desktop-ansi.exe"),"desktop-ansi.obj","kernel32.lib","msvcrt.lib","user32.lib","gdi32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(here,"d3d10-interop.c"),"-o","d3d10-interop.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"d3d10-interop.exe"),"d3d10-interop.obj","kernel32.lib","user32.lib");
  writeFileSync(join(work,"fixture-crt-convert.def"),
    "LIBRARY api-ms-win-crt-convert-l1-1-0.dll\nEXPORTS\n_wcstoui64\n");
  run(zig,"dlltool","-m","i386:x86-64","-d","fixture-crt-convert.def","-l","fixture-crt-convert.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"ucrt-wide-unsigned.c"),"-o","ucrt-wide-unsigned.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"ucrt-wide-unsigned.exe"),"ucrt-wide-unsigned.obj","kernel32.lib","fixture-crt-convert.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",join(here,"ucrt-math.c"),"-o","ucrt-math.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+join(out,"ucrt-math.exe"),"ucrt-math.obj","kernel32.lib");
  run(zig, "cc", "-target", "x86_64-windows-msvc", "-c",
      join(here, "rtl-stack-walk.S"), "-o", "rtl-stack-walk-asm.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-stack-walk.exe"),
      "rtl-stack-walk.obj", "rtl-stack-walk-asm.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-capture-context.c"), "-o", "rtl-capture-context.obj");
  run(zig, "cc", "-target", "x86_64-windows-msvc", "-c",
      join(here, "rtl-capture-context.S"), "-o", "rtl-capture-context-asm.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-capture-context.exe"),
      "rtl-capture-context.obj", "rtl-capture-context-asm.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-virtual-unwind.c"), "-o", "rtl-virtual-unwind.obj");
  run(zig, "cc", "-target", "x86_64-windows-msvc", "-c",
      join(here, "rtl-virtual-unwind.S"), "-o", "rtl-virtual-unwind-seh.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-virtual-unwind.exe"),
      "rtl-virtual-unwind.obj", "rtl-virtual-unwind-seh.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, "-I.", join(here, "rtl-module-address.c"), "-o", "rtl-module-address.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-module-address.exe"),
      "rtl-module-address.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-descriptor.c"), "-o", "rtl-descriptor.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-descriptor.exe"),
      "rtl-descriptor.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-sid.c"), "-o", "rtl-sid.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-sid.exe"),
      "rtl-sid.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-ip-format.c"), "-o", "rtl-ip-format.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-ip-format.exe"),
      "rtl-ip-format.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-ip.c"), "-o", "rtl-ip.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-ip.exe"),
      "rtl-ip.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-guid.c"), "-o", "rtl-guid.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-guid.exe"),
      "rtl-guid.obj", "kernel32.lib", "ntdll.lib");
  // Put the actual pinned Wine tables in the test PE, not the runtime Wasm.
  const nls = join(here, "../../../vendor/wine/nls");
  writeFileSync(join(work, "rtl-codepage-data.h"), [
    ["codepage_1252", "c_1252.nls"], ["codepage_932", "c_932.nls"], ["ordinal_case", "l_intl.nls"],
  ].map(([name, file]) => `static const unsigned short ${name}[] = {${readWords(readFileSync(join(nls, file))).join(",")}};`).join("\n"));
  run(...winCc, "-I", work, join(here, "rtl-codepages.c"), "-o", "rtl-codepages.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-codepages.exe"),
      "rtl-codepages.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-nls.c"), "-o", "rtl-nls.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-nls.exe"),
      "rtl-nls.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "ntdll-printf.c"), "-o", "ntdll-printf.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "ntdll-printf.exe"),
      "ntdll-printf.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-error.c"), "-o", "rtl-error.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-error.exe"),
      "rtl-error.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-decompress.c"), "-o", "rtl-decompress.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-decompress.exe"),
      "rtl-decompress.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-memory.c"), "-o", "rtl-memory.obj");
  for (const [name, entry] of [["rtl-memory", "start"], ["rtl-memory-readonly", "write_readonly"]]) {
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:" + entry,
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"),
        "rtl-memory.obj", "kernel32.lib", "ntdll.lib");
  }
  run(...winCc, join(here, "rtl-bitmap.c"), "-o", "rtl-bitmap.obj");
  for (const [name, entry] of [["rtl-bitmap", "start"], ["rtl-bitmap-readonly", "write_readonly"]]) {
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:" + entry,
        "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"),
        "rtl-bitmap.obj", "kernel32.lib", "ntdll.lib");
  }
  run(...winCc, join(here, "rtl-normalize.c"), "-o", "rtl-normalize.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-normalize.exe"),
      "rtl-normalize.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-case.c"), "-o", "rtl-case.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-case.exe"),
      "rtl-case.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-convert.c"), "-o", "rtl-convert.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-convert.exe"),
      "rtl-convert.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-calendar.c"), "-o", "rtl-calendar.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-calendar.exe"),
      "rtl-calendar.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-counted-strings.c"), "-o", "rtl-counted-strings.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-counted-strings.exe"),
      "rtl-counted-strings.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-strings.c"), "-o", "rtl-strings.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-strings.exe"),
      "rtl-strings.obj", "kernel32.lib", "ntdll.lib");
  run(zig, "cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
      "-c", join(here, "activation-context.c"), "-o", "activation-context.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/manifest:no",
      "/out:" + join(out, "activation-context.exe"),
      "activation-context.obj", "activation-context.res", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "rtl-image.c"), "-o", "rtl-image.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "rtl-image.exe"),
      "rtl-image.obj", "kernel32.lib", "ntdll.lib");
  run(...winCc, join(here, "shared-user-data.c"), "-o", "shared-user-data.obj");
  for (const [name, entry] of [["shared-user-data", "start"], ["shared-user-data-write", "write_page"]]) {
    run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:" + entry,
      "/fixed", "/nodefaultlib", "/out:" + join(out, name + ".exe"), "shared-user-data.obj", "kernel32.lib", "ntdll.lib");
  }
  for (const [kind, flag] of [["dll", "-DBUILD_NATIVE_NTDLL"], ["exe", "-DBUILD_GUEST_QUERY"]])
    run(...winCc, flag, join(here, "system-information.c"), "-o", "system-information-" + kind + ".obj");
  const nativeFixture = join(work, "native-fixture");
  mkdirSync(nativeFixture, { recursive: true });
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
    "/out:" + join(nativeFixture, "ntdll.dll"), "/implib:fixture-ntdll.lib",
    "/export:ZwQuerySystemInformation=NtQuerySystemInformation", "system-information-dll.obj");
  copyFileSync(join(nativeFixture, "ntdll.dll"), join(out, "native-ntdll.dll"));
  buildKernel32PseudoHandleFixtures(zig, work, out);
  run(...winCc, join(here, "registry-native-write.c"), "-o", "registry-native-write.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "registry-native-write.exe"),
      "registry-native-write.obj", "fixture-ntdll.lib", "kernel32.lib");
  run(...winCc, join(here, "registry-native-read.c"), "-o", "registry-native-read.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
      "/fixed", "/nodefaultlib", "/out:" + join(out, "registry-native-read.exe"),
      "registry-native-read.obj", "ntdll.lib", "kernel32.lib");
  run(...winCc, "-DBUILD_CSR_ATTACH_DLL", join(here, "csr-attach.c"), "-o", "csr-attach-dll.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/entry:DllMain", "/nodefaultlib",
    "/out:" + join(out, "csr-attach.dll"), "/implib:csr-attach.lib", "csr-attach-dll.obj",
    "fixture-ntdll.lib", "kernel32.lib");
  run(...winCc, join(here, "csr-attach.c"), "-o", "csr-attach-exe.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
    "/nodefaultlib", "/out:" + join(out, "csr-attach.exe"), "csr-attach-exe.obj",
    "csr-attach.lib", "kernel32.lib");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start",
    "/fixed", "/nodefaultlib", "/out:" + join(out, "system-information.exe"),
    "system-information-exe.obj", "fixture-ntdll.lib", "kernel32.lib");
  const familyCc = winCc.map((arg) => (arg === "x86_64-windows-msvc" ? "x86_64-windows-gnu" : arg));
  const apiContract = "api-ms-win-core-winrt-error-l1-1-0";
  run(...winCc, "-DBUILD_API_SET_HOST", join(here, "api-set.c"), "-o", "api-set-host.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
    "/out:" + apiContract + ".dll", "/implib:api-set-contract.lib", "api-set-host.obj");
  copyFileSync(join(work, apiContract + ".dll"), join(out, "combase-fixture.dll"));
  run(...winCc, join(here, "dll-precedence.c"), "-o", "dll-precedence.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
    "/nodefaultlib", "/out:" + join(out, "dll-precedence.exe"), "dll-precedence.obj", "kernel32.lib");
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
    "/out:" + join(out, "api-set-forward.dll"), "/implib:api-set-forward.lib",
    "/export:ContractForward=" + apiContract + ".RoOriginateError", "api-set-host.obj");
  run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
    "/out:" + join(out, "schema-forwarder-fixture.dll"),
    "/export:ContractForward=api-ms-win-appmodel-unlock-l1-1-0.RoOriginateError", "api-set-host.obj");
  for (const [name, increment] of [["schema-importer.dll", 2], ["schema-forward.dll", 3]]) {
    run(...winCc, "-DBUILD_API_SET_HOST", "-DAPI_SET_INCREMENT=" + increment,
      join(here, "api-set.c"), "-o", "api-set-override-host.obj");
    run(zig, "lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib",
      "/out:" + join(out, name), "api-set-override-host.obj");
  }
  for (const variant of ["api-set", "api-set-override"]) {
    run(...winCc, ...(variant.endsWith("override") ? ["-DAPI_SET_OVERRIDE"] : []),
      join(here, "api-set.c"), "-o", "api-set-exe.obj");
    for (const mode of ["eager", "delay"]) {
      run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
        "/nodefaultlib", "/out:" + join(out, variant + "-" + mode + ".exe"), "api-set-exe.obj",
        "api-set-contract.lib", "api-set-forward.lib", "kernel32.lib",
        ...(mode === "delay" ? ["/delayload:" + apiContract + ".dll", "tls-delay-helper.obj", "ntdll.lib"] : []));
    }
  }
  run(...familyCc, "-DBUILD_API_SET_PARENT", join(here, "api-set.c"), "-o", "api-set-parent.obj");
  run(zig, "lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed",
    "/nodefaultlib", "/out:" + join(out, "api-set-override-child.exe"), "api-set-parent.obj", "kernel32.lib");
  const schema = buildApiSetSchema(
    "apiset " + apiContract + " = schema-default.dll api-set-override-eager.exe:schema-importer.dll " +
    "api-set-override-delay.exe:schema-importer.dll\n" +
    "apiset api-ms-win-appmodel-unlock-l1-1-0 = schema-default.dll " +
    "api-set-forward.dll:schema-forward.dll\n" +
    "apiset ext-ms-execute-empty-l1-1-0 = \n" +
    // A real Windows schema is larger than Wine's embedded static region.
    Array.from({ length: 1300 }, (_, i) =>
      "apiset api-ms-execute-schema-padding-" + i + "-l1-1-0 = schema-default.dll",
    ).join("\n"),
  );
  writeFileSync(join(out, "api-set-override.bin"), schema);
  run(...winCc, join(here, "memory-probe.c"), "-o", "memory-probe.obj");
  run(...winCc, join(here, "support.c"), "-o", "support.obj");
  run(
    zig,
    "lld-link",
    "/machine:x64",
    "/dll",
    "/entry:DllMain",
    "/nodefaultlib",
    "/base:0x180000000",
    "/out:support.dll",
    "/implib:support.lib",
    "support.obj",
    "kernel32.lib",
  );
  run(
    zig,
    "cc",
    "-target",
    "x86_64-windows-msvc",
    "-O2",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-c",
    join(here, "hello.c"),
    "-o",
    "hello.obj",
  );
  run(
    zig,
    "lld-link",
    "/machine:x64",
    "/subsystem:console",
    "/entry:start",
    "/fixed",
    "/base:0x140010000",
    "/nodefaultlib",
    "/out:hello.exe",
    "hello.obj",
    "memory-probe.obj",
    "msvcrt.lib",
    "kernel32.lib",
    "ntdll.lib",
    "support.lib",
  );
  for (const name of ["hello.exe", "support.dll"]) {
    copyFileSync(join(work, name), join(out, name));
  }
  for (const [name, compileFlags, libs] of [
    ["leaf", [], []],
    ["parent", ["-DPARENT_DLL"], ["leaf.lib"]],
  ]) {
    run(...winCc, ...compileFlags, join(here, "loader-order.c"), "-o", "order.obj");
    run(
      zig,
      "lld-link",
      "/machine:x64",
      "/dll",
      "/entry:DllMain",
      "/nodefaultlib",
      "/out:" + name + ".dll",
      "order.obj",
      "msvcrt.lib",
      ...libs,
    );
    copyFileSync(join(work, name + ".dll"), join(out, name + ".dll"));
  }
  for (const [source, name] of [
    ["process-family", "family"],
    ["threads", "threads"],
  ]) {
    run(...familyCc, join(here, `${source}.c`), "-o", `${name}.obj`);
    if (name==="family") run(zig,"rc","/fo","family-version.res","--",join(here,"process-family-version.rc"));
    run(
      zig,
      "lld-link",
      "/machine:x64",
      "/subsystem:console",
      "/entry:start",
      "/fixed",
      "/base:0x140000000",
      "/nodefaultlib",
      `/out:${name}.exe`,
      `${name}.obj`,
      ...(name==="family" ? ["family-version.res"] : []),
      "kernel32.lib",
      "msvcrt.lib",
      "ntdll.lib",
      "support.lib",
    );
    copyFileSync(join(work, `${name}.exe`), join(out, `${name}.exe`));
  }
  for (const name of ["paint", "taskbar"]) {
    run(
      zig,
      "cc",
      "-target",
      "x86_64-windows-gnu",
      "-O2",
      "-ffreestanding",
      "-fno-builtin",
      "-fno-stack-protector",
      "-c",
      join(here, `${name}.c`),
      "-o",
      `${name}.obj`,
    );
    run(
      zig,
      "lld-link",
      "/machine:x64",
      "/subsystem:windows",
      "/entry:start",
      "/fixed",
      "/base:0x140000000",
      "/nodefaultlib",
      `/out:${name}.exe`,
      `${name}.obj`,
      "kernel32.lib",
      "user32.lib",
      "gdi32.lib",
    );
    copyFileSync(join(work, `${name}.exe`), join(out, `${name}.exe`));
  }
  writeFileSync(join(work, "sample.bmp"), readFileSync(join(here, "sample.bmp")));
  run(zig, "rc", "/fo", "sample.res", "--", join(here, "resources.rc"));
  run(
    zig,
    "cc",
    "-target",
    "x86_64-windows-gnu",
    "-O2",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-c",
    join(here, "resources.c"),
    "-o",
    "resources.obj",
  );
  run(
    zig,
    "lld-link",
    "/machine:x64",
    "/subsystem:windows",
    "/entry:start",
    "/fixed",
    "/base:0x140000000",
    "/nodefaultlib",
    "/out:resources.exe",
    "resources.obj",
    "sample.res",
    "kernel32.lib",
    "user32.lib",
    "gdi32.lib",
  );
  copyFileSync(join(work, "resources.exe"), join(out, "resources.exe"));
  const cc = ["-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-iquote", "."];
  copyFileSync(join(here,"tray.ico"),join(work,"tray.ico"));
  run(zig,"rc","/fo","tray.res","--",join(here,"tray.rc"));
  run(zig,"cc","-target","x86_64-windows-gnu",...cc,"-c",join(here,"tray.c"),"-o","tray.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:windows","/entry:start","/nodefaultlib","/fixed",
    "/base:0x140000000","/out:"+join(out,"tray.exe"),"tray.obj","tray.res","kernel32.lib","user32.lib","shell32.lib");
  const counts = {
    ChangeWindowMessageFilter: 2,
    ChangeWindowMessageFilterEx: 4,
    MonitorFromPoint: 3,
    GetSystemMetrics: 1,
    MonitorFromRect: 2,
    MonitorFromWindow: 2,
    GetMonitorInfoA: 2,
    GetMonitorInfoW: 2,
    EnumDisplayMonitors: 4,
    EnumDisplayDevicesW: 4,
    EnumDisplaySettingsExW: 4,
    EnumDisplaySettingsW: 3,
    GetDpiForSystem: 0,
    SetProcessDPIAware: 0,
    IsProcessDPIAware: 0,
    GetThreadDpiAwarenessContext: 0,
    GetAwarenessFromDpiAwarenessContext: 1,
    GetDpiForWindow: 1,
    GetSystemMetricsForDpi: 2,
    SystemParametersInfoA: 4,
    SystemParametersInfoW: 4,
    SystemParametersInfoForDpi: 5,
    GetProcessWindowStation: 0,
    GetUserObjectInformationW: 5,
    GetUserObjectInformationA: 5,
    OpenClipboard: 1,
    CloseClipboard: 0,
    EmptyClipboard: 0,
    SetClipboardData: 2,
    GetClipboardData: 1,
    IsClipboardFormatAvailable: 1,
    CountClipboardFormats: 0,
    GetPriorityClipboardFormat: 2,
    GetClipboardViewer: 0,
    GetClipboardOwner: 0,
    GetOpenClipboardWindow: 0,
    GetClipboardSequenceNumber: 0,
    GetClipboardFormatNameA: 3,
    GetClipboardFormatNameW: 3,
    GetPropW: 2,
    SetPropW: 3,
    RemovePropW: 2,
    GetPropA: 2,
    SetPropA: 3,
    RemovePropA: 2,
    RegisterTouchWindow: 2,
    AttachThreadInput: 3,
    GetKeyboardState: 1,
    SetKeyboardState: 1,
    UnregisterTouchWindow: 1,
    IsTouchWindow: 2,
    GetTouchInputInfo: 4,
    CloseTouchInputHandle: 1,
    GetRawInputDeviceList: 3,
    GetRawInputDeviceInfoW: 4,
    GetRawInputDeviceInfoA: 4,
    GetRawInputData: 5,
    GetRegisteredRawInputDevices: 3,
    RegisterRawInputDevices: 3,
    SetWindowsHookExW: 4,
    SetWindowsHookExA: 4,
    UnhookWindowsHookEx: 1,
    CallNextHookEx: 4,
    RegisterPowerSettingNotification: 3,
    UnregisterPowerSettingNotification: 1,
    RegisterSuspendResumeNotification: 2,
    UnregisterSuspendResumeNotification: 1,
    GetDoubleClickTime: 0,
    GetCaretBlinkTime: 0,
    SetCaretBlinkTime: 1,
    SetMessageExtraInfo: 1,
    GetMessageExtraInfo: 0,
    GetMessageTime: 0,
    GetMessagePos: 0,
    MsgWaitForMultipleObjectsEx: 5,
    WaitForInputIdle: 2,
    DrawEdge: 4,
    GetThreadDesktop: 1,
    InSendMessage: 0,
    GetDC: 1,
    GetGuiResources: 2,
    GetKeyboardLayout: 1,
    GetKeyboardLayoutList: 2,
    GetKeyboardLayoutNameW: 1,
    ActivateKeyboardLayout: 2,
    MapWindowPoints: 4,
    UpdateLayeredWindow: 9,
    UpdateLayeredWindowIndirect: 2,
    SetLayeredWindowAttributes: 4,
    WindowFromDC: 1,
    ReleaseDC: 2,
    GetWindowRect: 2,
    GetClientRect: 2,
    ClientToScreen: 2,
    SetWindowPos: 7,
    MoveWindow: 6,
    SetForegroundWindow: 1,
    GetForegroundWindow: 0,
    SetWindowLongW: 3,
    SetWindowLongA: 3,
    GetWindowLongW: 2,
    CallWindowProcW: 5,
    GetWindowLongA: 2,
    GetTopWindow: 1,
    GetWindow: 2,
    GetParent: 1, GetDlgCtrlID: 1, IsChild: 2,
    GetDesktopWindow: 0, GetAncestor: 2,
    CreateMenu: 0, DestroyMenu: 1, AppendMenuW: 4, GetMenuItemID: 2,
    CreatePopupMenu: 0, GetMenu: 1, GetSystemMenu: 2, GetMenuItemCount: 1, GetSubMenu: 2,
    GetMenuItemRect: 4, GetMenuBarInfo: 4, IsRectEmpty: 1,
    DrawTextW: 5, DrawTextExW: 6,
    GetWindowThreadProcessId: 2,
    GetClassLongA: 2,
    GetClassLongW: 2,
    GetClassNameA: 3,
    GetClassNameW: 3,
    IsWindowVisible: 1,
    IsWindowUnicode: 1,
    LoadAcceleratorsW: 2,
    CopyAcceleratorTableW: 3,
    DestroyAcceleratorTable: 1,
    DialogBoxParamW: 5,
    LoadCursorW: 2,
    SetCursor: 1,
    GetCursor: 0,
    GetCursorInfo: 1,
    FindWindowW: 2,
    FindWindowExA: 4,
    FindWindowExW: 4,
    EnumWindows: 2,
    EnumThreadWindows: 3,
    GetClassInfoExW: 3,
    SetWindowTextW: 2,
    GetWindowTextA: 3,
    GetWindowTextLengthW: 1,
    CopyImage: 5,
    GetIconInfo: 2,
    SetWinEventHook: 7,
    UnhookWinEvent: 1,
    NotifyWinEvent: 4,
    LoadStringA: 4,
    LoadStringW: 4,
    DestroyIcon: 1,
    GetCursorPos: 1,
    ShowCursor: 1,
    GetDlgItem: 2,
    SetDlgItemTextW: 3,
    GetDlgItemTextW: 4,
    SendMessageW: 4,
    EnableWindow: 2,
    IsWindowEnabled: 1,
    GetCapture: 0,
    SetCapture: 1,
    ReleaseCapture: 0,
    IsWindow: 1,
    EndDialog: 2,
    RegisterWindowMessageW: 1,
    RegisterWindowMessageA: 1,
    RegisterClipboardFormatW: 1,
    GetSysColor: 1,
    GetSysColorBrush: 1,
    SetTimer: 4,
    KillTimer: 2,
    MessageBoxA: 4,
    MessageBoxW: 4,
    RegisterClassA: 1,
    CreateWindowExA: 12,
    DefWindowProcA: 4,
    InvalidateRect: 3,
    ValidateRect: 2,
    GetUpdateRect: 3,
    InvalidateRgn: 3,
    ValidateRgn: 2,
    RedrawWindow: 4,
    ChildWindowFromPoint: 3,
    ChildWindowFromPointEx: 4,
    AdjustWindowRectEx: 4,
    AdjustWindowRectExForDpi: 5,
    EqualRect: 2,
    SetScrollInfo: 4,
    GetScrollInfo: 3,
    SetScrollPos: 4,
    GetScrollPos: 2,
    GetScrollRange: 4,
    ShowScrollBar: 3,
    DestroyWindow: 1,
    BeginPaint: 2,
    EndPaint: 2,
    PostQuitMessage: 1,
    FillRect: 3,
    DispatchMessageW: 1,
    DispatchMessageA: 1,
    GetMessageW: 4,
    GetMessageA: 4,
    PeekMessageA: 5,
    PeekMessageW: 5,
    TranslateMessage: 1,
    GetInputState: 0,
    PostMessageA: 4,
    PostMessageW: 4,
    PostThreadMessageA: 4,
    PostThreadMessageW: 4,
    ShowWindow: 2,
    RegisterClassW: 1,
    UnregisterClassW: 2,
    UnregisterClassA: 2,
    CreateWindowExW: 12,
    DefWindowProcW: 4,
    CharNextW: 1,
    wvsprintfA: 3,
    wvsprintfW: 3,
    GetFocus: 0,
    SetFocus: 1,
    LoadMenuA: 2,
  };
  writeFileSync(
    join(work, "user32-imports.def"),
    "LIBRARY user32.dll\nEXPORTS\nwsprintfA\nwsprintfW\n" +
      Object.entries(counts)
        .map(([n, c]) => `${n}@${c * 4}`)
        .join("\n"),
  );
  run(zig, "dlltool", "-m", "i386", "-k", "-d", "user32-imports.def", "-l", "i386-user32.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",join(here,"wow64-d3d9.c"),"-o","wow64-d3d9.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
    "/safeseh:no","/out:"+join(out,"wow64-d3d9.exe"),"wow64-d3d9.obj",
    "i386-kernel32.lib","i386-user32.lib","lazy-d3d9.lib");
  run(zig,"rc","/fo","wow64-modal.res","--",join(here,"wow64-modal.rc"));
  // Collide with the fixture EXE. No entry point, TLS or absolute addresses.
  for (const fixed of [false,true])
    run(zig,"lld-link","/machine:x86","/dll","/noentry","/nodefaultlib","/base:0x400000",
      fixed ? "/fixed" : "/fixed:no","/out:"+join(out,fixed ? "fixed-lang.dll" : "move-lang.dll"),"wow64-modal.res");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-idirafter",join(wine,"include"),"-c",join(here,"wow64-modal.c"),"-o","wow64-modal.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
    "/safeseh:no","/out:"+join(out,"wow64-modal.exe"),"wow64-modal.obj","wow64-modal.res","i386-gdi32.lib",
    "i386-kernel32.lib","i386-user32.lib","i386-wtsapi32.lib","i386-ole32.lib");
  run(zig,"cc","-target","x86-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",join(here,"wow64-box.c"),"-o","wow64-box.obj");
  run(zig,"lld-link","/machine:x86","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
    "/safeseh:no","/out:"+join(out,"wow64-box.exe"),"wow64-box.obj","i386-kernel32.lib","i386-user32.lib","i386-gdi32.lib");
  run(zig,"cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",join(here,"user32-char-upper.c"),"-o","user32-char-upper.obj");
  run(zig,"lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"user32-char-upper.exe"),"user32-char-upper.obj","user32.lib","kernel32.lib");
  for (const [machine,cross,suffix] of [["x64","x86_64",""],["x86","x86","32"]]) {
    const prefix=suffix ? "i386-" : "";
    run(zig,"cc","-target",cross+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"menu-geometry.c"),"-o","menu-geometry.obj");
    run(zig,"lld-link","/machine:"+machine,"/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      ...(suffix ? ["/safeseh:no"] : []),"/out:"+join(out,(suffix ? "wow64-" : "")+"menu-geometry.exe"),
      "menu-geometry.obj",prefix+"user32.lib",prefix+"kernel32.lib");
    run(zig,"cc","-target",cross+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"draw-edge.c"),"-o","draw-edge.obj");
    run(zig,"lld-link","/machine:"+machine,"/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      ...(suffix ? ["/safeseh:no"] : []),"/out:"+join(out,(suffix ? "wow64-" : "")+"draw-edge.exe"),
      "draw-edge.obj",prefix+"user32.lib",prefix+"kernel32.lib",prefix+"gdi32.lib");
    run(zig,"cc","-target",cross+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"trackbar.c"),"-o","trackbar.obj");
    run(zig,"lld-link","/machine:"+machine,"/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      ...(suffix ? ["/safeseh:no"] : []),"/out:"+join(out,(suffix ? "wow64-" : "")+"trackbar.exe"),
      "trackbar.obj",prefix+"user32.lib",prefix+"kernel32.lib");
    run(zig,"cc","-target",cross+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"thread-input.c"),"-o","thread-input.obj");
    run(zig,"lld-link","/machine:"+machine,"/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      ...(suffix ? ["/safeseh:no"] : []),"/out:"+join(out,(suffix ? "wow64-" : "")+"thread-input.exe"),
      "thread-input.obj",prefix+"user32.lib",prefix+"kernel32.lib");
    run(zig,"cc","-target",cross+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"input-idle.c"),"-o","input-idle.obj");
    run(zig,"lld-link","/machine:"+machine,"/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
      ...(suffix ? ["/safeseh:no"] : []),"/out:"+join(out,(suffix ? "wow64-" : "")+"input-idle.exe"),
      "input-idle.obj",prefix+"user32.lib",prefix+"kernel32.lib");
    run(zig,"cc","-target",cross+"-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-c",join(here,"user32-char-next.c"),"-o","user32-char-next.obj");
    run(zig,"lld-link","/machine:"+machine,"/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      ...(suffix ? ["/safeseh:no"] : []),"/out:"+join(out,"user32-char-next"+suffix+".exe"),
      "user32-char-next.obj",suffix ? "i386-user32.lib" : "user32.lib",suffix ? "i386-kernel32.lib" : "kernel32.lib");
  }
  run(
    zig,
    "cc",
    "-target",
    "x86-windows-gnu",
    ...cc,
    "-c",
    join(here, "resources.c"),
    "-o",
    "resources32.obj",
  );
  run(
    zig,
    "lld-link",
    "/machine:x86",
    "/subsystem:windows",
    "/entry:start",
    "/fixed",
    "/nodefaultlib",
    "/out:" + String(join(out, "resources32.exe")),
    "resources32.obj",
    "sample.res",
    "i386-user32.lib",
    "i386-kernel32.lib",
    "i386-gdi32.lib",
  );
  run(zig, "cc", "-target", "x86-windows-gnu", ...cc, "-c", join(here, "paint.c"), "-o", "paint32.obj");
  run(zig, "lld-link", "/machine:x86", "/subsystem:windows", "/entry:start", "/fixed", "/nodefaultlib",
    "/out:" + join(out, "paint32.exe"), "paint32.obj", "i386-user32.lib", "i386-kernel32.lib", "i386-gdi32.lib");
  for (const bits of [32,64]) {
    const x86 = bits === 32;
    for (const [source,name] of [["read-neighbor","Reader"],["write-neighbor","Writer"]]) {
      run(zig,"cc","-target",x86 ? "x86-windows-gnu" : "x86_64-windows-gnu",...cc,
      "-c",join(here,source+".c"),"-o","reader.obj");
      run(zig,"lld-link",x86 ? "/machine:x86" : "/machine:x64","/subsystem:windows","/entry:start",
      "/fixed","/nodefaultlib","/out:"+join(out,`${name} ${bits}.exe`),"reader.obj",
      x86 ? "i386-user32.lib" : "user32.lib",x86 ? "i386-kernel32.lib" : "kernel32.lib");
    }
  }
  copyFileSync(join(dirname(here), "kernelbase-pathcch.html"), join(out, "kernelbase-pathcch.html"));
  copyFileSync(join(dirname(here), "process-family.html"), join(out, "process-family.html"));
}
