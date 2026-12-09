import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { indexOf } from "../../build-tools.js";

export function writeUcrtStartup(wine, work, wineFunction) {
  const data = join(wine, "dlls/msvcrt/data.c");
  const environ = join(wine, "dlls/msvcrt/environ.c");
  const kernel = join(wine, "dlls/kernelbase/process.c");
  const onlyNarrow = wineFunction(environ, "env_init");
  const end = indexOf(onlyNarrow, "\n    if (!unicode && modif");
  writeFileSync(join(work, "wine-ucrt-env-length.inc"), wineFunction(kernel, "get_env_length"));
  const envStart = indexOf(onlyNarrow, "        char *ptr;\n") + "        char *ptr;\n".length;
  writeFileSync(join(work, "wine-ucrt-env.inc"), onlyNarrow.slice(0, envStart) +
    "        if (!environ_strings) return -1;\n" + onlyNarrow.slice(envStart, end) + "\n    return 0;\n}");
  const funcs = ["build_argv", "cmdline_to_argv", "__p___argc", "__p___argv",
    "_get_initial_narrow_environment", "_get_narrow_winmain_command_line"];
  writeFileSync(join(work, "wine-ucrt-startup.inc"), funcs.map(name => {
    const fn = wineFunction(data, name);
    if (name === "build_argv" || name === "cmdline_to_argv") {
      const line = indexOf(fn, "    argv = HeapAlloc(");
      const end = indexOf(fn, "\n", line) + 1;
      return fn.slice(0, end) + "    if (!argv) return NULL;\n" + fn.slice(end);
    }
    if (name === "_get_narrow_winmain_command_line") {
      const pos = indexOf(fn, "  s = GetCommandLineA();\n") + "  s = GetCommandLineA();\n".length;
      // The guest's backing command line is already cached under a lock.
      return (fn.slice(0, pos) + "  if (!s) return NULL;\n" + fn.slice(pos))
        .replace("  static char *narrow_command_line;\n", "")
        .replace("  if (narrow_command_line)\n      return narrow_command_line;\n\n", "")
        .replace("return narrow_command_line = s;", "return s;");
    }
    return fn;
  }).join("\n\n"));
}
