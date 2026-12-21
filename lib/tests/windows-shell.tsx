import { render } from "@solidjs/web";
import { ShellButton } from "../browser/shell-button";
import { runExecutable } from "../browser/launch";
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
