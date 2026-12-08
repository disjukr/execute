import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";

const path = "C:\\shell-reveal.exe";
const folder = "C:\\Tools";
const catalog = ["first.txt", "second.txt", "not-selected.txt"].map(name => folder + "\\" + name);
const files: ExecuteFileSystem = memoryFileSystem({
  [path]: await fetch("./shell-reveal.exe").then(response => response.blob()),
  ...Object.fromEntries(catalog.map(filename => [filename, new Uint8Array([42])])),
});
const pane = document.querySelector<HTMLElement>("#files")!;
const mode = new URLSearchParams(location.search).get("mode");
if (mode !== "0") files.revealFiles = async request => {
  if (mode === "1" || request.folder !== folder ||
      (await Promise.all(request.items.map(filename => files.readFile(filename)))).some(file => !file))
    return false;
  const heading = document.createElement("h2");
  heading.textContent = request.folder;
  const list = document.createElement("div");
  list.setAttribute("role", "listbox");
  list.setAttribute("aria-multiselectable", "true");
  for (const filename of catalog) {
    const entry = document.createElement("div");
    entry.setAttribute("role", "option");
    entry.setAttribute("aria-selected", String(request.items.includes(filename)));
    entry.textContent = filename.split("\\").at(-1)!;
    if (request.edit && request.items.includes(filename)) entry.contentEditable = "true";
    list.append(entry);
  }
  pane.replaceChildren(heading, list);
  pane.dataset.reveals = String(Number(pane.dataset.reveals ?? 0) + 1);
  pane.dataset.previousEdit = [pane.dataset.previousEdit ?? "", String(request.edit)].filter(Boolean).join(",");
  return true;
};
const result = document.querySelector<HTMLElement>("#result")!;
try {
  const code = await runExecutable({path, args: [mode ?? "2"]}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    signal: new AbortController().signal, fileSystem: files, onShellEvent() {},
  });
  result.textContent = "Exit code " + code;
} catch (error) {
  result.textContent = String(error);
}
