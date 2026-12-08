import { memoryFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";

const path = "C:\\shell-exec.exe", child = "C:\\Guest Apps\\child payload.exe";
const stdout = document.querySelector<HTMLElement>("#stdout")!;
const result = document.querySelector<HTMLElement>("#result")!;
const files = memoryFileSystem({
  [path]: await fetch("./shell-exec.exe").then(response => response.blob()),
  [child]: await fetch("./shell-exec-child.exe").then(response => response.blob()),
  "C:\\Guest Apps\\context marker.txt": new Uint8Array([42]),
});
const attempts: string[] = [];
const decoder = new TextDecoder();
try {
  const code = await runExecutable({path, args: ["1"]}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    signal: new AbortController().signal,
    onOutput(chunk) { stdout.textContent += decoder.decode(chunk, {stream:true}); },
    fileSystem: { readFile(path) { attempts.push(path); return files.readFile(path); } },
    onShellEvent() {},
  });
  result.dataset.targets = JSON.stringify(attempts.filter(item => /\.exe$/i.test(item)));
  result.textContent = "Exit code " + code;
} catch (error) { result.textContent = String(error); }
