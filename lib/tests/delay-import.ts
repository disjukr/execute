import { runExecutable } from "../browser/launch";
import { memoryFileSystem } from "../browser/file-system";

const query = new URLSearchParams(location.search);
const executable = query.has("dll") ? "delay-host.exe"
  : query.has("crt") ? "delay-import-crt.exe" : "delay-import.exe";
const path = "C:\\apps\\" + executable;
const mode = query.has("skip") ? "n" : query.has("hook") ? "h" : "";
const files = memoryFileSystem();
files.writeFile(path, await fetch("./" + executable).then(response => response.blob()));
if (query.has("dll")) {
  const name = "delay-parent.dll";
  files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(response => response.blob()));
}
if (!mode) {
  const name = "delay-target.dll";
  files.writeFile("C:\\apps\\" + name, await fetch("./" + name).then(response => response.blob()));
}
let reads = 0;
const fileSystem = {
  readFile(path: string) {
    if (path.toLowerCase().endsWith("\\delay-target.dll")) ++reads;
    return files.readFile(path);
  },
};
let output = "";
const decoder = new TextDecoder();
const result = document.querySelector<HTMLOutputElement>("#result")!;
try {
  const code = await runExecutable({ path, args: mode ? [mode] : [] }, {
    display: document.querySelector<HTMLElement>("#desktop")!,
    assetsURL: "../assets/",
    fileSystem,
    signal: new AbortController().signal,
    onShellEvent() {},
    onOutput(chunk) { output += decoder.decode(chunk, { stream: true }); },
  });
  result.value = JSON.stringify({ code, reads, output });
} catch (error) {
  result.value = String(error);
}
