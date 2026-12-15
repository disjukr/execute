// Private test entry point. Only a fixed set of files is copied into the guest.
// Never give a compatibility probe the host file system, registry or shell.
import { memoryFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";
import "../browser/style.css";

import { targets, apis, compilerFiles, uiFonts } from "./graphics-inputs.js";

const params = new URLSearchParams(location.search);
const target = (params.get("target") ?? "fixture") as keyof typeof targets;
const api = params.get("api") ?? "dx11";
const display = document.querySelector("main")!;
const status = document.querySelector("#graphics-status")!;
const events: {ms: number, kind: string, title?: string}[] = [];
const output = new TextDecoder();
const probe = { events, stdout: "", files: [] as string[], fontReads: [] as string[] };
Object.assign(window, { graphicsProbe: probe });

try {
  if (!Object.hasOwn(targets, target)) throw Error("Unknown graphics target");
  if (target === "aio" && !apis.includes(api)) throw Error("Unknown graphics API");
  const files = [...targets[target]];
  if (target === "aio" && params.has("compiler")) files.push(...compilerFiles);
  const cwd = target === "chess" ? "C:\\Program Files\\Microsoft Games\\Chess\\" : "C:\\Graphics\\";
  const path = cwd + files[0];
  const initial = await Promise.all(files.map(async name => {
    const url = target === "fixture" || target === "interop" ? name : "content/" + target + "/" + name;
    const response = await fetch(url);
    if (!response.ok) throw Error("Missing input " + name);
    return [cwd + name.replaceAll("/", "\\"), await response.blob()] as const;
  }));
  if (params.has("fonts")) {
    for (const name of uiFonts) {
      const response = await fetch("content/fonts/" + name);
      if (!response.ok) throw Error("Missing font " + name);
      initial.push(["C:\\Windows\\Fonts\\" + name, await response.blob()]);
    }
  }
  const storage = memoryFileSystem(Object.fromEntries(initial));
  const fileSystem = {
    ...storage,
    readFile(name: string) {
      const file = storage.readFile(name);
      if (file && /^C:\\Windows\\Fonts\\/i.test(name) && !probe.fontReads.includes(name)) probe.fontReads.push(name);
      return file;
    },
    writeFile(name: string, data: Uint8Array) {
      if (probe.files.length < 50 && !probe.files.includes(name)) probe.files.push(name);
      return storage.writeFile(name, data);
    },
  };
  const args = target === "aio" ? ["--cube", api, "--bench", "3"] : [];
  const code = await runExecutable({path, cwd, args, d3d11Preview: target === "interop" || (target === "aio" && ["dx10", "dx11", "dx12"].includes(api))}, {
    assetsURL: "../assets/", display, fileSystem, isMuted: () => true,
    signal: new AbortController().signal,
    onOutput(chunk) {
      if (probe.stdout.length < 2048) probe.stdout += output.decode(chunk).slice(0, 2048);
    },
    onShellEvent(event) {
      if (events.length < 100) events.push({ ms: Math.round(performance.now()), kind: event.kind,
        ...("title" in event ? {title: String(event.title).slice(0, 180)} : {}) });
    },
  });
  status.textContent = "Exit code " + code;
} catch (error) {
  status.textContent = String(error);
}
