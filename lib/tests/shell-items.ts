import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";

const array = new URLSearchParams(location.search).has("array");
const fixture = array ? "shell-item-array.exe" : "shell-items.exe";
const path = "C:\\" + fixture, target = "C:\\Tools\\日本.ExE";
const mode = new URLSearchParams(location.search).get("mode") ?? "1";
const result = document.querySelector<HTMLElement>("#result")!;
const files: ExecuteFileSystem = memoryFileSystem({
  [path]: await fetch("./" + fixture).then(response => response.blob()),
  [target]: await fetch("./shell-items.exe").then(response => response.blob()),
});
if (mode === "2") {
  const file = await fetch("./shell-allocator.dll").then(response => response.blob());
  const read = files.readFile;
  files.readFile = path => path.toLowerCase() === "c:\\combase.dll" ? file : read(path);
}
const visited: string[] = [];
if (mode !== "0") files.stat = async path => {
  visited.push(path);
  if (path === "C:\\" || path === "C:\\Tools") return {kind:"directory"};
  if (path === target || path === "C:\\Tools\\ascii.txt" || (mode === "3" && path === "C:\\Tools\\Sub\\leaf.txt")) return {kind:"file"};
};
try {
  const code = await runExecutable({path, args: [mode]}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    signal: new AbortController().signal, fileSystem: files, onShellEvent() {},
  });
  result.dataset.visited = JSON.stringify(visited);
  result.textContent = "Exit code " + code;
} catch (error) { result.textContent = String(error); }
