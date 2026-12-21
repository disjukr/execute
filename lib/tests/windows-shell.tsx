import { render } from "@solidjs/web";
import { ShellButton } from "../browser/shell-button";
import { ExecuteDesktop } from "../browser/index";
import { runExecutable } from "../browser/launch";
import { extensionRegistry } from "./windows-shell/extension";
import { memoryFileSystem, readBytes } from "../browser/file-system.js";
import "../browser/style.css";

const result = document.querySelector<HTMLOutputElement>("#result")!;
async function fixture() {
  const name = location.search === "?x86" ? "i386-theme-button.exe" : "theme-button.exe";
  const path = "C:\\Apps\\" + name;
  const response = await fetch(name);
  if (!response.ok) throw new Error("Missing " + name);
  const fileSystem = memoryFileSystem({[path]: await response.blob()});
  const code = await runExecutable({path}, {
    assetsURL: "../assets/", display: document.querySelector("main")!,
    fileSystem,
    signal: new AbortController().signal,
    onShellEvent() {},
  });
  if (code !== 42) return "Exit " + code;
  const width = 80, height = 24, stride = width * height;
  const bytes = await readBytes(fileSystem, "C:\\Apps\\buttons.bgra");
  if (!bytes) throw new Error("Guest did not save its output");
  const data = new Uint32Array(bytes.buffer, bytes.byteOffset, bytes.byteLength / 4);
  if (data.length !== 12 * stride) throw new Error("Expected 12 BGRA surfaces, received " + data.length);
  const ctx = document.querySelector("canvas")!.getContext("2d")!;
  for (let i = 0; i < 12; i++) {
    const image = ctx.createImageData(width, height);
    for (let j = 0; j < stride; j++) {
      const color = data[i * stride + j] & 0xffffff;
      if (i >= 6 && i < 11 && color !== (data[(i - 6) * stride + j] & 0xffffff)) {
        throw new Error("HWND and theme differ at state " + (i - 5) + " pixel " + j);
      }
      image.data.set([color >> 16, color >> 8 & 255, color & 255, 255], j * 4);
    }
    ctx.putImageData(image, i % 6 * width, Math.floor(i / 6) * height);
  }
  return "42";
}
async function desktop(run: boolean, view?: 32 | 64) {
  const root = "C:\\Sample";
  const exe = "C:\\Apps\\shell-dialog.exe";
  const fileSystem = memoryFileSystem({
    [exe]: await (await fetch("shell-dialog.exe")).blob(),
    [root+"\\Notes.txt"]: new TextEncoder().encode("Guest sample\r\n"),
    [root+"\\README.txt"]: new TextEncoder().encode("Windows shell reference".repeat(200)),
    [root+"\\Example.csv"]: new TextEncoder().encode("a,b"),
    "C:\\Elsewhere\\Private.txt": new Uint8Array(),
  }, {watchChanges:true,trackTimes:true});
  fileSystem.createDirectory(root+"\\Documents");
  fileSystem.createDirectory(root+"\\Pictures");
  // The three paths together exceed MAX_PATH. The COM dialog owns its
  // return storage independently of the caller's OPENFILENAME buffers.
  if (run) for (let i=1;i<=3;i++)
    fileSystem.writeFile(root+"\\Pictures\\"+i+"-한국어-"+"sample ".repeat(12)+".txt",new Uint8Array([i]));
  fileSystem.writeFile(root+"\\Documents\\한글.txt",new Uint8Array([1,2,3]));
  const dll = "C:\\Apps\\shell-menu-handler.dll";
  if (view) {
    const file = (view === 32 ? "i386-" : "") + "shell-menu-handler.dll";
    fileSystem.writeFile(dll, await (await fetch(file)).blob());
    Object.defineProperty(result,"markers",{get() {
      return ["invoked","released"].map(name => {
        const data = fileSystem.readFile(root+"\\"+name+".bin");
        if (data instanceof Uint8Array && data.byteLength === 12) {
          const bytes = new DataView(data.buffer,data.byteOffset,data.length);
          return [0,4,8].map(i => bytes.getUint32(i,true));
        }
        return [];
      });
    }});
  }
  document.body.style.cssText="margin:0;background:#dceafb;height:100vh;overflow:hidden";
  document.documentElement.lang="ko";
  const mount = document.createElement("div");
  mount.style.height="100%";
  document.body.replaceChildren(mount,result);
  const registry = view ? extensionRegistry(view,dll) : undefined;
  render(() => <ExecuteDesktop fileSystem={fileSystem} registry={registry}
    fileShell={{root,contextMenuHandlers:view, openFile(path) {
    result.dataset.opened = path;
    return true;
  }}} locale="ko_KR" assetsURL="../assets/" autoRun={run ? exe : undefined}
    shortcuts={[{path:exe,label:"Dialogs"}]}
    onExit={code => result.value = String(code)} onError={error => result.value = String(error)}/>,mount);
}
if (["?dialogs","?explorer","?ext32","?ext64"].includes(location.search)) {
  const view = location.search === "?ext32" ? 32 : location.search === "?ext64" ? 64 : undefined;
  desktop(location.search === "?dialogs",view).catch(error => result.value = String(error));
} else {
  const shell = document.querySelector<HTMLElement>("#shell")!;
  let clicks = 0;
  function clicked() { shell.dataset.clicks = String(++clicks); }
  render(() => <>
    <ShellButton label="Normal" onClick={clicked}>{""}</ShellButton>
    <ShellButton label="Disabled" onClick={clicked} disabled>{""}</ShellButton>
    <ShellButton label="Default" onClick={clicked} primary>{""}</ShellButton>
    <ShellButton onClick={clicked}>Cancel</ShellButton>
  </>, shell);
  fixture().then(value => result.value = value, error => result.value = String(error));
}
