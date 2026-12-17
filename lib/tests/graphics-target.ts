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
const status = document.querySelector<HTMLOutputElement>("#graphics-status")!;
const interactive = params.has("interactive");
if (interactive) {
  document.title = "Execute · " + (target==="tm" ? "TrackMania Nations Forever" :
    target==="chess" ? "Chess Titans" : "AIO " + api.toUpperCase());
  status.textContent="Loading…";
  status.hidden=false;
}
const events: {ms: number, kind: string, title?: string}[] = [];
const output = new TextDecoder();
const probe = { events, stdout: "", resources:0, resourceBytes:0, files: [] as string[], fontReads: [] as string[],
  systemFiles:0, systemReads:[] as string[], systemApiSet:false, systemConfigRead:false };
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
  // Index the installation once, then fetch only files opened by the game.
  // The marker is tied to the file object, so renames, hard links and guest
  // replacements keep the usual memoryFileSystem semantics.
  const content=new WeakMap<Blob,{url:string;size:number;data?:Promise<Blob>}>();
  let apiSetSchema: Uint8Array | undefined;
  if (params.has("system")) {
    const response=await fetch("content/system/index.json");
    if (!response.ok) throw Error("Missing system DLL index");
    const {directory,entries,schema}: {directory:string;entries:{path:string;size:number}[];schema:boolean}=await response.json();
    if (!["SysWOW64","System32"].includes(directory)) throw Error("Unexpected system directory");
    probe.systemFiles=entries.length;
    if (schema) {
      const data=await fetch("content/system/apiset");
      if (!data.ok) throw Error("Missing system API set");
      apiSetSchema=new Uint8Array(await data.arrayBuffer());
      probe.systemApiSet=true;
    }
    entries.forEach(({path,size},id)=>{
      if (!/^[^\\/:]+\.dll$/i.test(path)) throw Error("Invalid system DLL name");
      const marker=new Blob();
      initial.push(["C:\\Windows\\"+directory+"\\"+path,marker]);
      content.set(marker,{url:"content/system/data/"+id,size});
    });
  }
  let configSnapshot: Blob | undefined;
  if (target==="tm" && params.has("solo")) {
    const index=await fetch("content/tm/index.json");
    if (!index.ok) throw Error("Missing the local TrackMania installation index");
    const entries: {path:string;size:number}[]=await index.json();
    entries.forEach(({path,size},id)=>{
      const marker=new Blob();
      initial.push([cwd+path.replaceAll("/","\\"),marker]);
      content.set(marker,{url:"content/tm/data/"+id,size});
    });
    if (params.has("systemConfig")) {
      const settings=await fetch("content/tm/system-config.gbx");
      if (!settings.ok) throw Error("Missing TrackMania settings snapshot");
      configSnapshot=await settings.blob();
      // Without a shell registry the game places its user directory
      // under the working directory. Only replace the in-memory entry.
      initial.push([cwd+"TrackMania\\Config\\Default.SystemConfig.Gbx",configSnapshot]);
    }
  }
  const storage = memoryFileSystem(Object.fromEntries(initial));
  if (params.has("system")) {
    storage.createDirectory("C:\\Program Files");
    storage.createDirectory("C:\\Program Files (x86)");
  }
  const fileSystem = {
    ...storage,
    stat(name:string,fields?:Parameters<typeof storage.stat>[1]) {
      const info=storage.stat(name,fields);
      if (info?.kind==="file") {
        const item=storage.readFile(name);
        const entry=item instanceof Blob && content.get(item);
        if (entry) return {...info,size:entry.size};
      }
      return info;
    },
    readFile(name: string) {
      const file = storage.readFile(name);
      if (configSnapshot && file===configSnapshot) probe.systemConfigRead=true;
      if (file && /^C:\\Windows\\Fonts\\/i.test(name) && !probe.fontReads.includes(name)) probe.fontReads.push(name);
      const entry=file instanceof Blob && content.get(file);
      if (!entry) return file;
      return entry.data??=fetch(entry.url).then(async response=>{
        const bytes=await response.blob();
        if (!response.ok || bytes.size!==entry.size) throw Error("Missing or changed installation data "+name);
        if (entry.url.startsWith("content/system/")) probe.systemReads.push(name);
        else {
          probe.resources++;
          probe.resourceBytes+=bytes.size;
        }
        return bytes;
      });
    },
    writeFile(name: string, data: Uint8Array) {
      if (probe.files.length < 50 && !probe.files.includes(name)) probe.files.push(name);
      return storage.writeFile(name, data);
    },
  };
  const args = target === "aio" && api !== "gui" ? ["--cube", api, "--bench", "3"] : [];
  status.hidden=true;
  const code = await runExecutable({path, cwd, args, d3d11Preview: target === "interop" || (target === "aio" && ["dx10", "dx11", "dx12", "gui"].includes(api))}, {
    assetsURL: "../assets/", display, fileSystem, apiSetSchema, isMuted: () => !interactive,
    d3d9FrameBudgetMs: target!=="tm" || !params.has("solo") ? undefined :
      params.has("realTime") ? false : params.has("frameMs") ? Number(params.get("frameMs")) : undefined,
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
if (interactive) status.hidden=false;
