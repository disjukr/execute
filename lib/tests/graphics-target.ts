// Private test entry point. Only a fixed set of files is copied into the guest.
// Never give a compatibility probe the host file system, registry or shell.
import { memoryFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";
import { tracePulmu } from "./pulmu-trace";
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
const policy = target==="tm" && params.has("solo") ? params.get("promotions") : null;
const tier2 = params.has("tier2") ? params.get("tier2")==="1" : undefined;
const promotions = policy===null ? undefined : policy==="loop" || policy==="paths" || policy==="auto" ? policy : policy==="1";
const events: {ms: number, kind: string, title?: string}[] = [];
const output = new TextDecoder();
const probe = { events, stdout: "", resources:0, resourceBytes:0, files: [] as string[], fontReads: [] as string[],
  tier2, promotions, systemFiles:0, systemReads:[] as string[], systemApiSet:false, systemConfigRead:false,
  savedGameBytes:0, savedMoves:[] as string[], localizedFolders:0, firstExitMs:0 };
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
  // A profile without Saved Games skips the Shell calls made on shutdown.
  // Keep all writes in this probe, including both folders' desktop.ini files.
  const profile = "C:\\Users\\Player";
  if (target === "chess") {
    for (const folder of ["C:\\Users", profile, profile+"\\Saved Games", profile+"\\AppData", profile+"\\AppData\\Local"])
      storage.createDirectory(folder);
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
  const launch = () => runExecutable({path, cwd, args, d3d11Preview: target === "interop" || (target === "aio" && ["dx10", "dx11", "dx12", "gui"].includes(api))}, {
    assetsURL: "../assets/", display, fileSystem, apiSetSchema, isMuted: () => !interactive,
    tier2, tier3: promotions, onPulmu: tracePulmu,
    registry: target === "chess" ? {
      hasKey: key => key.hive==="HKEY_CURRENT_USER" && key.path.toLowerCase()==="volatile environment",
      readValue(key, name) {
        if (key.hive!=="HKEY_CURRENT_USER" || key.path.toLowerCase()!=="volatile environment" ||
            name.toUpperCase()!=="USERPROFILE") return;
        const value=Uint16Array.from([...profile,"\0"], ch=>ch.charCodeAt(0));
        return {type:1, bytes:new Uint8Array(value.buffer)};
      },
    } : undefined,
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
  let code=await launch();
  if (!interactive && target==="chess" && code===0) {
    for (const name of probe.files) {
      if (!name.toLowerCase().startsWith(profile.toLowerCase()+"\\saved games\\")) continue;
      const data=storage.readFile(name);
      if (!data) continue;
      const bytes=data instanceof Blob ? new Uint8Array(await data.arrayBuffer()) : data;
      if (/\.chesstitanssave-ms$/i.test(name)) {
        probe.savedGameBytes=bytes.length;
        // Rich Game Media header followed by the optional image and move text.
        // A valid header alone is not a playable save.
        if (bytes.length>=24 && new TextDecoder().decode(bytes.subarray(0,4))==="RGMH") {
          const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.length);
          const start=view.getUint32(8,true)+view.getUint32(20,true);
          const moves=new TextDecoder().decode(bytes.subarray(start)).split(/\r?\n\r?\n/)[1];
          probe.savedMoves=moves?.trim().split(/\s+/) ?? [];
        }
      } else if (/\\desktop\.ini$/i.test(name)) {
        const text=new TextDecoder(bytes[0]===0xff ? "utf-16le" : "utf-8").decode(bytes);
        if (/^LocalizedResourceName=@.+,-\d+$/mi.test(text)) probe.localizedFolders++;
      }
    }
    if (probe.localizedFolders!==2 || probe.savedMoves[0]!=="e2e4" ||
        !/^[a-h][1-8][a-h][1-8]$/.test(probe.savedMoves[1] ?? ""))
      throw Error("Incomplete saved game or folder metadata");
    // Launch another guest process against the same private file system.
    probe.firstExitMs=Math.round(performance.now());
    code=await launch();
  }
  status.textContent = "Exit code " + code;
} catch (error) {
  status.textContent = String(error);
}
if (interactive) status.hidden=false;
