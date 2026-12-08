import { createComponent } from "solid-js";
import { render } from "@solidjs/web";
import { ExecuteDesktop, type ExecuteRecentDocument } from "../browser";
import { memoryFileSystem, type ExecuteFileSystem } from "../browser/file-system";

const path = "C:\\shell-recent.exe";
const blob = await fetch("./shell-recent.exe").then(response => response.blob());
const result = document.querySelector<HTMLElement>("#result")!;
const events: (readonly ExecuteRecentDocument[])[][] = [[], []];
const visited: string[][] = [[], []];
let done = 0;
for (const [id, sel] of ["#desktop", "#second-desktop"].entries()) {
  const files: ExecuteFileSystem = memoryFileSystem({ [path]: blob });
  files.writeFile = () => { throw Error("RecentDocs must not write to injected windows files"); };
  files.stat = async (path) => {
    visited[id].push(path);
    const key = path.toLowerCase();
    if (key === "c:\\tools") return {kind:"directory"};
    if (key === "c:\\tools\\日本.txt" || key === "c:\\tools\\ascii.txt" ||
        key === "c:\\tools\\isolated.txt") return {kind:"file"};
  };
  let output = "";
  const decode = new TextDecoder();
  render(() => createComponent(ExecuteDesktop, {
    assetsURL: "../assets/",
    fileSystem: files,
    shortcuts: [],
    autoRun: {path,args:[id === 0 ? "1" : "0"]},
    onRecentDocumentsChange(list) { events[id].push(list); },
    onError(error) { result.textContent = String(error); },
    onOutput(chunk) {
      output += decode.decode(chunk,{stream:true});
      if (output === "DONE" && ++done === 2) {
        result.dataset.visited=JSON.stringify(visited);
        result.dataset.events=JSON.stringify(events);
        result.textContent="Both guest desktops finished";
      }
    },
  }), document.querySelector<HTMLElement>(sel)!);
}
