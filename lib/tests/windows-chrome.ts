// Private launcher for a local installation. Program data is copied into an
// isolated virtual drive. No host profile or host registry handles are used.
import { memoryFileSystem } from "../browser/file-system";
import { runExecutable } from "../browser/launch";
import { createWorkspacePicker } from "../wine/file-dialog/workspace-picker.js";
import type { GuestFilePickerProvider } from "../browser/file-picker";
import { profileRegistry } from "./chrome-profile";
import { chromeWindows } from "./chrome-windows";
import { downloadContent, testNetwork } from "./chrome-network";
import "../browser/style.css";

type Inputs = {
  version: string;
  files: { path: string; size: number }[];
  fonts: Record<string, string>;
  url: string;
  lang: string;
  sites: string[];
  interactive: boolean;
  desktop: boolean;
  publicWeb: boolean;
  webgl: boolean;
  offlineApp: boolean;
  youtubeMedia: boolean;
  shadertoy: boolean;
  streamTracks?: number;
};
const display = document.querySelector("main")!;
const status = document.querySelector("output")!;
const probe = {
  session: 0, processes: 0, reusedPids: 0, active: 0, requests: [] as string[], errors: [] as string[],
  exit: undefined as number | undefined, failure: "",
};
Object.assign(window, { chromeProbe: probe });
const controller = new AbortController();
window.addEventListener("pagehide", () => controller.abort(), {once:true});

// Renderer and utility processes load the same large PE file. Stream one
// immutable input snapshot into shared memory so opening the DLL does not
// materialize another full Blob.arrayBuffer() in every process. The loader
// maps each process's sections and relocations into its own address space.
async function loadInput(index:number, size:number, path:string) {
  const response=await fetch("chrome-inputs/"+index,{signal:controller.signal});
  if (!response.ok) throw Error("Missing input "+path);
  if (size>=64*1024*1024 && /\.dll$/i.test(path) && response.body) {
    const bytes=new Uint8Array(new SharedArrayBuffer(size));
    const reader=response.body.getReader();
    let offset=0;
    for (;;) {
      const {value,done}=await reader.read();
      if (done) break;
      if (value.length>size-offset) {
        await reader.cancel();
        throw Error("Changed input "+path);
      }
      bytes.set(value,offset);
      offset+=value.length;
    }
    if (offset!==size) throw Error("Changed input "+path);
    return bytes;
  }
  const blob=await response.blob();
  if (blob.size!==size) throw Error("Changed input "+path);
  return blob;
}

async function prepare() {
  const response = await fetch("chrome-inputs");
  if (!response.ok) throw Error("Use dev/windows-chrome.mjs to provide a local Chrome installation.");
  const { files, fonts, version, url, lang, sites, interactive, desktop, publicWeb, webgl, offlineApp, youtubeMedia, shadertoy, streamTracks }: Inputs = await response.json();
  if (webgl && (sites.length || url!=="file:///C:/Test/page.html"))
    throw Error("--webgl is only available for the offline WebGL test");
  if (shadertoy && (new URL(url).origin!=="https://www.shadertoy.com" || sites[0]!=="www.shadertoy.com" ||
      sites.slice(1).some(host=>host!=="challenges.cloudflare.com")))
    throw Error("Unexpected site in Shadertoy mode");
  async function streamInput(name: string) {
    const response = await fetch("chrome-stream/"+name,{signal:controller.signal});
    if (!response.ok) throw Error("Missing stream fixture "+name);
    return new Uint8Array(await response.arrayBuffer());
  }
  if (streamTracks!==undefined && ((streamTracks!==1 && streamTracks!==2) || sites.length ||
      offlineApp || url!=="http://execute.test:8080/player")) throw Error("Invalid HTTP stream fixture");
  const stream=streamTracks ? {
    player:await streamInput("player"),
    tracks:await Promise.all(Array.from({length:streamTracks},(_,i)=>streamInput(String(i)))),
  } : undefined;
  Object.assign(probe,{webgl,shadertoy});
  const app = "C:\\Program Files\\Google\\Chrome\\Application\\";
  // Reserve a logical quota for the writable profile and downloads. The
  // installation and fonts below use zero-length markers backed by the host.
  const storage = memoryFileSystem({},{watchChanges:true,trackTimes:true,capacity:1024**3});
  const lazy = new WeakMap<Blob, { index: number; size: number; data?: ReturnType<typeof loadInput> }>();
  for (const [index, {path, size}] of files.entries()) {
    const marker = new Blob();
    storage.writeFile(path, marker);
    lazy.set(marker, {index, size});
  }
  for (const directory of ["Test","Temp","Users","Users\\User","Users\\User\\Downloads","Users\\User\\Documents","Users\\User\\AppData",
    "Users\\User\\AppData\\Local","Users\\User\\AppData\\Local\\Temp"])
    storage.createDirectory("C:\\" + directory);
  // Observe the final filename and compare its contents with the HTTP fixture.
  // Neither the profile nor the Downloads directory is backed by the host.
  const downloads="C:\\Users\\User\\Downloads";
  const saved = downloads+"\\execute.txt";
  const expected = new TextEncoder().encode(downloadContent);
  Object.defineProperty(probe, "downloadSize", {enumerable:true, get() {
    return storage.stat(saved)?.size;
  }});
  Object.assign(window, { async verifyDownload() {
    if (storage.stat(saved)?.size !== expected.length) return false;
    const file = storage.readFile(saved);
    const bytes = file instanceof Blob ? new Uint8Array(await file.arrayBuffer()) : file;
    return bytes && expected.every((byte, i) => bytes[i] === byte);
  }});
  const printed=downloads+"\\Execute ready.pdf";
  const page=downloads+"\\Execute ready.html";
  const archive=downloads+"\\Execute ready.mhtml";
  Object.defineProperties(probe,{
    printSize:{enumerable:true,get:() => storage.stat(printed)?.size},
    pageSize:{enumerable:true,get:() => storage.stat(page)?.size},
    archiveSize:{enumerable:true,get:() => storage.stat(archive)?.size},
  });
  // The harness can inspect only the offline fixture outputs. No guest
  // filesystem object or general-purpose read API is exposed to the page.
  Object.assign(window, { async verifySaved(kind:string) {
    const file=storage.readFile(kind==="pdf" ? printed : kind==="mhtml" ? archive : page);
    if (!file) return false;
    const bytes=file instanceof Blob ? new Uint8Array(await file.arrayBuffer()) : file;
    const decoder=new TextDecoder();
    if (kind==="pdf") {
      if (!decoder.decode(bytes.slice(0,8)).startsWith("%PDF-")) return false;
      const tail=decoder.decode(bytes.slice(-512));
      const offset=Number(/startxref\s+(\d+)\s+%%EOF\s*$/.exec(tail)?.[1]);
      return offset>0 && offset<bytes.length &&
        /^(xref|\d+\s+\d+\s+obj)\b/.test(decoder.decode(bytes.slice(offset,offset+48)));
    }
    const html=decoder.decode(bytes);
    if (kind==="mhtml") {
      const boundary=/boundary="([^"]+)"/i.exec(html)?.[1];
      return !!boundary && html.includes("Content-Type: multipart/related") &&
        html.includes("Subject: Execute ready") && html.includes("Content-Type: text/html") &&
        html.includes("/graphic.svg") && html.trimEnd().endsWith("--"+boundary+"--");
    }
    return html.includes("Hello, Chrome.") && html.includes("Execute ready") && html.includes("</html>");
  }});
  Object.assign(window, { async verifyBookmark() {
    const file = storage.readFile("C:\\Test\\Profile\\Default\\Bookmarks");
    if (!file) return false;
    const data = file instanceof Blob ? await file.text() : new TextDecoder().decode(file);
    const {roots} = JSON.parse(data) as {roots: Record<string, {children: {url?:string}[]}>};
    return Object.values(roots).some(folder => folder.children.some(entry => entry.url === url));
  }});
  const fileSystem = {
    ...storage,
    stat(path: string, fields?: Parameters<typeof storage.stat>[1]) {
      const info = storage.stat(path, fields);
      if (info?.kind !== "file") return info;
      const file = storage.readFile(path);
      const entry = file instanceof Blob && lazy.get(file);
      return entry ? {...info, size:entry.size} : info;
    },
    readFile(path: string) {
      const file = storage.readFile(path);
      const entry = file instanceof Blob && lazy.get(file);
      if (!entry) return file;
      return entry.data ??= loadInput(entry.index,entry.size,path);
    },
  };
  const args = [
    "--user-data-dir=C:\\Test\\Profile", "--no-first-run", "--no-default-browser-check",
    "--disable-background-networking", "--disable-component-update",
    // Use the installed Windows ANGLE and SwiftShader binaries in the
    // guest. Keep Chromium's desktop compositor in software.
    ...(webgl || shadertoy ? ["--disable-gpu-compositing","--use-gl=angle","--use-angle=swiftshader"] :
      ["--disable-gpu","--use-gl=disabled","--disable-software-rasterizer","--disable-webgl"]),
    // Each spare Windows process needs its own emulated address space.
    "--disable-features=PreloadTopChromeWebUI,SpareRendererForSitePerProcess",
    "--lang=" + lang, url,
  ];
  const registry=profileRegistry(fonts);
  document.documentElement.lang=lang;
  const pick=createWorkspacePicker({
    root:downloads,
    list(folder:string) {
      return storage.listDirectory(folder)?.map(name => ({name,kind:storage.stat(folder+"\\"+name)?.kind}));
    },
    stat:(path:string) => storage.stat(path)?.kind,
    canWrite:(path:string) => storage.stat(path)?.kind!=="directory",
  });
  // Ignore a guest application's suggested folder outside this workspace.
  // No native file picker or host filesystem handle is available here.
  const filePicker: GuestFilePickerProvider = (request,signal) =>
    pick({...request,folder:downloads},signal) as ReturnType<GuestFilePickerProvider>;
  const dataProtectionKey=await crypto.subtle.generateKey({name:"AES-GCM",length:256},false,["encrypt","decrypt"]);
  const shortcut={path:app + "chrome.exe", args, d3d11Preview:false};
  const providers={assetsURL:"../assets/",locale:"ko_KR" as const,fileSystem,filePicker,registry,dataProtectionKey};
  const network=()=>testNetwork(path => {
    if (probe.requests.length < 256) probe.requests.push(path);
  }, sites,offlineApp ? (probe.session===1 ? "install" : "offline") : undefined,youtubeMedia,stream,publicWeb);
  if (desktop) {
    const {mountDesktop}=await import("./chrome-desktop");
    probe.session++;
    mountDesktop(display,status,version,{...providers,network:network(),
      shortcuts:[{...shortcut,label:"Google Chrome"}],autoRun:shortcut});
    return;
  }
  const pids=new Set<number>();
  const updateWindows=chromeWindows(document.getElementById("windows")!,lang);
  const launch = (drained: () => void) => runExecutable(shortcut, {
    ...providers,display,signal:controller.signal,isMuted:() => !interactive,network:network(),
    onShellEvent(event,send) {
      updateWindows(event,send);
      if (event.kind === "drained") drained();
      if (event.kind === "surfaceShown") status.hidden = true;
      if (event.kind === "processStarted") {
        if (pids.has(event.pid)) probe.reusedPids++;
        pids.add(event.pid);
        probe.processes++;
        probe.active++;
      }
      if (event.kind === "processClosed") {
        probe.active--;
        if (event.error && probe.errors.length < 10) probe.errors.push(String(event.error));
      }
    },
  });
  return {launch,version,lang,pids};
}

async function main() {
  // Keep the same ephemeral guest drive, registry and data protection key
  // across relaunches. Closing the host page discards all three.
  const session=await prepare();
  if (!session) return;
  const {launch,version,lang,pids}=session;
  while (!controller.signal.aborted) {
    probe.exit=undefined;
    pids.clear();
    probe.session++;
    status.textContent = "Starting Windows Chrome " + version + "…";
    const drained=Promise.withResolvers<void>();
    probe.exit = await launch(drained.resolve);
    // The browser exits before its last helper in some releases. Wait for
    // the old process group to release files before opening the same profile.
    status.textContent=lang==="ko" ? "Chrome을 종료하는 중…" : "Closing Windows Chrome…";
    await drained.promise;
    status.hidden = false;
    if (probe.exit!==0 || probe.errors.length || probe.active) {
      status.textContent = probe.errors[0] || "Windows Chrome exited with code " + probe.exit;
      break;
    }
    status.textContent = lang==="ko" ? "Chrome을 종료했습니다." : "Windows Chrome closed.";
    const button=document.createElement("button");
    button.textContent=lang==="ko" ? "다시 열기" : "Reopen Chrome";
    status.append(button);
    await new Promise<void>(resolve => button.addEventListener("click",() => resolve(),{once:true}));
  }
}
await main().catch(error => {
  probe.failure = String(error);
  status.textContent = probe.failure;
  status.hidden = false;
});
