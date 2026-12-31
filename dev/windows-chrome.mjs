// SPDX-License-Identifier: MIT
// The host only runs its own browser. The input PE and data files go to Execute.
import {execFileSync,spawn} from "node:child_process";
import {randomUUID} from "node:crypto";
import {createReadStream, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync,
  readdirSync, rmSync, writeFileSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {basename, dirname, extname, join, resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {windowsShellIcons} from "./windows-shell-icons.ts";
import {snapshotChromeFolders} from "./chrome-folder.mjs";
import {writePulmuTraining} from "./pulmu-training.mjs";
import {pulmuAssetRange} from "../lib/tests/pulmu-range.mjs";
import {parseWindowsTestArgs,windowsTestPort,windowsTestRuntime,windowsTestUrl} from "./windows-test-runtime.mjs";
import {resolveSites, siteTransport} from "./chrome-tcp.mjs";
import {MissingPicture,monitorTone,playbackButton,playbackError,playbackMotion,playbackTrack,playerReady,retryUnplayedVideo,watchPlaybackError} from "./chrome-playback.mjs";
import {resultHeadings,browserSearch} from "./chrome-search.mjs";
import {monitorStream,streamClockFilter,streamFrame,streamPresentation,streamRanges,streamTiming} from "./chrome-stream.mjs";

const values = parseWindowsTestArgs({
  folder:{type:"string",multiple:true},
  serve:{type:"boolean"}, offline:{type:"boolean"},
  gpu:{type:"boolean"}, "disable-gpu":{type:"boolean"}, swiftshader:{type:"boolean"},
  interactive:{type:"boolean"}, scroll:{type:"boolean"}, restart:{type:"boolean"},
  devtools:{type:"boolean"}, idle:{type:"string"}, audio:{type:"boolean"}, download:{type:"boolean"},
  bookmark:{type:"boolean"}, print:{type:"boolean"}, "save-page":{type:"boolean"}, upload:{type:"boolean"},
  midi:{type:"boolean"}, webgl:{type:"boolean"}, webcodecs:{type:"boolean"}, shader:{type:"boolean"}, windows:{type:"boolean"}, "allow-host":{type:"string",multiple:true},
  "offline-app":{type:"boolean"}, "youtube-media":{type:"boolean"}, shadertoy:{type:"boolean"},
  duckduckgo:{type:"boolean"}, "duckduckgo-wiki":{type:"boolean"}, youtube:{type:"boolean"}, "youtube-long":{type:"boolean"},
  "youtube-search":{type:"boolean"}, stream:{type:"boolean"}, "webm-stream":{type:"boolean"}, "stream-http":{type:"boolean"},
  ...Object.fromEntries(["chrome", "out", "timeout", "fonts-dir", "html", "pdf", "url", "site", "expect-title", "lang"]
    .map(name => [name, {type:"string"}])),
});
if (values.help) {
  console.log("node dev/windows-chrome.mjs [--chrome PATH] [--runtime DIR] [--fonts-dir DIR]\n" +
    "  --interactive                                           Open a disposable desktop\n" +
    "  --serve [--rebuild]                                     Open a local Execute desktop with public web browsing\n" +
    "  --port NUMBER                                           Reuse a loopback origin across --serve launches\n" +
    "  --folder DIR                                            Copy a folder into the guest Desktop (repeatable with --serve)\n" +
    "  --offline                                               Use the local test page without external networking\n" +
    "  --tier2 | --no-tier2                                    Enable or disable CFG promotion\n" +
    "  --no-tier3                                              Disable automatic Tier 3 promotion\n" +
    "  --trace-pulmu                                           Collect worker timings and DLL profile votes\n" +
    "  --gpu                                                   Use Windows ANGLE with Execute D3D11 and WebGPU (default)\n" +
    "  --disable-gpu                                           Run with software compositing and WebGL disabled\n" +
    "  --swiftshader                                           Use the bundled CPU rasterizer for WebGL tests\n" +
    "  --html FILE | --pdf FILE | --url URL | --site HTTPS_URL Choose a different start page\n" +
    "  --expect-title TEXT [--scroll]                          Test the selected page instead of opening it interactively\n" +
    "  --lang en-US|ko                                         Guest browser language (default en-US)\n" +
    "  --out DIR [--timeout SECONDS] [--restart]               Run the offline HTTP test\n" +
    "  --idle SECONDS                                          Let the offline page sit before sending input\n" +
    "  --devtools                                              Also exercise the guest DevTools console\n" +
    "  --windows                                               Switch, close, minimize and restore separate guest windows\n" +
    "  --bookmark                                              Save a bookmark and find text using only the keyboard\n" +
    "  --download                                              Verify a text download in the guest drive\n" +
    "  --upload                                                Download and post that file to the in-memory HTTP test\n" +
    "  --print                                                 Save a PDF and reopen it through the guest file picker\n" +
    "  --save-page                                             Save HTML and MHTML, then reopen the archive\n" +
    "  --audio                                                 Run the local Web Audio output test\n" +
    "  --webm-stream                                           Play separate VP9 and Opus streams offline (needs FFmpeg)\n" +
    "  --stream-http                                           Fetch the selected stream in ranges through the guest HTTP stack\n" +
    "  --stream                                                Play 96 seconds of fragmented MP4 offline (needs FFmpeg)\n" +
    "  --midi                                                  Play three notes on the virtual MIDI synthesizer\n" +
    "  --webgl                                                 Test WebGL 1 and 2 with the bundled local page\n" +
    "  --webcodecs                                             Check hardware video encode, decode and canvas output\n" +
    "  --shader                                                Switch, pause and resume two WebGL 2 works offline\n" +
    "  --offline-app                                           Reopen a service worker app without its virtual server\n" +
    "  --allow-host NAME                                       Add an exact HTTPS host for --site (repeatable)\n" +
    "  --duckduckgo                                            Open DuckDuckGo or verify a search and scroll\n" +
    "  --duckduckgo-wiki                                       Open a result on Korean Wikipedia and return to DuckDuckGo\n" +
    "  --youtube                                               Play Me at the zoo and check for the end of the clip\n" +
    "  --youtube-search                                        Search the home page for Me at the zoo and play the result\n" +
    "  --youtube-long                                          Check sustained playback of Big Buck Bunny\n" +
    "  --youtube-media                                         Allow pinned video edge hosts for www.youtube.com\n" +
    "  --shadertoy                                             Use Windows ANGLE in the guest for www.shadertoy.com");
  process.exit(0);
}
const serve = !!values.serve;
if (values.port!==undefined && !serve) throw Error("--port requires --serve");
const port=windowsTestPort(values.port);
if (values.folder && !serve) throw Error("--folder requires --serve");
const interactive = !!values.interactive || serve;
if (values.rebuild && (!serve || values.runtime !== undefined))
  throw Error("--rebuild requires --serve without a custom --runtime");
if (values.upload) values.download=true;
const lang = values.lang ?? "en-US";
if (!["en-US","ko"].includes(lang)) throw Error("Use --lang en-US or --lang ko");
if (interactive && (values.out || values.timeout)) throw Error("Use --out and --timeout in automated mode");
const offlineApp=!!values["offline-app"];
const shadertoy=!!values.shadertoy;
if ([values.gpu,values["disable-gpu"],values.swiftshader].filter(Boolean).length>1)
  throw Error("Choose one of --gpu, --disable-gpu or --swiftshader");
const graphics=values["disable-gpu"] ? "disabled" : values.swiftshader ? "swiftshader" : "d3d11";
if (values.webcodecs && graphics!=="d3d11") throw Error("--webcodecs requires the D3D11 graphics path");
if (values.swiftshader && !(values.webgl || values.shader || shadertoy))
  throw Error("--swiftshader requires --webgl, --shader or --shadertoy");
if (graphics==="disabled" && (values.webgl || values.shader || shadertoy))
  throw Error("WebGL tests require --gpu or --swiftshader");
const searchVideo=values["youtube-search"];
const shortVideo=values.youtube || searchVideo;
const video=shortVideo || values["youtube-long"];
const wiki=values["duckduckgo-wiki"];
const duck=values.duckduckgo || wiki;
const publicTest=duck || video;
if (values.offline && (!serve || publicTest || shadertoy || values.site || values["allow-host"] || values["youtube-media"]))
  throw Error("Use --offline with --serve without a public site or host list");
if (publicTest) {
  if ([values.duckduckgo,wiki,values.youtube,searchVideo,values["youtube-long"]].filter(Boolean).length>1 ||
      shadertoy || values.site!==undefined ||
      values["allow-host"] || values["youtube-media"] || values["expect-title"]!==undefined || values.scroll)
    throw Error("Choose one public test without additional sites, hosts, --expect-title or --scroll");
  if (duck) {
    values.site="https://duckduckgo.com/";
    values["allow-host"]=["links.duckduckgo.com","external-content.duckduckgo.com","icons.duckduckgo.com"];
    if (wiki) values["allow-host"].push("ko.wikipedia.org","upload.wikimedia.org","thumb.wikimedia.org");
  } else {
    values.site=searchVideo ? "https://www.youtube.com/" :
      "https://www.youtube.com/watch?v="+(values.youtube ? "jNQXAC9IVRw" : "aqz-KE-bpKQ");
    values["youtube-media"]=true;
    values["allow-host"]=["i.ytimg.com","yt3.ggpht.com","www.gstatic.com","fonts.gstatic.com","fonts.googleapis.com"];
  }
  if (!interactive) values["expect-title"]=duck ? "DuckDuckGo" :
    shortVideo ? "Me at the zoo" : "Big Buck Bunny";
}
if (shadertoy) {
  values.site ??= "https://www.shadertoy.com/";
  if (new URL(values.site).hostname !== "www.shadertoy.com" ||
      values["allow-host"]?.some(host=>host!=="challenges.cloudflare.com"))
    throw Error("--shadertoy only supports www.shadertoy.com and its verification service");
}
const streamTest=values.stream || values["webm-stream"];
const streamHttp=values["stream-http"];
if (streamHttp && !streamTest) throw Error("--stream-http requires --stream or --webm-stream");
const fixtures=["audio","stream","webm-stream","midi","webgl","webcodecs","shader","offline-app"].filter(name=>values[name]);
if (fixtures.length) {
  if (fixtures.length>1) throw Error("Choose one of --audio, --stream, --webm-stream, --midi, --webgl, --webcodecs, --shader or --offline-app");
  const test=streamTest ? "stream" : fixtures[0];
  if ([values.url,values.html,values.site,values.pdf,values["expect-title"]].some(v=>v!==undefined) || values.scroll)
    throw Error("--"+fixtures[0]+" selects its own local page and completion test");
  if (offlineApp) values.url="http://127.0.0.1:8080/";
  else values.html=join(import.meta.dirname,"chrome-"+test+"-tests.html");
  if (!interactive) values["expect-title"]={audio:"Audio complete",stream:"Stream complete",midi:"MIDI complete",
    webgl:"WebGL passed",webcodecs:"WebCodecs passed",shader:"Shader passed","offline-app":"Memo ready"}[test];
}
const pages = [values.url,values.html,values.pdf,values.site].filter(v => v !== undefined);
if (pages.length > 1 || pages.some(v => !v.trim())) throw Error("Choose one of --html, --pdf, --url or --site");
const custom = pages.length === 1;
// Only the manual browser gets general web access. Explicit host lists,
// local files and automated fixtures keep their original network policy.
const publicWeb = serve && !values.offline && !fixtures.length && !values.html && !values.pdf &&
  (!values.site || !!values.duckduckgo) && !shadertoy;
if ((values.restart || values.devtools || values.bookmark || values.download || values.print ||
     values.windows || values["save-page"] || values.idle!==undefined) && (interactive || custom))
  throw Error("Use --restart, --devtools, --windows, --bookmark, --download, --upload, --save-page, --print and --idle with the default offline test");
if (custom && !interactive && !values["expect-title"]?.trim())
  throw Error("Use --interactive or --expect-title with --url, --html, --pdf or --site");
if (values["expect-title"] !== undefined && (!custom || interactive))
  throw Error("Use --expect-title only with an automated --url, --html, --pdf or --site test");
if (values.scroll && !values["expect-title"]) throw Error("Use --scroll with --expect-title");
const idle = Number(values.idle ?? 0);
if (!Number.isSafeInteger(idle) || idle<0) throw Error("Expected a non-negative number of seconds for --idle");
const timeout = Number(values.timeout ?? (idle + (publicTest ? 900 : values.devtools ? 420 : 240) +
  (values.print ? 240 : 0) + (values["save-page"] ? 150 : 0) + (values.upload ? 60 : 0) + (values.windows ? 90 : 0)));
if (!Number.isFinite(timeout) || timeout <= 0) throw Error("Invalid --timeout");
const out = resolve(values.out ?? "build/windows-chrome");
const page = "tests/windows-chrome.html";
const standard = join(process.env.ProgramFiles ?? "C:/Program Files", "Google/Chrome/Application/chrome.exe");
const host = process.env.CHROME || process.env.EXECUTE_TEST_CHROME ||
  (process.platform === "win32" ? standard : "google-chrome");
const exe = resolve(values.chrome ?? standard);
const input = readFileSync(exe);
const pe = input.length >= 64 ? input.readUInt32LE(60) : 0;
if (input.toString("ascii",0,2) !== "MZ" || pe + 26 > input.length ||
    input.readUInt32LE(pe) !== 0x4550 || input.readUInt16LE(pe+4) !== 0x8664)
  throw Error("Expected a Windows x64 Chrome executable");

// An update may leave two version directories side by side. Match the fixed
// version resource to an installed chrome.dll instead of choosing the newest.
const app = dirname(exe);
const signature = Buffer.from("bd04effe00000100", "hex");
let version;
for (let pos = input.indexOf(signature); pos >= 0 && pos+16 <= input.length;
     pos = input.indexOf(signature,pos+1)) {
  const candidate = [10,8,14,12].map(n => input.readUInt16LE(pos+n)).join(".");
  if (existsSync(join(app,candidate,"chrome.dll"))) { version = candidate; break; }
}
if (!version) throw Error("No matching version directory with chrome.dll next to " + exe);
const guestApp = "C:\\Program Files\\Google\\Chrome\\Application\\";
const home = "http://execute.test:8080/";
const url = streamHttp ? "http://execute.test:8080/player" : values.html ? "file:///C:/Test/page.html" :
  values.pdf ? "file:///C:/Test/document.pdf" : values.site ?? values.url ??
  (publicWeb ? "https://duckduckgo.com/" : home);
if (!/^(?:https?:\/\/|file:\/\/\/|chrome:\/\/|about:blank)/i.test(url)) throw Error("Expected a guest URL");
// Windows Chrome can discard chrome:// command-line URLs and start on a
// new tab. Enter an explicitly selected internal page via its omnibox.
const internal = /^chrome:\/\//i.test(url);
if (serve && internal)
  throw Error("Enter chrome:// URLs in the guest address bar after opening the local link");

const routes = new Map();
const files = [];
function include(file, path) {
  const stat = lstatSync(file);
  if (!stat.isFile()) throw Error("Expected a regular file " + file);
  routes.set("tests/chrome-inputs/" + files.length, file);
  files.push({path, size:stat.size});
}
include(exe,guestApp + "chrome.exe");
const graphicsFiles=graphics==="disabled" ? [] : ["d3dcompiler_47.dll"];
if (graphics==="swiftshader") graphicsFiles.push("vk_swiftshader.dll","vk_swiftshader_icd.json","vulkan-1.dll");
for (const name of ["chrome_elf.dll","chrome.dll","chrome_wer.dll","icudtl.dat","v8_context_snapshot.bin",
  ...graphicsFiles,
  "resources.pak","chrome_100_percent.pak","chrome_200_percent.pak","Locales/en-US.pak",
  "Locales/ko.pak",version + ".manifest"]) {
  const file = join(app,version,name);
  if (name === "Locales/ko.pak" && lang !== "ko" && !existsSync(file)) continue;
  include(file,guestApp + version + "\\" + name.replaceAll("/","\\"));
}
const fonts = {"tahoma.ttf":"Tahoma", "tahomabd.ttf":"Tahoma Bold", "courier.ttf":"Courier", "symbol.ttf":"Symbol"};
for (const file of Object.keys(fonts))
  include(resolve(import.meta.dirname,"../vendor/wine/fonts",file),"C:\\Windows\\Fonts\\" + file);
const fontsDir = values["fonts-dir"] ?? (serve && process.env.WINDIR && join(process.env.WINDIR,"Fonts"));
if (fontsDir) {
  for (const [file, family] of Object.entries({"segoeui.ttf":"Segoe UI", "segoeuib.ttf":"Segoe UI Bold",
    "malgun.ttf":"Malgun Gothic","malgunbd.ttf":"Malgun Gothic Bold",
    "msgothic.ttc":"MS Gothic & MS UI Gothic & MS PGothic"})) {
    const source = resolve(fontsDir,file);
    if (!existsSync(source)) continue;
    fonts[file] = family;
    include(source, "C:\\Windows\\Fonts\\" + file);
  }
}
const imports=snapshotChromeFolders(values.folder ?? []);
for (const {path,bytes} of imports.files) {
  routes.set("tests/chrome-inputs/" + files.length,bytes);
  files.push({path,size:bytes.length});
}
const trackSizes=[];
if (streamTest) {
  // Keep the synthetic color pattern and test tone in memory. The WebM
  // test drives two independent SourceBuffers on the same media timeline.
  const videoInput=["-f","lavfi","-i","testsrc2=size=640x360:rate=24"];
  const audioInput=["-f","lavfi","-i","sine=frequency=440:sample_rate=48000"];
  const picture=["-vf",streamClockFilter(),"-pix_fmt","yuv420p","-threads","4","-b:v","480k","-g","48"];
  const sound=["-ac","2","-af","volume=0.65","-b:a","96k"];
  function generate(mime,format,args) {
    const data=execFileSync("ffmpeg",["-nostdin","-v","error",...args,"-t","96","-f",format,"pipe:1"],
      {windowsHide:true,maxBuffer:16*1024*1024});
    if (!streamHttp) return {mime,base64:data.toString("base64")};
    const id=trackSizes.length;
    trackSizes.push(data.length);
    routes.set("tests/chrome-stream/"+id,data);
    return {mime,url:"/track/"+id,length:data.length};
  }
  const sources=values["webm-stream"] ? [
    generate('video/webm; codecs="vp9"',"webm",[...videoInput,"-c:v","libvpx-vp9",...picture,
      "-deadline","realtime","-cpu-used","6","-row-mt","1","-cluster_time_limit","2000"]),
    generate('audio/webm; codecs="opus"',"webm",[...audioInput,"-c:a","libopus",...sound,
      "-cluster_time_limit","2000"]),
  ] : [
    generate('video/mp4; codecs="avc1.4d401f,mp4a.40.2"',"mp4",[...videoInput,...audioInput,
      "-c:v","libx264",...picture,"-profile:v","main","-level","3.1","-preset","veryfast",
      "-maxrate","480k","-bufsize","960k","-sc_threshold","0","-bf","0",
      "-movflags","+frag_keyframe+empty_moov+default_base_moof","-c:a","aac",...sound]),
  ];
  const html=Buffer.from(readFileSync(values.html,"utf8").replace("STREAM_SOURCES",JSON.stringify(sources)));
  if (streamHttp) routes.set("tests/chrome-stream/player",html);
  else {
    routes.set("tests/chrome-inputs/"+files.length,html);
    files.push({path:"C:\\Test\\page.html",size:html.length});
  }
} else if (values.html) include(resolve(values.html),"C:\\Test\\page.html");
if (values.pdf) include(resolve(values.pdf),"C:\\Test\\document.pdf");
if (lang==="ko" && !fonts["malgun.ttf"]) throw Error("Use --fonts-dir with malgun.ttf for --lang ko");
const chromeRuntime="build/windows-chrome-runtime";
const runtime=values.runtime!==undefined || serve ? windowsTestRuntime(values) :
  resolve(existsSync(join(chromeRuntime,page)) ? chromeRuntime : "build/windows-tests");
if (!existsSync(join(runtime,page))) throw Error("Build the test runtime with node lib/build.js --with-tests " + runtime);
routes.set(page,join(runtime,page));
for (const dir of ["assets","assets/d3d11","assets/directwrite","demo"]) {
  for (const entry of readdirSync(join(runtime,dir),{withFileTypes:true})) {
    if (entry.isFile() && (dir !== "demo" || /\.(js|css|woff2)$/.test(entry.name)))
      routes.set(dir + "/" + entry.name,join(runtime,dir,entry.name));
  }
}
const sites = publicWeb && values.duckduckgo ? [] : await resolveSites(values.site,values["allow-host"]);
const [site] = sites;
const youtubeMedia = !!values["youtube-media"];
if (youtubeMedia && !site) throw Error("--youtube-media requires --site https://www.youtube.com/...");
const transport = (publicWeb || site) && siteTransport(sites,undefined,{youtubeMedia,publicWeb});
const manifest = Buffer.from(JSON.stringify({version,files,fonts,url:internal ? home : url,lang,interactive,desktop:serve,publicWeb,
  icons:serve ? await windowsShellIcons() : undefined, directories:imports.directories, tier2:values.tier2, tier3:values.tier3,
  graphics,streamTracks:streamHttp ? trackSizes.length : undefined,
  sites:sites.map(s => s.hostname),webgl:!!(values.webgl || values.shader),offlineApp,youtubeMedia,shadertoy}));
const prefix = "/" + randomUUID() + "/";
const server = createServer((req,res) => {
  if (!req.url.startsWith(prefix) ||
      req.headers.host !== "127.0.0.1:" + server.address().port)
    return res.writeHead(404).end();
  const path = req.url.slice(prefix.length);
  if (transport && path.startsWith("tests/peer/") &&
      req.headers.origin === "http://" + req.headers.host && req.headers["sec-fetch-site"] === "same-origin")
    return transport.handle(req,res,path);
  if (req.method !== "GET") return res.writeHead(404).end();
  const file = routes.get(path);
  const index = path === "tests/chrome-inputs";
  if (!file && !index) return res.writeHead(404).end();
  const type = {".js":"text/javascript", ".css":"text/css", ".html":"text/html", ".wasm":"application/wasm"};
  const range = pulmuAssetRange(req,res,file);
  res.writeHead(range ? 206 : 200, {
    "Cross-Origin-Opener-Policy":"same-origin", "Cross-Origin-Embedder-Policy":"require-corp",
    "Cross-Origin-Resource-Policy":"same-origin", "Referrer-Policy":"no-referrer", "Cache-Control":"no-store",
    "Content-Type":index ? "application/json" : type[extname(path)] ?? "application/octet-stream",
    "X-Content-Type-Options":"nosniff",
  });
  if (index) return res.end(manifest);
  if (Buffer.isBuffer(file)) return res.end(file);
  const stream = createReadStream(file,range);
  stream.on("error", () => res.destroy());
  res.on("close", () => stream.destroy());
  stream.pipe(res);
});

// Use a private pipe rather than exposing a debugging port. Only the outer
// browser is instrumented. All input to Windows is sent to the visible canvas.
function devtools(child) {
  const pending = new Map();
  const players = new Map();
  let seq = 0, buffer = "", closed = false;
  function stop() {
    closed = true;
    for (const request of [...pending.values()]) request(undefined,Error("Host Chrome closed"));
  }
  child.on("exit",stop).on("error",stop);
  const input = child.stdio[3], output = child.stdio[4];
  input.on("error",stop);
  output.on("error",stop);
  output.setEncoding("utf8");
  output.on("data",chunk => {
    buffer += chunk;
    let end;
    while ((end = buffer.indexOf("\0")) >= 0) {
      const message = JSON.parse(buffer.slice(0,end));
      buffer = buffer.slice(end+1);
      // The host WebCodecs objects live in Execute's server Worker. Keep
      // only the codec backend properties for the bundled offline test.
      if (values.webcodecs && message.method==="Target.attachedToTarget" && message.params.targetInfo.type==="worker") {
        send("Media.enable",{},message.params.sessionId).catch(()=>{});
      }
      if (values.webcodecs && message.method==="Media.playerPropertiesChanged") {
        const {playerId,properties}=message.params;
        const record=players.get(playerId) ?? {};
        for (const {name,value} of properties) {
          if (name==="kVideoEncoderName") record.encoder=value;
          if (name==="kVideoDecoderName") record.decoder=value;
          if (name==="kIsPlatformVideoEncoder") record.platformEncoder=value==="true";
          if (name==="kIsPlatformVideoDecoder") record.platformDecoder=value==="true";
        }
        if (Object.keys(record).length) players.set(playerId,record);
      }
      pending.get(message.id)?.(message.result, message.error);
    }
  });
  const send = (method,params = {},sessionId) => new Promise((resolve,reject) => {
    if (closed) return reject(Error("Host Chrome closed"));
    const id = ++seq;
    const timer = setTimeout(() => { pending.delete(id); reject(Error("Timed out on " + method)); },15000);
    pending.set(id,(result,error) => {
      clearTimeout(timer);
      pending.delete(id);
      if (error) reject(Error(error.message));
      else resolve(result);
    });
    input.write(JSON.stringify({id,method,params,sessionId}) + "\0");
  });
  send.accelerators=()=>[...players.values()];
  return send;
}

// Observe the bytes delivered to the software synth on the muted host page.
// The synth lives in its own frame and is instantiated on the first note.
function monitorMidi() {
  const messages=window.chromeProbe.midi=[];
  const observer=new MutationObserver(() => {
    for (const frame of document.querySelectorAll("iframe")) {
      const script=frame.contentDocument?.querySelector('script[src$="/webaudio-tinysynth.min.js"]');
      if (!script) continue;
      observer.disconnect();
      script.addEventListener("load",()=>{
        const scope=frame.contentWindow;
        scope.WebAudioTinySynth=new Proxy(scope.WebAudioTinySynth,{
          construct(target,args) {
            const synth=Reflect.construct(target,args);
            const send=synth.send;
            synth.send=function(data,...rest) {
              const result=send.call(this,data,...rest);
              if (messages.length<64) messages.push(data[0] | data[1]<<8 | data[2]<<16);
              return result;
            };
            return synth;
          },
        });
      },{capture:true,once:true});
      return;
    }
  });
  observer.observe(document.body,{childList:true});
}

// DirectComposition draws into a separate child HWND. Sample the visible
// canvas tree in sibling order, clipping nested children to their parent.
function windowPixels(root,left=0,top=0,w=root.width,h=root.height) {
  const {width,height}=root, bounds=root.getBoundingClientRect();
  const ctx=new OffscreenCanvas(w,h).getContext("2d");
  ctx.translate(-left,-top);
  ctx.drawImage(root,0,0);
  if (bounds.width && bounds.height) {
    ctx.scale(width/bounds.width,height/bounds.height);
    drawChildren(root);
  }
  return ctx.getImageData(0,0,w,h).data;
  function drawChildren(parent) {
    for (const child of parent.parentElement.querySelectorAll(
      ":scope > .execute-child-clip > .execute-child:not([hidden]) > canvas")) {
      const box=child.getBoundingClientRect();
      if (!box.width || !box.height || !child.width || !child.height) continue;
      const x=box.left-bounds.left,y=box.top-bounds.top;
      ctx.save();
      ctx.globalAlpha*=Number(getComputedStyle(child.parentElement).opacity);
      ctx.beginPath();
      ctx.rect(x,y,box.width,box.height);
      ctx.clip();
      ctx.drawImage(child,x,y,box.width,box.height);
      drawChildren(child);
      ctx.restore();
    }
  }
}

// Runs on the host page. Locate the test button from the guest framebuffer,
// never from a host DOM mirror of the page that Windows Chrome rendered.
function sample(video,shader,readTrack,readHeadings,readFrame,readSearch,readPlayButton,readError,webcodecs,windowPixels) {
  if (!window.chromeProbe) return;
  // Chrome's renderer has a child HWND covering the page. It belongs to
  // its browser frame and stays present after a popup has been dismissed.
  const topLevel = [...document.querySelectorAll("main .execute-window > canvas")];
  const candidates = topLevel.filter(c =>
    c.getBoundingClientRect().width >= 600 && c.getBoundingClientRect().height >= 380);
  const frames=candidates.filter(c=>c.closest("[data-browser-window]"));
  const canvas = frames.includes(document.activeElement) ? document.activeElement :
    candidates.sort((a,b) => b.width*b.height-a.width*a.height)[0];
  const state = {...window.chromeProbe};
  state.windows=frames.map(c=>c.getAttribute("aria-label"));
  state.switcher=[...document.querySelectorAll("#windows:not([hidden]) button:not([hidden])")].map(button=>{
    const r=button.getBoundingClientRect();
    return {title:button.textContent,x:r.x+r.width/2,y:r.y+r.height/2,minimized:button.hasAttribute("data-minimized")};
  });
  const button = document.querySelector("output button")?.getBoundingClientRect();
  if (button?.width) state.reopen = {x:button.x+button.width/2,y:button.y+button.height/2};
  if (!canvas) return state;
  const dialog=document.querySelector("dialog[data-guest-picker][open]");
  if (dialog) {
    const center=selector=>{
      const r=dialog.querySelector(selector)?.getBoundingClientRect();
      if (r?.width) return {x:r.x+r.width/2,y:r.y+r.height/2};
    };
    state.picker={
      mode:dialog.dataset.guestPicker,filename:dialog.querySelector("[data-filename]")?.value,
      selected:dialog.querySelector('[data-entry][aria-pressed="true"]')?.dataset.entry,
      choose:center("[data-choose]:enabled"),pdf:center('[data-entry="Execute ready.pdf"]'),
      mhtml:center('[data-entry="Execute ready.mhtml"]'),
      text:center('[data-entry="execute.txt"]'),
    };
  }
  state.focused=document.activeElement===canvas;
  const {width,height} = canvas;
  const rect = canvas.getBoundingClientRect();
  state.title = canvas.getAttribute("aria-label");
  state.rect = {x:rect.x, y:rect.y, width:rect.width, height:rect.height};
  state.popups = [];
  for (const popup of topLevel) {
    if (popup===canvas || !popup.width || !popup.height) continue;
    const r=popup.getBoundingClientRect();
    if (r.width<=110 || r.height<=50) continue;
    // A popup window can be shown before its first paint. Check that it
    // contains both opaque content and a real translucent shadow.
    const rgba=windowPixels(popup);
    let solid=0, shadow=0;
    for (let i=3;i<rgba.length;i+=4) {
      if (rgba[i]===255) solid++;
      else if (rgba[i]>0) shadow++;
    }
    state.popups.push({width:r.width,height:r.height,solid,shadow});
    if (state.midi && state.title?.startsWith("MIDI access pending") &&
        r.width===334 && r.height>140 && r.height<220) {
      // Locate the two blue actions at the bottom of the guest permission
      // prompt. The left one is Allow in both supported languages.
      const groups=[];
      for (let x=0;x<popup.width;x++) {
        let blue=0;
        for (let y=popup.height-58;y<popup.height-31;y++) {
          const i=4*(y*popup.width+x);
          if (rgba[i]===211 && rgba[i+1]===227 && rgba[i+2]===253) blue++;
        }
        if (blue<7) continue;
        const last=groups.at(-1);
        if (last && x-last.end<=3) last.end=x;
        else groups.push({start:x,end:x});
      }
      if (groups.length===2 && groups.every(g=>g.end-g.start>45)) {
        state.midiAllow={x:r.x+(groups[0].start+groups[0].end)/2,y:r.bottom-44};
      }
    }
  }
  const pixels = windowPixels(canvas);
  let x0=width,y0=height,x1=0,y1=0, teal=0,blue=0, ink=0,white=0;
  let right=0,top=height,bottom=0;
  let downloadX=0,downloadY=0,cyan=0;
  let uploadX=0,uploadY=0,periwinkle=0;
  let printX=0,printY=0,printBlue=0,paperGray=0,orange=0,sky=0,pdfToolbar=0;
  let edges=0, highlight=0;
  let linkHover=0;
  // Also inspect the final composited window. readPixels alone can pass
  // while the window is still blank or an older frame is being displayed.
  const shapes=state.webgl && !shader ? [0,0,0,0] : undefined;
  const colors=webcodecs ? [0,0,0,0] : undefined;
  const bands = Array(12).fill(0);
  // The vertical scroll thumb is gray on web pages and blue-gray in PDFium.
  // Ignore the two arrow buttons and wait for movement, not just a repaint.
  for (let y=99,run=0;y<height-15;y++) {
    const i=4*(y*width+width-8);
    const v=pixels[i];
    const gray=v>=82 && v<=198 && pixels[i+1]===v && pixels[i+2]===v;
    const pdfGray=v===154 && pixels[i+1]===160 && pixels[i+2]===166;
    run = gray || pdfGray ? run+1 : 0;
    if (run===9) { state.thumb=y-run+1; break; }
  }
  for (let y=100;y<height;y+=3) for (let x=0;x<width;x+=3) {
    const i = 4*(y*width+x);
    const rgb = (pixels[i]<<16) | (pixels[i+1]<<8) | pixels[i+2];
    if (y>115 && x>12 && x<width-22) {
      if (Math.abs(pixels[i+1]-pixels[i-11])>45) edges++;
      bands[Math.floor(y*bands.length/height)] += pixels[i+1];
      if (colors) {
        const r=pixels[i],g=pixels[i+1],b=pixels[i+2];
        if (r>220 && g>95 && g<170 && b<95) colors[0]++;
        if (r<70 && g>150 && b>155) colors[1]++;
        if (r>100 && r<190 && g>55 && g<145 && b>195) colors[2]++;
        if (r>125 && r<215 && g>205 && b<140) colors[3]++;
      }
      if (shapes) {
        if (x<width/2 && pixels[i+2]===204 && pixels[i+1]>=95 && pixels[i+1]<=210 && pixels[i]>=70) shapes[0]++;
        if (x>width/2 && rgb===0x62e2c5) shapes[1]++;
        if (x>width/2 && rgb===0x5b64e1) shapes[2]++;
        if (x>width/2 && rgb===0xff865b) shapes[3]++;
      }
    }
    if (y>120 && y<340 && x>150 && x<650) {
      if (rgb===0xffffff) white++;
      else if (pixels[i]<128 && pixels[i+1]<128 && pixels[i+2]<128) ink++;
    }
    if (rgb === 0x324abb) blue++;
    if (rgb===0x0b57d0 && y>height*0.8 && x>width*0.6) {
      printX+=x; printY+=y; printBlue++;
    }
    if (rgb===0xdadce0) paperGray++;
    if (rgb===0x3c3c3c && y<150) pdfToolbar++;
    if (rgb===0xff7c51) orange++;
    if (rgb===0xb4d8fa) sky++;
    if (rgb === 0xff9632) highlight++;
    if (rgb === 0xb6e8d5) linkHover++;
    if (rgb === 0xcbe6e6) { downloadX+=x; downloadY+=y; cyan++; }
    if (rgb === 0xdce7fb) { uploadX+=x; uploadY+=y; periwinkle++; }
    if (rgb === 0xe1e9df) {
      right=Math.max(right,x); top=Math.min(top,y); bottom=Math.max(bottom,y);
    }
    if (rgb !== 0x075d55) continue;
    teal++;
    x0=Math.min(x,x0); x1=Math.max(x,x1); y0=Math.min(y,y0); y1=Math.max(y,y1);
  }
  if (teal>160) state.button = {x:rect.x+(x0+x1)*rect.width/(2*width), y:rect.y+(y0+y1)*rect.height/(2*height)};
  if (cyan>100) state.download = {x:rect.x+downloadX*rect.width/(cyan*width),y:rect.y+downloadY*rect.height/(cyan*height)};
  if (periwinkle>100) state.upload = {x:rect.x+uploadX*rect.width/(periwinkle*width),y:rect.y+uploadY*rect.height/(periwinkle*height)};
  if (right>150) state.link = {x:rect.x+(right-62)*rect.width/width,y:rect.y+(top+bottom)*rect.height/(2*height)};
  if (state.link && linkHover>50) state.linkHovered=true;
  state.clicked = blue>160;
  // The PDF viewer creates its toolbar before it paints the document.
  // Require the orange cursor and blue mountains from the original SVG.
  state.illustration=orange>12 && sky>35;
  state.pdfViewer=pdfToolbar>2400;
  if (state.illustration && paperGray>800 && printBlue>100)
    state.printButton={x:rect.x+printX*rect.width/(printBlue*width),y:rect.y+printY*rect.height/(printBlue*height)};
  state.found = highlight>50;
  state.versionText = white > 8000 && ink > 260;
  state.edges = edges;
  if (readHeadings) state.resultHeadings=readHeadings(pixels,width,height);
  if (readSearch) state.search=readSearch(pixels,width,height,state.resultHeadings);
  if (readFrame) state.streamFrame=readFrame(pixels,width,height);
  if (shader) {
    // Exclude the browser chrome and the changing frame counter.
    const frame=[];
    for (let y=215;y<561;y+=12) for (let x=178;x<852;x+=12)
      frame.push(pixels[4*(y*width+x)]);
    state.shaderFrame=frame;
  }
  if (video) {
    // Sample only the middle of the player, excluding its controls,
    // watermark, title, sidebar and the browser's progress indicator.
    const frame=[];
    for (let y=217;y<453;y+=12) for (let x=136;x<550;x+=12)
      frame.push(pixels[4*(y*width+x)+1]);
    state.player=frame;
    if (readError(pixels,width,height)) state.playerError=true;
    const play=readPlayButton(pixels,width,height);
    if (play) state.play={x:rect.x+play.x,y:rect.y+play.y,hovered:play.hovered};
    Object.assign(state,readTrack(pixels,width,height));
  }
  // Opening DevTools paints a prompt before a page execution context
  // exists. Locate the selected panel's blue underline, then check for
  // dark lettering in the context selector below it (initially disabled).
  if (state.button && state.button.x < rect.x+width*0.4) {
    for (let y=110;y<Math.min(height-30,300) && !state.consoleReady;y++) {
      for (let x=width>>1,run=0;x<width-50;x++) {
        const i=4*(width*y+x);
        run=pixels[i]===11 && pixels[i+1]===87 && pixels[i+2]===208 ? run+1 : 0;
        if (run!==42) continue;
        let ink=0;
        for(let dy=8;dy<22;dy++) for(let dx=-76;dx<-52;dx++) {
          const k=4*((y+dy)*width+x+dx);
          if (pixels[k]<125 && pixels[k+1]<125 && pixels[k+2]<125) ink++;
        }
        if (ink>18) { state.consoleReady=true; break; }
      }
    }
  }
  state.bands = bands;
  if (shapes) state.webglPixels=shapes;
  if (colors) state.webcodecsPixels=colors;
  return state;
}

async function drive(cdp,entry) {
  const start = Date.now();
  let targetId;
  if (interactive) {
    // Attach only to this launcher's own app window. Do not open another
    // browser window or a TCP debugging port.
    while (!targetId && Date.now()-start<30000) {
      const {targetInfos} = await cdp("Target.getTargets");
      targetId = targetInfos.find(t => t.type==="page" && t.url===entry)?.targetId;
      if (!targetId) await sleep(200);
    }
    if (!targetId) throw Error("Cannot find the Execute window");
  } else ({targetId} = await cdp("Target.createTarget",{url:"about:blank"}));
  const {sessionId} = await cdp("Target.attachToTarget",{targetId,flatten:true});
  const call = (method,params) => cdp(method,params,sessionId);
  const checkpoints = [];
  async function savePulmuTrace() {
    if (!values["trace-pulmu"] || interactive) return;
    const {result,exceptionDetails} = await call("Runtime.evaluate",{
      expression:"window.pulmuSnapshot?.() ?? ({stats:window.pulmuStats(),entries:window.pulmuFunctions(),threads:window.pulmuThreads?.()})",
      returnByValue:true,
    });
    if (exceptionDetails) throw Error(exceptionDetails.exception?.description ?? "Missing Pulmu diagnostics");
    const {entries} = result.value;
    writeFileSync(join(out,"pulmu.json"),JSON.stringify(result.value)+"\n");
    await writePulmuTraining(runtime,join(out,"aot-profile.json"),entries);
  }
  const missedPictures=[];
  let state;
  async function capture(name) {
    if (interactive) return;
    const {data} = await call("Page.captureScreenshot",{format:"png"});
    writeFileSync(join(out,name+".png"),Buffer.from(data,"base64"));
  }
  const sampleExpression="("+sample.toString()+")("+!!video+","+!!values.shader+","+
    (video ? playbackTrack.toString() : "null")+","+
    (duck ? resultHeadings.toString() : "null")+","+
    (streamTest ? streamFrame.toString() : "null")+","+
    (searchVideo || wiki ? browserSearch.toString() : "null")+","+
    (video ? playbackButton.toString() : "null")+","+
    (video ? playbackError.toString() : "null")+","+!!values.webcodecs+","+windowPixels.toString()+")";
  async function readState() {
    const snapshot = await call("Runtime.evaluate",{expression:sampleExpression,returnByValue:true});
    if (snapshot.exceptionDetails) throw Error(snapshot.exceptionDetails.exception?.description);
    state = snapshot.result.value;
    if (state?.failure || state?.errors.length)
      throw Error(state.failure || state.errors.join("\n"));
    if (state?.exit != null && state.exit !== 0) throw Error("Guest exited with " + state.exit);
    return state;
  }
  async function observeAudio() {
    const monitor=await call("Runtime.evaluate",{expression:"("+monitorTone.toString()+")("+start+")"});
    if (monitor.exceptionDetails) throw Error("Could not observe the muted audio stream");
  }
  async function verifyDownload() {
    const result=await call("Runtime.evaluate",{expression:"verifyDownload()",awaitPromise:true,returnByValue:true});
    if (result.result.value!==true) throw Error("Downloaded text does not match the HTTP response");
    console.log("Verified execute.txt (" + state.downloadSize + " bytes)");
  }
  async function verifyBookmark() {
    const result=await call("Runtime.evaluate",{expression:"verifyBookmark()",awaitPromise:true,returnByValue:true});
    if (result.result.value!==true) throw Error("Missing the offline page URL in the guest bookmarks");
    console.log("Verified bookmark for " + home);
  }
  async function saveAs(kind) {
    const expected="Execute ready."+kind;
    await until("01-save-"+kind,s => s.picker?.mode==="save" &&
      s.picker.filename===expected && s.picker.choose);
    await click(state.picker.choose.x,state.picker.choose.y);
    const size=s => kind==="pdf" ? s.printSize : kind==="mhtml" ? s.archiveSize : s.pageSize;
    await until("01-saved-"+kind,s => !s.picker && s.focused && s.button && size(s)>1024);
    const result=await call("Runtime.evaluate",{
      expression:"verifySaved("+JSON.stringify(kind)+")",awaitPromise:true,returnByValue:true,
    });
    if (result.result.value!==true) throw Error("Invalid saved file "+expected);
    console.log("Verified "+expected+" ("+size(state)+" bytes)");
  }
  async function openSaved(kind) {
    await control("o");
    await until("01-open-"+kind,s => s.picker?.mode==="open" && s.picker[kind]);
    const entry=state.picker[kind];
    await click(entry.x,entry.y);
    await until("01-selected-"+kind,s => s.picker?.selected==="Execute ready."+kind && s.picker.choose);
    await click(state.picker.choose.x,state.picker.choose.y);
  }
  const failedPlayback=watchPlaybackError();
  async function until(name,accept,exiting=false,pending) {
    let seen;
    let reportAfter=Date.now()+60000;
    while ((Date.now()-start)/1000 < timeout) {
      await sleep(name==="01-idle" ? 1000 : 300);
      if (!await readState()) continue;
      if (state.exit != null && !exiting) throw Error("Guest exited early");
      if (state.title && seen !== state.title) { seen=state.title; console.log("  " + seen); }
      if (!custom && state.title?.startsWith("Fetch failed")) throw Error(state.title + " " + state.requests.join(", "));
      if (values.audio && state.title?.startsWith("Audio failed")) throw Error(state.title);
      if (values.midi && state.title?.startsWith("MIDI failed")) throw Error(state.title);
      if (values.webgl && state.title?.startsWith("WebGL failed")) throw Error(state.title);
      if (values.webcodecs && state.title?.startsWith("WebCodecs failed")) throw Error(state.title);
      if (values.shader && state.title?.startsWith("Shader failed")) throw Error(state.title);
      if (offlineApp && state.title?.startsWith("Memo failed")) throw Error(state.title);
      if (values.upload && state.title?.startsWith("File check failed")) throw Error(state.title);
      if (streamTest && state.title?.startsWith("Stream failed")) throw Error(state.title);
      if (video && !exiting && state.title?.startsWith(values["expect-title"])) {
        if (failedPlayback(state,Date.now())) throw Error("YouTube displayed a playback error during "+name);
        if (state.playerError) continue;
      }
      // A search result can autoplay. Don't wait for, or count, a
      // recommended video if we missed the end of the selected clip.
      if (shortVideo && !exiting && (state.pcm?.nonzero>=20*48000 ||
          (name.startsWith("02-") && state.title?.includes(" - YouTube") &&
           !state.title.startsWith(values["expect-title"]))))
        throw Error("The player advanced past the selected video");
      if (!accept(state)) {
        if ((publicTest || shadertoy) && !exiting && Date.now()>=reportAfter) {
          // Don't wait for a 15-minute timeout to see which guest pixels
          // and audio samples are missing. Keep one image per pending step.
          const {pcm,play,progress,thumb,edges}=state;
          const audio=pcm?.rate ? (pcm.nonzero/pcm.rate).toFixed(2)+" s" : undefined;
          const received=transport.stats.reduce((sum,t)=>sum+t.received,0);
          console.log("Waiting for "+name+" at "+(Date.now()-start)+" ms",
            JSON.stringify({received,edges,thumb,play,progress,audio,search:state.search,resultHeadings:state.resultHeadings,
              media:video ? transport.mediaSnapshot() : undefined}));
          await capture(name+"-waiting");
          reportAfter=Date.now()+60000;
        }
        if (pending) await pending(state);
        continue;
      }
      const moving=(video && (name.startsWith("01-") || name.startsWith("02-"))) ||
        values.shader || name.startsWith("01-stream-");
      if (!moving) await sleep(500);
      if ((custom && !exiting && name!=="00-start" && !moving) || name==="08-version" || name==="07-tab" ||
          name.endsWith("-scroll") || name==="01-again") {
        // A new title or a moved scrollbar may appear before the compositor
        // paints all the tiles. Wait for successive frames to agree.
        const first=Date.now();
        let quiet=0;
        // A stable heading can precede the fonts and images. Give secondary
        // hosts a chance to connect, then wait for a pause in TCP traffic.
        // A streaming page or an unused --allow-host must still finish.
        const online=name==="01-site" || name==="02-article";
        const minimum=online ? (sites.length>1 ? 12000 : 3000) : 1500;
        const limit=online ? (sites.length>1 ? 40000 : 15000) : minimum+5000;
        let received=0,changed=first;
        while (Date.now()-first<limit && Date.now()-start<timeout*1000) {
          const elapsed=Date.now()-first;
          if (online) {
            const total=transport.stats.reduce((sum,s)=>sum+s.received,0);
            if (total!==received) { changed=Date.now(); received=total; }
          }
          if (elapsed>=minimum && quiet>=3 && (!online ||
              (Date.now()-changed>=3500 && (elapsed>=30000 || transport.stats.every(s=>s.received))))) break;
          const previous=state.bands, previousThumb=state.thumb;
          await sleep(450);
          if (!await readState() || !state.bands || !accept(state)) break;
          quiet = previousThumb===state.thumb && previous.every((v,i) => Math.abs(state.bands[i]-v)<250) ? quiet+1 : 0;
        }
        if (!state || !accept(state)) continue;
      }
      await capture(name);
      const ms = Date.now()-start;
      const {title,rect,popups,thumb,session,processes,reusedPids,active,exit,requests,pcm,downloadSize,found} = state;
      const {printSize,pageSize,archiveSize,illustration}=state;
      checkpoints.push({name,ms,title,rect,popups,thumb,session,processes,reusedPids,active,exit,requests,edges:state.edges,
        printSize,pageSize,archiveSize,illustration,pcm,midi:state.midi,webglPixels:state.webglPixels,
        webcodecsPixels:state.webcodecsPixels,downloadSize,found,
        windows:state.windows,switcher:state.switcher,focused:state.focused,search:state.search,resultHeadings:state.resultHeadings,
        media:video ? transport.mediaSnapshot() : undefined});
      console.log(name + " at " + ms + " ms");
      return;
    }
    throw Error("Timed out waiting for " + name + " " + JSON.stringify(state));
  }
  async function scroll(name,accept,deltaY) {
    const {rect,bands,thumb} = await readState();
    if (thumb == null) throw Error("No scroll bar on the guest page");
    const x=rect.x+rect.width/2, y=rect.y+rect.height/2;
    // On a newly loaded page, allow the guest to process the mouse move
    // before sending the wheel event. Retry only if the thumb stays put.
    for (let attempt=0;attempt<3;attempt++) {
      await call("Input.dispatchMouseEvent",{type:"mouseMoved",x:x+attempt,y});
      await sleep(180);
      await call("Input.dispatchMouseEvent",{type:"mouseWheel",x:x+attempt,y,deltaX:0,deltaY});
      const deadline=Date.now()+3200;
      while (Date.now()<deadline) {
        await sleep(350);
        if ((await readState())?.thumb>thumb+1) break;
      }
      if (state?.thumb>thumb+1) break;
    }
    await until(name,s => accept(s) && s.thumb > thumb + 1 &&
      s.bands.filter((v,i) => Math.abs(v-bands[i]) > 2000).length >= 4);
  }
  async function click(x,y,button="left",modifiers=0) {
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",x,y});
    await sleep(150);
    for (const type of ["mousePressed","mouseReleased"]) {
      await call("Input.dispatchMouseEvent",{type,x,y,button,modifiers,buttons:type==="mousePressed"?{left:1,right:2,middle:4}[button]:0,clickCount:1});
      await sleep(120);
    }
  }
  async function key(type,key,code,windowsVirtualKeyCode,modifiers=0) {
    await call("Input.dispatchKeyEvent",{type,key,code,windowsVirtualKeyCode,modifiers});
  }
  async function press(...args) {
    await key("rawKeyDown",...args);
    await key("keyUp",...args);
    await sleep(130);
  }
  async function typeText(text) {
    for (const letter of text) {
      const upper = letter.toUpperCase();
      if (letter===":") {
        await key("rawKeyDown","Shift","ShiftLeft",16,8);
        await press(":","Semicolon",186,8);
        await key("keyUp","Shift","ShiftLeft",16);
      } else if (letter===" ") await press(" ","Space",32);
      else if (letter==="/") await press("/","Slash",191);
      else if (letter===".") await press(".","Period",190);
      else if (letter==="=") await press("=","Equal",187);
      else if (letter==="-") await press("-","Minus",189);
      else if (/^[0-9]$/.test(letter)) await press(letter,"Digit"+letter,letter.charCodeAt(0));
      else await press(letter,"Key"+upper,upper.charCodeAt(0));
    }
  }
  async function control(letter) {
    const upper=letter.toUpperCase();
    await key("rawKeyDown","Control","ControlLeft",17,2);
    await press(letter,"Key"+upper,upper.charCodeAt(0),2);
    await key("keyUp","Control","ControlLeft",17);
  }
  async function navigate(address) {
    await control("l");
    await sleep(600);
    if (/^[a-z:/]+$/.test(address)) await typeText(address);
    else await call("Input.insertText",{text:address});
    await press("Enter","Enter",13);
  }
  if (!interactive) mkdirSync(out,{recursive:true});
  try {
    if (values.webcodecs && !interactive)
      await call("Target.setAutoAttach",{autoAttach:true,waitForDebuggerOnStart:false,flatten:true});
    if (!interactive) await call("Page.navigate",{url:entry});
    const closed = s => s.exit===0 && s.active===0 && s.reopen;
    const ready = s => s.title?.startsWith("Execute ready") && s.button && s.link &&
      s.requests.includes("/") && s.requests.includes("/status") && s.requests.includes("/graphic.svg");
    if (internal) {
      await until("00-start",ready);
      await navigate(url);
      if (interactive) {
        await cdp("Target.detachFromTarget",{sessionId});
        return;
      }
    }
    if (custom) {
      if (values.midi) {
        await until("00-ready",s=>s.title?.startsWith("MIDI ready") && s.button);
        const monitor=await call("Runtime.evaluate",{expression:"("+monitorMidi.toString()+")()"});
        if (monitor.exceptionDetails) throw Error("Could not observe the MIDI synthesizer");
        await click(state.button.x,state.button.y);
        await until("01-permission",s=>s.midiAllow);
        await click(state.midiAllow.x,state.midiAllow.y);
      }
      if (values.audio || streamTest) {
        await until("00-audio",s => s.title?.startsWith(streamTest ? "Stream ready" : "Audio ready") && s.button);
        await observeAudio();
        if (streamTest) {
          const monitor=await call("Runtime.evaluate",{
            expression:"("+monitorStream.toString()+")("+streamFrame.toString()+","+windowPixels.toString()+")",
          });
          if (monitor.exceptionDetails) throw Error(monitor.exceptionDetails.exception?.description);
        }
        await click(state.button.x,state.button.y);
        if (streamTest) {
          for (const seconds of [10,60,90]) {
            let timing;
            await until("01-stream-"+seconds,s=>{
              if (s.title?.startsWith("Stream complete"))
                throw Error("Guest video ended before the "+seconds+" second check");
              timing=streamTiming(s.streamFrame,s.pcm,seconds);
              return timing && s.title?.startsWith("Stream playing ") &&
                Number(s.title.split(" ")[2])>=seconds;
            });
            checkpoints.at(-1).stream=timing;
            console.log("  Visible frame "+timing.frame+" at "+timing.pictureSeconds.toFixed(2)+
              " s, guest tone "+timing.audioSeconds.toFixed(2)+" s");
          }
        }
      }
      if (searchVideo) {
        const query="jawed zoo";
        const pageReady=s=>s.focused && !s.popups?.length && !s.picker &&
          s.requests.includes("TCP www.youtube.com:443");
        await until("00-home",s=>pageReady(s) && s.title?.startsWith("YouTube - ") &&
          s.search?.ready && s.edges>330);
        await click(state.rect.x+377,state.rect.y+116);
        await until("00-focused",s=>pageReady(s) && s.search?.focused);
        await call("Input.insertText",{text:query});
        await until("00-query",s=>pageReady(s) && s.search?.focused && s.search.typed);
        await press("Enter","Enter",13);
        const results=s=>s.title?.startsWith(query+" - YouTube") && s.thumb!=null &&
          s.edges>1500 && s.requests.includes("TCP i.ytimg.com:443");
        await until("00-results",s=>pageReady(s) && results(s));
        await control("f");
        await until("00-find",s=>results(s) && s.search?.find);
        await typeText(values["expect-title"].toLowerCase());
        await until("00-title",s=>results(s) && s.search?.find && s.search?.match);
        const {x,y}=state.search.match;
        await press("Escape","Escape",27);
        await until("00-result",s=>pageReady(s) && results(s) && !s.search?.match && !s.search?.find);
        // Ctrl+Shift+click opens the matched link in a foreground tab.
        // This user gesture can start the video immediately. Observe the
        // muted guest mixer before leaving the silent results page.
        await observeAudio();
        await key("rawKeyDown","Control","ControlLeft",17,2);
        await key("rawKeyDown","Shift","ShiftLeft",16,10);
        await click(state.rect.x+x,state.rect.y+y,"left",10);
        await key("keyUp","Shift","ShiftLeft",16,2);
        await key("keyUp","Control","ControlLeft",17);
        await call("Input.dispatchMouseEvent",{type:"mouseMoved",x:state.rect.x+8,y:state.rect.y+107});
      }
      const loaded = s => s.title?.startsWith(values["expect-title"]) && s.edges > (site ? 320 : 5) &&
        (!duck || (s.edges>1200 && s.thumb!=null)) &&
        (!video || playerReady(s,transport.mediaSnapshot())) &&
        (!values.webgl || s.webglPixels?.every((n,i)=>n>(i ? 400 : 1800))) &&
        (!values.webcodecs || s.webcodecsPixels?.every(n=>n>500)) &&
        (!site || s.requests.includes("TCP " + site.hostname + ":443"));
      const watching=s=>s.title?.startsWith(values["expect-title"]) && s.title.includes("YouTube") &&
        s.pcm?.rate===48000 && transport.stats.some(t=>t.hostname.endsWith(".googlevideo.com") && t.received>65536);
      const started=s=>searchVideo && s.pcm?.nonzero>0 && watching(s);
      await until(site ? "01-site" : "01-page",s=>started(s) || (loaded(s) && (!values.scroll || s.thumb!=null)));
      if (values.shader) {
        const changed=(a,b)=>a.filter((v,i)=>Math.abs(v-b[i])>25).length;
        async function moving(name,work,switched=false) {
          const first=state.shaderFrame,then=Date.now();
          let moved=0;
          await until(name,s=>{
            if (!s.title?.startsWith("Shader passed "+work) || !loaded(s) || Date.now()-then<1900) return false;
            moved=changed(s.shaderFrame,first);
            return moved>first.length/(switched ? 2 : 25);
          });
          checkpoints.at(-1).motion={moved,samples:first.length};
        }
        await moving("02-motion",1);
        await press("ArrowRight","ArrowRight",39);
        await moving("02-tide",2,true);
        await moving("02-tide-motion",2);
        await press(" ","Space",32);
        let still,since;
        await until("02-paused",s=>{
          if (!s.title?.startsWith("Shader paused 2") || !s.shaderFrame) return false;
          if (!still || changed(s.shaderFrame,still)) {
            still=s.shaderFrame;
            since=Date.now();
          }
          return Date.now()-since>=1500;
        });
        checkpoints.at(-1).stillMs=Date.now()-since;
        await press(" ","Space",32);
        await moving("02-resumed",2);
        await press("ArrowLeft","ArrowLeft",37);
        await moving("02-return",1,true);
      }
      if (duck) {
        const query=wiki || lang==="ko" ? "한글 위키백과" : "Wikipedia";
        await click(state.rect.x+377,state.rect.y+146);
        await sleep(800);
        await call("Input.insertText",{text:query});
        await sleep(2600);
        await press("Enter","Enter",13);
        const results=s=>s.title?.startsWith(query) && s.title.includes("DuckDuckGo") &&
          s.requests.includes("TCP links.duckduckgo.com:443") && s.edges>1500 && s.thumb!=null &&
          s.resultHeadings?.length>=2;
        await until("02-results",results);
        if (wiki) {
          await control("f");
          await until("02-find",s=>results(s) && s.search?.find);
          await typeText("ko.wikipedia.org");
          await until("02-domain",s=>results(s) && s.search?.find && s.search.match);
          const {x,y}=state.search.match;
          await press("Escape","Escape",27);
          await until("02-link",s=>results(s) && !s.search?.find && !s.search?.match &&
            s.focused && !s.popups.length && !s.picker && s.resultHeadings.includes(y-7));
          await click(state.rect.x+x,state.rect.y+y);
          const article=s=>s.title?.includes(" - 위키백과, 우리 모두의 백과사전") &&
            s.requests.includes("TCP ko.wikipedia.org:443") && s.edges>2400 && s.thumb!=null;
          await until("02-article",s=>article(s) && s.search?.article);
          await scroll("02-article-scroll",article,610);
          await click(state.rect.x+23,state.rect.y+63);
          await until("02-back",results);
        }
        await scroll("02-results-scroll",results,515);
      }
      if (video) {
        // The player can paint a poster while Chrome is still busy laying
        // out the rest of the page. Wait for an actual response to pointer
        // input before starting the audio clock. Use only the guest pixels.
        async function hoverPlayer(label,hovered) {
          let {x,y}=state.play;
          const sent=Date.now();
          await call("Input.dispatchMouseEvent",{type:"mouseMoved",x:hovered ? x : state.rect.x+6,y});
          await until("01-player-"+label,s=>started(s) || (loaded(s) && s.play.hovered===hovered),false,async s=>{
            if (!hovered || !loaded(s) || (Math.abs(s.play.x-x)<8 && Math.abs(s.play.y-y)<8)) return;
            // Follow the same control if the sidebar moved it out from
            // under the pointer while the page was still loading.
            ({x,y}=s.play);
            await call("Input.dispatchMouseEvent",{type:"mouseMoved",x,y});
          });
          checkpoints.at(-1).settledAfterMs=Date.now()-sent;
        }
        if (!started(state) && state.play.hovered) await hoverPlayer("out",false);
        if (!started(state)) await hoverPlayer("ready",true);
        let checkPoster;
        if (started(state)) {
          checkpoints.at(-1).playbackStart="result";
        } else {
          if (!searchVideo) await observeAudio();
          const {x,y}=state.play;
          checkpoints.at(-1).playClickMs=Date.now()-start;
          await click(x,y);
          checkpoints.at(-1).playbackStart="button";
          const retry=retryUnplayedVideo(state,Date.now());
          checkPoster=async s=>{
            if (!retry(s,Date.now())) return;
            await capture("01-retry");
            checkpoints.at(-1).playRetryMs=Date.now()-start;
            checkpoints.at(-1).silentFrames=s.pcm.frames;
            console.log("  Unchanged play button without audio, clicking once more");
            await click(x,y);
          };
        }
        // A poster, controls, a moving spinner or an unrelated sound must
        // not pass. Require both fresh stereo output and new picture data.
        // Use the actual sample count so time spent buffering never counts.
        const targets=shortVideo ? [2,7,12] : [4,20,45,70,90];
        for (const [index,seconds] of targets.entries()) {
          const previous=state.player;
          const before=state.pcm?.nonzero ?? 0;
          const next=targets[index+1] ?? (shortVideo ? 18 : Infinity);
          let motion;
          try {
            await until("02-playing-"+seconds,s=>{
              if (!watching(s)) return false;
              motion=playbackMotion(s.player,previous,s.pcm.nonzero,before,seconds,next);
              return !!motion;
            },false,index===0 ? checkPoster : undefined);
            checkpoints.at(-1).motion=motion;
            checkpoints.at(-1).progress=state.progress;
            console.log("  Guest audio "+motion.audioSeconds.toFixed(2)+" s, "+motion.moved+"/"+motion.samples+" samples changed");
          } catch (error) {
            if (!(error instanceof MissingPicture)) throw error;
            // Keep observing later intervals and the end of the clip.
            // Late pictures can never turn a missed interval into a pass.
            const name="02-missed-"+seconds;
            missedPictures.push({name,from:seconds,until:next,ms:Date.now()-start,pcm:state.pcm,
              progress:state.progress,media:transport.mediaSnapshot(),message:error.message});
            console.warn(error.message);
            await capture(name);
          }
          await call("Input.dispatchMouseEvent",{type:"mouseMoved",x:state.rect.x+392+seconds,y:state.rect.y+353});
        }
        if (shortVideo) {
          // Keep the progress bar visible without clicking the player.
          let moved=Date.now(),offset=0,full;
          const fullTrack=s=>watching(s) && s.pcm.nonzero>=18*48000 && s.trackEnd;
          await until("02-ended",s=>fullTrack(s) && s.clockMatch,false,async s=>{
            if (fullTrack(s) && !full) {
              full={ms:Date.now()-start,trackEnd:s.trackEnd,nonzero:s.pcm.nonzero};
              console.log("  The bar filled before the clocks matched at "+full.ms+" ms");
              await capture("02-bar");
            }
            if (!watching(s) || !s.rect || Date.now()-moved<1400) return;
            moved=Date.now();
            offset=8-offset;
            await call("Input.dispatchMouseEvent",{type:"mouseMoved",x:s.rect.x+392+offset,y:s.rect.y+353});
          });
          checkpoints.at(-1).progress=state.progress;
          checkpoints.at(-1).trackEnd=state.trackEnd;
          checkpoints.at(-1).clockMatch=state.clockMatch;
          if (full) checkpoints.at(-1).barBeforeClock=full;
        }
        if (missedPictures.length) throw new MissingPicture(missedPictures.map(p=>p.message).join("\n"));
      }
      if (offlineApp) {
        if (!state.button || !state.requests.includes("/sw.js") || !state.requests.includes("/shell"))
          throw Error("Missing service worker installation or cached document");
        const text=lang==="ko" ? "다시 만난 한글" : "Welcome back";
        await click(state.button.x-165,state.button.y);
        await call("Input.insertText",{text});
        await click(state.button.x,state.button.y);
        await until("01-saved",s=>s.title?.startsWith("Memo saved "+text) && s.button);
        await click(state.rect.x+state.rect.width-23,state.rect.y+19);
        await until("01-close",closed,true);
        const requests=state.requests.length;
        await click(state.reopen.x,state.reopen.y);
        await until("02-offline",s=>s.session===2 && s.title?.startsWith("Memo offline "+text) && s.button && s.edges>120);
        if (state.requests.slice(requests).some(s=>s.startsWith("/")))
          throw Error("The offline launch received a response from the test server");
      }
      if (values.midi) {
        const expected=[60,64,67].flatMap(note=>[0x90 | note<<8 | 52<<16,0x80 | note<<8]);
        console.log("MIDI output",state.midi);
        if (JSON.stringify(state.midi)!==JSON.stringify(expected))
          throw Error("The guest's three notes did not reach the MIDI synthesizer intact");
      }
      if (values.audio) {
        const audio=state.pcm;
        console.log("Stereo PCM",audio);
        if (audio?.rate!==48000 || audio.frames<48000 || audio.nonzero<47400 || audio.nonzero>47600 ||
            audio.channelError>0.0001 || Math.abs(audio.peak-0.08)>0.002 || Math.abs(audio.cycles-440)>1)
          throw Error("The guest's 440 Hz test tone did not reach the Web Audio mixer intact");
      }
      if (streamTest) {
        const data=await call("Runtime.evaluate",{expression:"stopStreamMonitor()",returnByValue:true});
        if (data.exceptionDetails) throw Error(data.exceptionDetails.exception?.description);
        writeFileSync(join(out,"frames.json"),JSON.stringify(data.result.value)+"\n");
        const presentation=streamPresentation(data.result.value);
        checkpoints.at(-1).presentation=presentation;
        console.log("  Guest window",JSON.stringify(presentation));
      }
      if (streamHttp) {
        const ranges=streamRanges(trackSizes,state.requests,checkpoints.find(cp=>cp.name==="01-stream-60").requests);
        checkpoints.at(-1).ranges=ranges;
        console.log("  HTTP ranges",JSON.stringify(ranges));
      }
      if (streamTest && (state.pcm?.rate!==48000 || state.pcm.nonzero<90*48000))
        throw Error("Expected at least 90 seconds of sound from the guest video");
      if (values.scroll) await scroll("02-scroll",loaded,1600);
      await click(state.rect.x+state.rect.width-23,state.rect.y+19);
      await until("03-close",closed,true);
      const accelerators=values.webcodecs ? cdp.accelerators() : undefined;
      await savePulmuTrace();
      writeFileSync(join(out,"result.json"),JSON.stringify({version,checkpoints,accelerators,transfers:transport?.stats},null,2)+"\n");
      if (accelerators) {
        console.log("Host video backends",accelerators);
        const pairs=checkpoints.find(c=>c.name==="01-page").title.split(" + ").length;
        if (accelerators.filter(p=>p.encoder && p.platformEncoder).length<pairs ||
            accelerators.filter(p=>p.decoder && p.platformDecoder).length<pairs ||
            accelerators.some(p=>p.platformEncoder===false || p.platformDecoder===false))
          throw Error("Host Chrome did not confirm platform acceleration for every WebCodecs pair");
      }
      console.log("Loaded " + (site?.hostname ?? url) + " in Windows Chrome " + version);
      return;
    }
    await until("01-home",ready);
    if (idle) {
      const end=Date.now()+idle*1000;
      await until("01-idle",s => Date.now()>=end && ready(s));
    }
    if (values.windows) {
      const before=state.requests.length;
      await key("rawKeyDown","Shift","ShiftLeft",16,8);
      await click(state.link.x,state.link.y,"left",8);
      await key("keyUp","Shift","ShiftLeft",16);
      await until("01-second",s=>s.focused && s.windows.length===2 && s.switcher.length===2 &&
        s.title?.startsWith("Execute page two") && s.thumb!=null && s.button &&
        s.requests.slice(before).includes("/next"));
      await scroll("01-second-scroll",s=>s.title?.startsWith("Execute scrolled "),500);
      const position=state.thumb, scrolled=state.title;
      await click(state.switcher[0].x,state.switcher[0].y);
      await until("01-first",s=>s.windows.length===2 && ready(s) && s.focused);
      await click(state.switcher[1].x,state.switcher[1].y);
      await until("01-again",s=>s.focused && s.windows.length===2 &&
        s.title===scrolled && s.thumb===position);
      await click(state.rect.x+state.rect.width-23,state.rect.y+19);
      await until("01-one",s=>s.windows.length===1 && ready(s) && s.focused && !s.switcher.length);
      // Verify real guest keyboard input, without clicking the remaining window.
      const n=state.requests.length;
      await press("F5","F5",116);
      await until("01-focused",s=>ready(s) && s.requests.slice(n).includes("/status"));
      await click(state.rect.x+state.rect.width-115,state.rect.y+19);
      await until("01-min",s=>!s.windows.length && s.switcher.length===1 && s.switcher[0].minimized);
      await click(state.switcher[0].x,state.switcher[0].y);
      await until("01-unmin",s=>s.windows.length===1 && !s.switcher.length && ready(s) && s.focused);
    }
    if (values.print) {
      await control("p");
      await until("01-preview",s => s.printButton);
      await click(state.printButton.x,state.printButton.y);
      await saveAs("pdf");
      await openSaved("pdf");
      // The PDF metadata can replace the file name in the tab title.
      await until("01-read",s => s.title?.startsWith("Execute ready") && s.pdfViewer && s.illustration && !s.button);
      await click(state.rect.x+23,state.rect.y+62);
      await until("01-return",s => ready(s) && !s.title.startsWith("Execute ready.pdf"));
    }
    if (values["save-page"]) {
      await control("s");
      await saveAs("html");
      await press("Escape","Escape",27);
      await until("01-saved",s => ready(s) && !s.popups.length);
      await control("s");
      await until("01-format",s => s.picker?.mode==="save" && s.picker.filename==="Execute ready.html");
      await press("Tab","Tab",9);
      await press("ArrowUp","ArrowUp",38);
      await saveAs("mhtml");
      await press("Escape","Escape",27);
      await until("01-archived",s => ready(s) && !s.popups.length);
      const before=state.requests.length;
      await openSaved("mhtml");
      // The archived form is disabled. Its illustration must be embedded.
      await until("01-archive",s => !s.picker && s.focused && s.title?.startsWith("Execute ready") &&
        s.illustration && s.link && !s.button);
      if (state.requests.slice(before).includes("/graphic.svg")) throw Error("Archive fetched its image");
      await click(state.rect.x+23,state.rect.y+62);
      await until("01-back",ready);
    }
    const {x,y} = state.button;
    await click(x-145,y);
    await typeText("novax");
    await press("Backspace","Backspace",8);
    let name="nova";
    if (lang==="ko") {
      for (const text of ["ㅎ","한","한ㄱ","한글"]) {
        await call("Input.imeSetComposition",{text,selectionStart:text.length,selectionEnd:text.length});
        await sleep(100);
      }
      await call("Input.insertText",{text:"한글"});
      name+="한글";
    }
    await control("a");
    await control("c");
    await press("Backspace","Backspace",8);
    await sleep(400);
    await control("v");
    await until("01-paste",s => s.title?.startsWith("Execute pasted " + name) && s.button);
    await click(x,y);
    await until("02-input",s => s.title?.startsWith("Hello, " + name + "!") && s.clicked);
    const requests = state.requests.length;
    await press("F5","F5",116);
    const restored = s => ready(s) && s.title.startsWith("Execute ready (" + name + ")");
    await until("03-reload",s => restored(s) && s.requests.slice(requests).includes("/status"));
    await click(state.rect.x+185,state.rect.y+216,"right");
    await until("03-context",s => restored(s) && s.popups.some(p =>
      p.width>200 && p.height>250 && p.solid>20000 && p.shadow>500));
    await press("Escape","Escape",27);
    await until("03-dismiss",s => restored(s) && s.focused && !s.popups.length);
    // Check the guest page is handling input after the menu loop exits.
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",...state.link});
    await until("03-hover",s => restored(s) && s.linkHovered);
    await click(state.link.x,state.link.y);
    await until("04-page",s => s.title?.startsWith("Execute page two") && s.thumb != null &&
      s.requests.includes("/next") && s.requests.slice(s.requests.indexOf("/next")).includes("/status"));
    await scroll("05-scroll",s => s.title?.startsWith("Execute scrolled "),500);
    await click(state.rect.x+23,state.rect.y+62);
    await until("06-back",restored);
    // Wait for the web content to reflow, as well as the window resize.
    const rect = state.rect, originalX = state.button.x;
    await click(rect.x+rect.width-69,rect.y+19);
    await until("06-maximize",s => restored(s) && s.rect.width>rect.width+100 && s.button.x>originalX+40);
    await click(state.rect.x+state.rect.width-69,state.rect.y+19);
    await until("06-restore",s => restored(s) && s.rect.width===rect.width && s.rect.height===rect.height &&
      s.rect.x===rect.x && s.rect.y===rect.y && Math.abs(s.button.x-originalX)<5);
    // Ctrl+T and Ctrl+W are reserved by the host browser. Click the tab strip.
    await click(rect.x+291,rect.y+19);
    await until("07-tab",s => /^(New Tab|새 탭)/.test(s.title) && !s.button && s.edges>230);
    await navigate("chrome://version");
    await until("08-version",s => /^(About Version|버전 정보|버전 소개)/.test(s.title) && s.versionText);
    await click(rect.x+421,rect.y+19,"middle");
    await until("09-return",restored);
    if (values.bookmark) {
      // Closing the bookmark popup destroys its HWND. Ctrl+F must reach
      // the owner immediately, without a click to recover keyboard focus.
      await control("d");
      const bookmarkEditor = p => p.width>300 && p.height>150 && p.solid>35000;
      await until("09-bookmark",s => s.popups.some(bookmarkEditor));
      const editor = state.popups.find(bookmarkEditor);
      await press("Enter","Enter",13);
      // A fresh Chrome profile can replace the editor with a shorter
      // sign-in offer anchored to the same star. Dismiss only the new
      // bubble. Never send Enter to its default sign-in action.
      const offer = s => s.popups.length===1 && s.popups[0].width===editor.width &&
        s.popups[0].height<editor.height-30 && s.popups[0].solid>35000;
      const saved = s => restored(s) && !s.popups.length && !s.found;
      await until("09-saved",s => saved(s) || (restored(s) && offer(s)));
      if (offer(state)) {
        await press("Escape","Escape",27);
        await until("09-sign-in-dismissed",saved);
      }
      await control("f");
      await sleep(900);
      await typeText("server");
      await until("09-search",s => restored(s) && s.found);
      await press("Escape","Escape",27);
      await until("09-search-closed",s => restored(s) && !s.found && !s.popups.length);
    }
    if (values.download) {
      if (!state.download) throw Error("Could not find the download link");
      await click(state.download.x,state.download.y);
      // The file may already exist while the browser is finishing the
      // download. Wait for its completion bubble before sending Escape.
      await until("09-download",s => s.requests.includes("/execute.txt") && s.downloadSize>0 &&
        s.popups.some(p => p.width>220 && p.solid>11000));
      await verifyDownload();
      await press("Escape","Escape",27);
      await until("09-dismiss",s => restored(s) && !s.popups.length);
      if (values.upload) {
        if (!state.upload) throw Error("Missing file input on the test page");
        await click(state.upload.x,state.upload.y);
        await until("09-files",s => s.picker?.mode==="open" && s.picker.text);
        await click(state.picker.text.x,state.picker.text.y);
        await until("09-choose",s => s.picker?.text && s.picker.choose);
        await click(state.picker.choose.x,state.picker.choose.y);
        await until("09-upload",s => s.title?.startsWith("Verified execute.txt ("+s.downloadSize+" bytes)") &&
          s.requests.includes("/check-file") && !s.picker && s.focused);
        await press("F5","F5",116);
        await until("09-refresh",restored);
      }
    }
    if (values.devtools) {
      // Open the guest console via Ctrl+Shift+J. Its dock narrows the page.
      // Type an expression on the offline fixture and verify the resulting
      // Windows title, without attaching a debugger to the guest process.
      await key("rawKeyDown","Control","ControlLeft",17,2);
      await key("rawKeyDown","Shift","ShiftLeft",16,10);
      await press("J","KeyJ",74,10);
      await key("keyUp","Shift","ShiftLeft",16,2);
      await key("keyUp","Control","ControlLeft",17);
      await until("09-dock",s => restored(s) && s.button.x<originalX-35);
      await until("09-context",s => s.consoleReady);
      await click(rect.x+rect.width-134,rect.y+rect.height-87);
      await sleep(2300);
      await typeText("document.title=45-3");
      await press("Enter","Enter",13);
      await until("09-console",s => s.title?.startsWith("42 - ") && s.button);
      await press("F12","F12",123);
      await until("09-undock",s => s.button && Math.abs(s.button.x-originalX)<5);
    }
    await click(rect.x+rect.width-23,rect.y+19);
    await until("10-close",closed,true);
    if (values.bookmark) await verifyBookmark();
    if (values.restart) {
      const before=state.requests.length;
      await click(state.reopen.x,state.reopen.y);
      await until("11-reopen",s => s.session===2 && restored(s) && s.requests.slice(before).includes("/status"));
      if (values.download) await verifyDownload();
      if (values.bookmark) await verifyBookmark();
      await click(state.rect.x+state.rect.width-23,state.rect.y+19);
      await until("12-close",closed,true);
    }
    await savePulmuTrace();
    writeFileSync(join(out,"result.json"),JSON.stringify({version,checkpoints},null,2)+"\n");
    console.log("Windows Chrome " + version + " passed. Screenshots and results in " + out);
  } catch (error) {
    await capture("failure").catch(() => {});
    if (publicTest || shadertoy) {
      const {title,progress,pcm,active,exit,play,edges,thumb,focused,search,trackEnd,clockMatch}=state ?? {};
      writeFileSync(join(out,"failure.json"),JSON.stringify({
        version,checkpoints,missedPictures,transfers:transport?.stats,
        last:{ms:Date.now()-start,title,progress,pcm,active,exit,play,edges,thumb,focused,search,trackEnd,clockMatch,
          playerError:state?.playerError},
      },null,2)+"\n");
    }
    throw error;
  }
}

const root = resolve(tmpdir());
let profile, child, cdp, stopped;
async function start(entry) {
  if (serve) {
    console.log("Windows Chrome " + version + " in Execute");
    console.log("Open this link on this machine. Press Ctrl+C to stop the server.");
    console.log(entry);
    console.log(publicWeb ? "Guest web access: public IPv4 over HTTP and HTTPS" :
      sites.length ? "Guest HTTPS hosts: " + sites.map(site=>site.hostname).join(", ") : "Guest networking: offline");
    return new Promise(resolve => process.once("SIGINT", resolve));
  }
  profile = mkdtempSync(join(root,"execute-chrome-"));
  console.log("Starting Windows Chrome " + version + " in Execute");
  const args = ["--user-data-dir="+profile,"--no-first-run","--no-default-browser-check",
    "--disable-default-apps","--disable-background-networking","--disable-component-update",
    "--window-size=1260,860","--force-device-scale-factor=1"];
  const controlled = !interactive || internal;
  if (controlled) args.push("--remote-debugging-pipe");
  if (interactive) args.push("--app="+entry);
  else args.push("--headless=new","about:blank");
  child = spawn(host,args,{windowsHide:!interactive,
    stdio:controlled ? ["ignore","ignore","ignore","pipe","pipe"] : "ignore"});
  stopped = new Promise(resolve => child.once("close",resolve));
  const started = new Promise((resolve,reject) => {
    child.once("spawn",resolve);
    child.once("error",reject);
  });
  process.once("SIGINT",() => child.kill());
  await started;
  if (controlled) {
    cdp = devtools(child);
    await drive(cdp,entry);
  }
  if (interactive) await stopped;
}
try {
  await new Promise((resolve,reject) => {
    server.once("error",reject);
    server.listen(port,"127.0.0.1",resolve);
  });
  await start(windowsTestUrl(server,prefix+page,values));
} finally {
  if (child?.pid && child.exitCode === null && !child.signalCode) {
    if (cdp) await cdp("Browser.close").catch(() => {});
    if (await Promise.race([stopped.then(() => false), sleep(2000,true,{ref:false})])) {
      child.kill();
      await stopped;
    }
  }
  transport?.close();
  server.closeAllConnections();
  server.close();
  if (profile && dirname(profile) === root && basename(profile).startsWith("execute-chrome-"))
    rmSync(profile,{recursive:true,force:true,maxRetries:5,retryDelay:150});
}
