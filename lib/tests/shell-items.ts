import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";

const query = new URLSearchParams(location.search);
const array = query.has("array"), single = query.has("single-array"), temporary = query.has("temporary");
const pathOrdinal = query.has("path-ordinal");
const bindObject = query.has("bind-object");
const withParent = query.has("item-with-parent");
const bindFolderParentEx = query.has("bind-folder-parent-ex");
const bindFolderParent = bindFolderParentEx || query.has("bind-folder-parent");
const fixture = bindObject ? "shell-bind-to-object.exe" : withParent ? "shell-item-with-parent.exe" : bindFolderParentEx ? "shell-bind-folder-idlist-parent-ex.exe" :
  bindFolderParent ? "shell-bind-folder-idlist-parent.exe" : pathOrdinal ? "shell-path-ordinal.exe" : temporary ? "shell-temporary.exe" :
  array ? "shell-item-array.exe" : single ? "shell-single-item-array.exe" : "shell-items.exe";
const path = "C:\\" + fixture, target = "C:\\Tools\\日本.ExE";
const mode = query.get("mode") ?? "1";
const result = document.querySelector<HTMLElement>("#result")!;
const files: ExecuteFileSystem = memoryFileSystem({
  [path]: await fetch("./" + fixture).then(response => response.blob()),
  [target]: await fetch("./shell-items.exe").then(response => response.blob()),
});
const useAllocator = (!temporary && mode === "2") || ((bindFolderParent || withParent) && mode === "1");
if (mode === "0") delete files.stat; // Exercise a provider with no metadata capability.
if (useAllocator) {
  const allocator = bindFolderParent || withParent ? "shell-parent-array-allocator.dll" : "shell-allocator.dll";
  const file = await fetch("./" + allocator).then(response => response.blob());
  const read = files.readFile;
  files.readFile = path => path.toLowerCase() === "c:\\combase.dll" ? file : read(path);
}
const visited: string[] = [];
let goneHits=0, deniedHits=0;
if (mode !== "0") files.stat = async (path, fields) => {
  visited.push(path);
  if (bindObject) {
    const parent="C:\\Workspace\\Projects", pathDenied="C:\\Workspace\\Denied";
    if (path===parent || path===parent+"\\資料") return {kind:"directory"};
    if (path==="C:\\Workspace\\Note.txt") return {kind:"file"};
    if (path===pathDenied) {
      if (deniedHits++) throw Error("Permission denied");
      return {kind:"directory"};
    }
    throw Error("Unexpected Shell bind-object path");
  }
  if (withParent) {
    const parent="C:\\Workspace\\Projects";
    if (path===parent || path==="C:\\Workspace\\Other") return {kind:"directory"};
    if (path===parent+"\\Gone.txt") return goneHits++ ? undefined : {kind:"file"};
    if (path===parent+"\\Denied.txt") {
      if (deniedHits++) throw Error("Permission denied");
      return {kind:"file"};
    }
    if (path===parent+"\\資料.txt" || path===parent+"\\Nested\\Leaf.txt") return {kind:"file"};
    throw Error("Unexpected item-with-parent path");
  }
  if (bindFolderParent) {
    if (path === "C:\\Root\\Projects" || path === "C:\\Root\\Projects\\Next") return {kind:"directory"};
    if (path === "C:\\Root\\Projects\\日本語.txt" || path === "C:\\Root\\Projects\\Next\\Grand.txt") return {kind:"file"};
    throw Error("Unexpected folder parent path");
  }
  if (temporary) {
    if (!fields?.temporary) throw Error("Missing temporary metadata request");
    if (path === "E:\\Data\\flagged.txt") return {kind:"file",temporary:true};
    if (path === "E:\\Data\\ordinary.txt") return {kind:"file",temporary:false};
    if (path === "E:\\Denied\\unknown.txt") throw Error("Workspace denied");
    return undefined;
  }
  if (pathOrdinal && path === "C:\\Denied\\blocked.txt") throw Error("Workspace denied");
  if (path === "C:\\" || path === "C:\\Tools") return {kind:"directory"};
  if (path === target || path === "C:\\Tools\\ascii.txt" || (mode === "3" && path === "C:\\Tools\\Sub\\leaf.txt")) return {kind:"file"};
};
try {
  const code = await runExecutable({path, args: [mode]}, {
    assetsURL: "../assets/", display: document.querySelector<HTMLElement>("#desktop")!,
    dllSearch: useAllocator ? { filesystemFirst: ["combase.dll"] } : undefined,
    signal: new AbortController().signal, fileSystem: files, onShellEvent() {},
  });
  result.dataset.visited = JSON.stringify(visited);
  result.textContent = "Exit code " + code;
} catch (error) { result.textContent = String(error); }
