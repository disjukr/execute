import { spawn, execFileSync } from "node:child_process";
import { copyFileSync, mkdirSync, writeFileSync } from "node:fs";
import { availableParallelism } from "node:os";
import { join, resolve } from "node:path";
import { readText } from "../../build-tools.js";

export async function buildIcu(zig, wine, work, output) {
  mkdirSync(work, { recursive: true });
  const common = join(wine, "libs/icucommon"), i18n = join(wine, "libs/icui18n");
  const target = ["-target", "x86_64-windows-gnu", "-O1"];
  const flags = [
    ...target, "-std=c++17", "-fno-exceptions", "-mno-stack-arg-probe", "-ffunction-sections", "-fdata-sections",
    "-DU_DISABLE_RENAMING=1", "-DU_STATIC_IMPLEMENTATION", "-DUCONFIG_NO_FILE_IO=1", "-DU_ATTRIBUTE_DEPRECATED=",
    "-DUCONFIG_USE_WINDOWS_LCID_MAPPING_API=0", "-DUCONFIG_USE_WINDOWS_PREFERENCES_LIBRARY=0", "-I" + common,
  ];
  const write = (name, contents) => writeFileSync(join(work, name), contents);
  function replaceSource(directory, name, expression, replacement) {
    const source = readText(join(directory, name));
    if (source.search(expression) < 0) throw Error("Missing expected Wine ICU source in " + name);
    write(name, source.replace(expression, replacement));
    return join(work, name);
  }
  const edited = new Map(
    ["numfmt.cpp", "datefmt.cpp"].map(name => [
      name, replaceSource(i18n, name, /^#if U_PLATFORM_USES_ONLY_WIN32_API(?=\n)/m,
        "#if 0 /* Use the bundled ICU locale database in the guest. */"),
    ]),
  );
  edited.set("timezone.cpp", replaceSource(i18n, "timezone.cpp", /^TimeZone::detectHostTimeZone\(\)\n\{[^]*?^\}/m,
    `TimeZone::detectHostTimeZone()
{
    const char *configured = getenv("TZ");
    const char *zone = configured && *configured ? configured : "Etc/UTC";
    return createTimeZone(UnicodeString(zone, -1, US_INV));
}`));
  // The configured ICU timezone above bypasses platform auto-detection.
  // Omit its unused Win32 registry and legacy CRT timezone dependencies.
  edited.set("putil.cpp", replaceSource(common, "putil.cpp",
    /^U_CAPI [^\n]+\nuprv_(?:tzset|timezone|tzname)\([^\n]*\)\n\{[^]*?^\}\n/gm, ""));

  const jobs = [common, i18n].flatMap(directory => {
    const role = directory === common ? "COMMON" : "I18N";
    const makefile = readText(join(directory, "Makefile.in"));
    return [...makefile.matchAll(/^\s+([\w-]+\.cpp)\b/gm)].filter(([, source]) => source !== "wintz.cpp")
      .map(([, source]) => {
        const object = role + "-" + source + ".obj";
        return {
          object,
          arguments: ["c++", ...flags, "-DU_" + role + "_IMPLEMENTATION", "-I" + directory,
            "-c", edited.get(source) ?? join(directory, source), "-o", object],
        };
      });
  });
  const version = /^#define U_ICU_VERSION_MAJOR_NUM (\d+)/m.exec(readText(join(common, "unicode/uvernum.h")));
  if (!version) throw Error("Missing Wine ICU data version");
  const dataSymbol = "icudt" + version[1] + "_dat";
  const data = JSON.stringify(join(wine, "nls/icudtl.dat").replaceAll("\\", "/"));
  write("icu-data.S", `.section .rdata,"dr"\n.p2align 4\n.globl ${dataSymbol}\n${dataSymbol}:\n.incbin ${data}\n`);
  const exports = [
    "u_vformatMessage",
    "u_charType", "u_countChar32", "u_foldCase", "u_strToUTF32",
    "ubrk_open", "ubrk_next", "ubrk_close",
    "utext_setup", "utext_close",
    "uregex_open", "uregex_clone", "uregex_close", "uregex_setText", "uregex_setUText",
    "uregex_setStackLimit", "uregex_setTimeLimit", "uregex_matches", "uregex_find",
    "uregex_findNext", "uregex_start64", "uregex_end64",
  ];
  write("icu.def", "LIBRARY icu.dll\nEXPORTS\n" + exports.join("\n") + "\n");

  function compile(job) {
    return new Promise((resolveJob, rejectJob) => {
      const process = spawn(zig, job.arguments, { cwd: work, stdio: "inherit" });
      process.once("error", rejectJob);
      process.once("exit", code => {
        if (code === 0) resolveJob();
        else rejectJob(Error("Wine ICU compilation failed for " + job.object));
      });
    });
  }
  let index = 0;
  const results = await Promise.allSettled(Array.from({ length: Math.min(8, availableParallelism()) }, async () => {
    while (index < jobs.length) await compile(jobs[index++]);
  }));
  const failed = results.find(result => result.status === "rejected");
  if (failed) throw failed.reason;

  const run = (...args) => execFileSync(zig, args, { cwd: work, stdio: "inherit" });
  run("cc", ...target, "-c", "icu-data.S", "-o", "icu-data.obj");
  run("cc", ...target, "-c", join(import.meta.dirname, "guest-platform.c"), "-o", "icu-platform.obj");
  const api = "I18N-umsg.cpp.obj";
  run("ar", "rcs", "icu-units.lib", ...jobs.map(job => job.object).filter(object => object !== api));
  // Zig already links with /Brepro. Omit the unshipped PDB whose
  // CodeView identifier depends on the temporary build directory.
  run("c++", ...target, "-shared", "-s", "-Wl,--gc-sections",
    "-o", "icu.dll", "icu.def", api, "icu-data.obj", "icu-platform.obj", "icu-units.lib");
  copyFileSync(join(work, "icu.dll"), output);
}

if (process.argv[1] && resolve(process.argv[1]) === join(import.meta.dirname, "build.js")) {
  const [work, output] = process.argv.slice(2).map(path => resolve(path));
  if (!work || !output) throw Error("Usage: node lib/wine/icu/build.js WORK OUTPUT");
  await buildIcu(process.env.ZIG ?? "zig", resolve(import.meta.dirname, "../../../vendor/wine"), work, output);
}
