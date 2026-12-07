import { windowsPath } from "./windows-path";

export interface LaunchSpec {
  /** Absolute guest Windows path to the executable. */
  path: string;
  /** Arguments after argv[0]. */
  args?: readonly string[];
  /** Absolute guest Windows working directory, defaulting to the EXE directory. */
  cwd?: string;
}

// Win32 supplies one command-line string. Quote each argument using the CRT
// rules: escape a quote and double the preceding backslashes, and double
// trailing backslashes before the closing quote.
function quoteArgument(arg: string) {
  if (arg && !/[ \t"]/.test(arg)) return arg;
  return '"' + arg.replace(/(\\*)("|$)/g, (_, slashes, quote) =>
    slashes + slashes + (quote ? '\\"' : "")
  ) + '"';
}

export function prepareLaunch({ path, args = [], cwd }: LaunchSpec) {
  path = windowsPath(path);
  if (path.length >= 2048 || path.includes('"') || path.length === 3)
    throw new Error("Invalid guest executable path.");
  if (cwd !== undefined) {
    cwd = windowsPath(cwd);
    if (!cwd.endsWith("\\")) cwd += "\\";
  }
  const directory = cwd ?? path.slice(0, path.lastIndexOf("\\") + 1);
  // Wine gives the current directory a fixed MAX_PATH buffer.
  if (directory.length >= 260)
    throw new Error("The guest working directory exceeds the Wine MAX_PATH limit.");
  if (args.some((arg) => arg.includes("\0")))
    throw new Error("Launch arguments cannot contain NUL.");
  const commandLine = [path, ...args].map(quoteArgument).join(" ");
  if (commandLine.length >= 2048)
    throw new Error("The Windows command line exceeds 2,047 UTF-16 code units.");
  return { path, cwd, commandLine };
}
