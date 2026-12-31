// Run installed applications inside Execute. The HTTP interface only serves
// named runtime assets and numbered immutable inputs from the installation.
import {windowsShellIcons} from "./windows-shell-icons.ts";
import {pulmuAssetRange} from "../lib/tests/pulmu-range.mjs";
import {parseWindowsTestArgs,windowsTestPort,windowsTestRuntime,windowsTestUrl} from "./windows-test-runtime.mjs";
import {randomUUID} from "node:crypto";
import {createReadStream,existsSync,lstatSync,readdirSync,realpathSync} from "node:fs";
import {createServer} from "node:http";
import {basename,dirname,extname,join,resolve} from "node:path";
import {TextReader,Uint8ArrayWriter,ZipWriter} from "@zip.js/zip.js";

const page="tests/windows-apps.html";
const names={sumatra:"SumatraPDF.exe",bandizip:"Bandizip.exe",bandiview:"BandiView.exe",blender:"blender.exe"};
const labels={sumatra:"SumatraPDF",bandizip:"반디집",bandiview:"반디뷰",blender:"Blender"};
const directories={sumatra:"SumatraPDF",bandizip:"Bandizip",bandiview:"BandiView",blender:"Blender"};
const sampleRoot="C:\\Samples\\";

// Keep this PDF searchable. The three pages have different colors and
// numbers, and a repeated word for testing Find Next and Find Previous.
export function samplePDF() {
  const objects=["<< /Type /Catalog /Pages 2 0 R /PageMode /UseOutlines /Outlines 10 0 R >>",
    "<< /Type /Pages /Kids [4 0 R 6 0 R 8 0 R] /Count 3 >>",
    "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"];
  const pages=[
    ["0.06 0.30 0.65","Page one","Navigate","Pick a page in the outline on the left.","Press F12 to hide or show the outline."],
    ["0.02 0.45 0.35","Page two","Search","Press Ctrl+F and type the word in the heading.","Press F3 to jump to the next match."],
    ["0.70 0.23 0.15","Page three","Zoom","Press Ctrl and + to zoom in.","Press Ctrl+0 to fit the whole page."],
  ];
  for (const [i,[color,number,title,first,second]] of pages.entries()) {
    const text="q "+color+" rg 36 456 348 100 re f Q\n"+
      "BT /F 32 Tf 1 1 1 rg 54 495 Td (Execute / 0"+(i+1)+") Tj ET\n"+
      "BT /F 12 Tf "+color+" rg 36 412 Td ("+number+") Tj ET\n"+
      "BT /F 22 Tf 0.12 0.17 0.24 rg 36 376 Td ("+title+") Tj ET\n"+
      "BT /F 14 Tf 0.12 0.17 0.24 rg 36 342 Td ("+first+") Tj 0 -23 Td ("+second+") Tj ET\n";
    objects.push("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 420 595] "+
      "/Resources << /Font << /F 3 0 R >> >> /Contents "+(5+i*2)+" 0 R >>",
      "<< /Length "+text.length+" >>\nstream\n"+text+"endstream");
  }
  objects.push("<< /Type /Outlines /First 11 0 R /Last 11 0 R /Count 4 >>",
    "<< /Title (PDF guide) /Parent 10 0 R /First 12 0 R /Last 14 0 R /Count 3 /Dest [4 0 R /Fit] >>");
  for (const [i,[,,title]] of pages.entries()) {
    const prev=i ? " /Prev "+(11+i)+" 0 R" : "";
    const next=i+1<pages.length ? " /Next "+(13+i)+" 0 R" : "";
    objects.push("<< /Title ("+title+") /Parent 11 0 R"+prev+next+" /Dest ["+(4+2*i)+" 0 R /Fit] >>");
  }
  let pdf="%PDF-1.4\n",xref="xref\n0 "+(objects.length+1)+"\n0000000000 65535 f \n";
  for (const [i,body] of objects.entries()) {
    xref+=String(pdf.length).padStart(10,"0")+" 00000 n \n";
    pdf+=(i+1)+" 0 obj\n"+body+"\nendobj\n";
  }
  return Buffer.from(pdf+xref+"trailer\n<< /Size "+(objects.length+1)+" /Root 1 0 R >>\nstartxref\n"+pdf.length+"\n%%EOF\n");
}

function defaults() {
  const programs=process.env.ProgramFiles??"C:/Program Files";
  const foundation=join(programs,"Blender Foundation");
  const versions=existsSync(foundation) ? readdirSync(foundation).filter(n=>/^Blender \d+\.\d+$/.test(n))
    .sort((a,b)=>b.localeCompare(a,"en",{numeric:true})) : [];
  return {
    sumatra:[join(programs,"SumatraPDF"),...(process.env.LOCALAPPDATA?[join(process.env.LOCALAPPDATA,"SumatraPDF")]:[]),
      resolve("build/windows-apps-input")],
    bandizip:[join(programs,"Bandizip")],bandiview:[join(programs,"BandiView")],
    blender:versions.map(n=>join(foundation,n)),
    fonts:process.env.WINDIR && join(process.env.WINDIR,"Fonts"),
  };
}

export function walk(root,accept,visit,sub="") {
  for (const item of readdirSync(join(root,sub),{withFileTypes:true})) {
    const path=sub ? sub+"/"+item.name : item.name;
    if (item.isSymbolicLink() || !accept(path,item.isDirectory())) continue;
    if (item.isDirectory()) walk(root,accept,visit,path);
    else if (item.isFile()) visit(path,join(root,path));
  }
}

function asset(app,path,dir) {
  if (app==="sumatra") return false; // Portable, single executable.
  if (!dir && /^[^/]+\.dll$/i.test(path)) return true;
  if (app==="blender") return /^(blender\.crt|blender\.shared|\d+\.\d+)(\/|$)/i.test(path) &&
    !path.includes("__pycache__") && !path.endsWith(".pyc");
  return /^(data|icons|langs|dll|plugins|shell|shellicons)(\/|$)/i.test(path) ||
    /^(config\.ini|version(no)?\.ini)$/i.test(path) ||
    (app==="bandiview" && /^bv\.exe$/i.test(path));
}

export async function appInputs(options={},locations=defaults()) {
  const files=[],shortcuts=[],inputs=[];
  function include(path,source) {
    if (Buffer.isBuffer(source)) {
      files.push({path,size:source.length});
    } else {
      const info=lstatSync(source);
      if (!info.isFile() || realpathSync(source)!==source) throw Error("Expected an ordinary installation file: "+source);
      files.push({path,size:info.size});
    }
    inputs.push(source);
  }
  for (const [app,exe] of Object.entries(names)) {
    const source=options[app] ?? locations[app]?.map(dir=>join(dir,exe)).find(p=>existsSync(p));
    if (!source) continue;
    if (basename(source).toLowerCase()!==exe.toLowerCase() || !lstatSync(source).isFile())
      throw Error("Expected "+exe+" for --"+app);
    const file=realpathSync(source),root=dirname(file);
    const base="C:\\Program Files\\"+directories[app]+"\\";
    include(base+exe,file);
    if (app!=="sumatra") walk(root,(p,dir)=>asset(app,p,dir),(p,f)=>include(base+p.replaceAll("/","\\"),f));
    const args=app==="blender" ? ["--factory-startup","--offline-mode","--disable-autoexec"] :
      [sampleRoot+({sumatra:"pages.pdf",bandizip:"sample.zip",bandiview:"sample.png"})[app]];
    shortcuts.push({app,label:labels[app],path:base+exe,args,cwd:sampleRoot});
  }
  if (!shortcuts.length) throw Error("No local apps found. Use --help to select a Windows installation.");
  const open=options.open;
  const target=({render:"blender",convert:"bandiview"})[open]??open;
  if (open && open!=="file" && !shortcuts.some(s=>s.app===target)) throw Error("Unavailable --open target: "+open);
  if (open==="convert" && !files.some(f=>/\\bv\.exe$/i.test(f.path))) throw Error("Missing bv.exe beside BandiView.exe");
  const fonts={};
  for (const [file,family] of Object.entries({"tahoma.ttf":"Tahoma","tahomabd.ttf":"Tahoma Bold",
      "segoeui.ttf":"Segoe UI","segoeuib.ttf":"Segoe UI Bold","malgun.ttf":"Malgun Gothic","malgunbd.ttf":"Malgun Gothic Bold"})) {
    const source=locations.fonts && join(locations.fonts,file);
    if (!source || !existsSync(source)) continue;
    include("C:\\Windows\\Fonts\\"+file,source);
    fonts[file]=family;
  }
  const zip=new ZipWriter(new Uint8ArrayWriter(),{useWebWorkers:false});
  await zip.add("자료/한글.txt",new TextReader("Execute 42"));
  include(sampleRoot+"sample.zip",Buffer.from(await zip.close()));
  include(sampleRoot+"pages.pdf",samplePDF());
  include(sampleRoot+"메모.txt",Buffer.from("Execute 42"));
  return {inputs,manifest:{files,fonts,shortcuts,open}};
}

export function appServer(runtime,{inputs,manifest},overrides,study) {
  const routes=new Map([[page,join(runtime,page)],["tests/app-inputs",Buffer.from(JSON.stringify(manifest))]]);
  inputs.forEach((file,i)=>routes.set("tests/app-inputs/"+i,file));
  for (const folder of ["assets","demo"]) {
    const root=join(runtime,folder);
    walk(root,()=>true,(name,file)=>routes.set(folder+"/"+name,file));
  }
  function setAsset(name,bytes) {
    const route="assets/"+name;
    if (!routes.has(route) || !Buffer.isBuffer(bytes)) throw Error("Invalid runtime override "+name);
    routes.set(route,bytes);
  }
  if (overrides) for (const [name,bytes] of overrides) setAsset(name,bytes);
  for (const [name,bytes] of study??[]) {
    if (!/^pulmu-study-(profile|tier[13])(-\d+)?\.bin$/.test(name) || !Buffer.isBuffer(bytes))
      throw Error("Invalid study asset");
    routes.set("assets/"+name,bytes);
  }
  const prefix="/"+randomUUID()+"/";
  const server=createServer((req,res)=>{
    if (req.method!=="GET" || req.headers.host!=="127.0.0.1:"+server.address().port || !req.url.startsWith(prefix))
      return res.writeHead(404).end();
    const route=req.url.slice(prefix.length),file=routes.get(route);
    if (!file) return res.writeHead(404).end();
    const type={".js":"text/javascript",".wasm":"application/wasm",".css":"text/css",".html":"text/html"};
    if (!Buffer.isBuffer(file)) {
      // Reject a replaced file or an installation directory that became a junction.
      try {
        if (!lstatSync(file).isFile() || realpathSync(file)!==file) return res.writeHead(404).end();
      } catch { return res.writeHead(404).end(); }
    }
    if (manifest.isolated) {
      res.setHeader("Content-Security-Policy","default-src 'self'; connect-src 'self'; "+
        "script-src 'self' 'wasm-unsafe-eval'; worker-src 'self' blob:; style-src 'self' 'unsafe-inline'; "+
        "img-src 'self' blob: data:; font-src 'self' blob:; object-src 'none'; base-uri 'none'; "+
        "frame-ancestors 'none'; form-action 'none'");
      res.setHeader("Permissions-Policy","clipboard-read=(), clipboard-write=(), camera=(), microphone=()");
    }
    const range=pulmuAssetRange(req,res,file);
    res.writeHead(range ? 206 : 200,{"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
      "Cross-Origin-Resource-Policy":"same-origin","Referrer-Policy":"no-referrer","Cache-Control":"no-store",
      "X-Content-Type-Options":"nosniff","Content-Type":route==="tests/app-inputs"?"application/json":
        type[extname(route)]??"application/octet-stream"});
    if (Buffer.isBuffer(file)) return res.end(file);
    const stream=createReadStream(file,range);
    stream.on("error",()=>res.destroy());
    res.on("close",()=>stream.destroy());
    stream.pipe(res);
  });
  return {server,entry:prefix+page,setAsset};
}

if (import.meta.main) {
  const values=parseWindowsTestArgs({
    ...Object.fromEntries(Object.keys(names).map(k=>[k,{type:"string"}])),
    open:{type:"string"},
  });
  if (values.help) {
    console.log("pnpm dev:apps [--open file|sumatra|bandizip|bandiview|blender|render|convert] [--runtime PATH] [--tier2|--no-tier2] [--no-tier3] [--trace-pulmu] [--port NUMBER] [--rebuild]\n"+
      "Override a detected program using --sumatra EXE, --bandizip EXE, --bandiview EXE, --blender EXE.");
  } else {
    const port=windowsTestPort(values.port);
    const data=await appInputs(values);
    data.manifest.tier2=values.tier2;
    data.manifest.tier3=values.tier3;
    data.manifest.icons=await windowsShellIcons();
    const runtime=windowsTestRuntime(values);
    if (!existsSync(join(runtime,page))) throw Error("Missing app test page. Build the runtime with --with-tests.");
    const {server,entry}=appServer(realpathSync(runtime),data);
    server.listen(port,"127.0.0.1",()=>{
      console.log("Installed guests",data.manifest.shortcuts.map(s=>s.app).join(", "));
      console.log(windowsTestUrl(server,entry,values));
      console.log("Close with Ctrl+C. Reloading clears all guest writes.");
    });
  }
}
