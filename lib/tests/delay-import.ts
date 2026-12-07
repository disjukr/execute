import { runExecutable } from "../browser/launch";
import type { DllSearchRequest, ExecuteDllSearch } from "../browser/dll-search";
import { memoryFileSystem } from "../browser/file-system";

const query = new URLSearchParams(location.search);
const search = query.get("search");
const apiSet = query.get("apiSet");
const executable = apiSet ? `api-set-${apiSet}.exe` : search ? "dll-search.exe" : query.has("dll") ? "delay-host.exe"
  : query.has("crt") ? "delay-import-crt.exe" : "delay-import.exe";
const path = "C:\\apps\\" + executable;
const mode = query.has("skip") ? "n" : query.has("hook") ? "h" : "";
const files = memoryFileSystem();
files.writeFile(path, await fetch("./" + executable).then(response => response.blob()));
if (query.has("dll") || search) {
  const name = "delay-parent.dll";
  files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(response => response.blob()));
}
if (!apiSet && !mode) {
  const name = "delay-target.dll";
  files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(response => response.blob()));
}
const lookedUp: string[] = [];
const requested: DllSearchRequest[] = [];
let dllSearch: ExecuteDllSearch | undefined;
if (apiSet) {
  files.writeFile("C:\\apps\\api-set-forward.dll",
    await fetch("./api-set-forward.dll").then(r => r.blob()));
  files.writeFile("C:\\package\\combase.dll",
    await fetch("./combase-fixture.dll").then(r => r.blob()));
  dllSearch = {
    packageCandidates(request) {
      requested.push(request);
      return ["C:\\package\\" + request.name];
    },
  };
}
if (search) {
  const parent = await fetch("./delay-parent.dll").then(r => r.blob());
  const regular = await fetch("./delay-target.dll").then(r => r.blob());
  const packaged = await fetch("./package-target.dll").then(r => r.blob());
  files.writeFile("C:\\apps\\dynamic-target.dll", regular);
  files.writeFile("C:\\explicit\\dynamic-target.dll", regular);
  files.writeFile("C:\\package\\delay-parent.dll", parent);
  files.writeFile("C:\\package\\delay-target.dll", packaged);
  files.writeFile("C:\\package\\dynamic-target.dll", packaged);
  for (const [folder, value] of [["cwd", 67], ["apps", 65], ["package", 80]] as const) {
    files.writeFile("C:\\" + folder + "\\neighbor.dat", new Uint8Array([value]));
  }
  if (search !== "none") {
    dllSearch = {
      async packageCandidates(request) {
        requested.push(request);
        return ["C:\\missing", search === "precedence" ? "C:\\package" : "C:\\unused"]
          .map(root => root + "\\" + request.name);
      },
    };
  }
}
let reads = 0;
const fileSystem = {
  readFile(path: string) {
    if (search || apiSet) lookedUp.push(path.toLowerCase());
    if (path.toLowerCase().endsWith("\\delay-target.dll")) ++reads;
    return files.readFile(path);
  },
};
let output = "";
const decoder = new TextDecoder();
const result = document.querySelector<HTMLOutputElement>("#result")!;
try {
  const code = await runExecutable({ path, args: mode ? [mode] : [], cwd: search ? "C:\\cwd" : undefined }, {
    display: document.querySelector<HTMLElement>("#desktop")!,
    assetsURL: "../assets/",
    fileSystem,
    dllSearch,
    signal: new AbortController().signal,
    onShellEvent() {},
    onOutput(chunk) { output += decoder.decode(chunk, { stream: true }); },
  });
  result.value = JSON.stringify(search || apiSet ? { code, output, requested, lookedUp } : { code, reads, output });
} catch (error) {
  result.value = String(error);
}
