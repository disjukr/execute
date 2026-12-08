import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { once } from "node:events";
import { mkdtempSync,readFileSync,rmSync,writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [runtime]=process.argv.slice(2);
assert.ok(runtime,"usage: node lib/wine/shell-pe-icon/check.mjs RUNTIME");
const work=mkdtempSync(join(tmpdir(),"execute-pe-icon-"));
const here=import.meta.dirname;
const zig=process.env.ZIG??"zig";
const run=(...args)=>runCommand([zig,...args],work);
const read=name=>readFileSync(join(runtime,"assets",name));
const readWork=name=>readFileSync(join(work,name));
const write=(name,value)=>writeFileSync(join(work,name),value);
const scripts=["process-services.js","pe.js","api-set-schema.js","run.js"];

function dib(edge,variant) {
  const image=Buffer.alloc(40+edge*edge*4+edge*4);
  image.writeUInt32LE(40);image.writeUInt32LE(edge,4);image.writeUInt32LE(edge*2,8);
  image.writeUInt16LE(1,12);image.writeUInt16LE(32,14);
  image.writeUInt32LE(edge*edge*4,20);
  for(let y=0;y<edge;++y) for(let x=0;x<edge;++x) {
    const offset=40+((edge-1-y)*edge+x)*4;
    image.set([129+x,65+y+variant*31,24+variant*105,86],offset);
  }
  image[40+edge*edge*4+(edge-1)*4]=0x80; // AND must not cancel valid alpha.
  return image;
}

function ico(variant) {
  const header=Buffer.alloc(6+2*16);
  header.writeUInt16LE(1,2);header.writeUInt16LE(2,4);
  const images=[16,32].map(edge=>dib(edge,variant));
  let cursor=header.length;
  for(let i=0;i<2;++i) {
    const entry=6+i*16;
    header[entry]=header[entry+1]=i===0?16:32;
    header.writeUInt16LE(1,entry+4);header.writeUInt16LE(32,entry+6);
    header.writeUInt32LE(images[i].length,entry+8);
    header.writeUInt32LE(cursor,entry+12);
    cursor+=images[i].length;
  }
  return Buffer.concat([header,...images]);
}

function verify(execute,wasm,program,images,kernelbase) {
  const good="C:\\Icons\\圖版.dll",bad="C:\\Icons\\bad.dll",missing="C:\\Icons\\missing.dll",denied="C:\\Icons\\denied.dll";
  const tree="C:\\Icons\\wrong-tree.dll", image="C:\\Icons\\missing-image.dll", drift="C:\\Icons\\drift.dll";
  const acquired=[], handles=new Map();
  const paired="C:\\Icons\\paired.dll",pairedBad="C:\\Icons\\paired-bad.dll";
  let driftOpens=0,pairOpens=0,pairBadOpens=0;
  let index=0,reads=0;
  function request(q) {
    if (q.op===7) return {status:0,values:[q.timeout]};
    if (q.op==="libraryOpen") {
      if (!["kernel32.dll","kernelbase.dll","ntdll.dll"].includes(q.name.toLowerCase()))
        throw Error("PE resource files must never be DLL-loaded: "+q.name);
      return {status:2,values:[]};
    }
    if (q.op==="fileOpen") {
      if (q.access!==0x80000000 || q.share!==1 || q.mode!==3 || q.cwd!==undefined)
        throw Error("Expected only absolute read-existing scope");
      acquired.push(q.path);
      if (q.path===missing) return {status:2,values:[]};
      if (q.path===denied) return {status:5,values:[]};
      const name=q.path===good ? "good.dll" : q.path===bad ? "bad.dll" :
        q.path===tree ? "tree.dll" : q.path===image ? "image.dll" :
        q.path===drift ? (driftOpens++ ? "bad.dll" : "good.dll") :
        q.path===paired ? (pairOpens++%2 ? "reverse.dll" : "good.dll") :
        q.path===pairedBad ? (pairBadOpens++ ? "bad.dll" : "good.dll") : undefined;
      if (!name) throw Error("Unexpected file authority "+q.path);
      const handle=0x40000001+4*index++;
      handles.set(handle,{bytes:images[name],offset:0});
      return {status:0,values:[handle]};
    }
    const file=handles.get(q.handle);
    if (!file) throw Error("Unknown or closed file handle in "+q.op);
    if (q.op==="fileBeginRead") {
      const start=file.offset,count=Math.min(q.count,file.bytes.length-start);
      file.offset+=count;
      return {status:0,values:[start,count]};
    }
    if (q.op==="fileRead") {
      if (q.offset+q.count>file.offset) throw Error("Read outside reserved file range");
      new Uint8Array(q.buffer).set(file.bytes.subarray(q.offset,q.offset+q.count));
      ++reads;
      return {status:0,values:[q.count]};
    }
    if (q.op==="fileClose") {
      handles.delete(q.handle);
      return {status:0,values:[]};
    }
    throw Error("Unexpected request "+q.op);
  }
  const result=execute(wasm,program,()=>{},
    {libraries:{"kernelbase.dll":kernelbase},request});
  if (result!==42) throw Error("AMD64 PE IExtractIconW fixture exit "+result+" (see probe.c)");
  const expected=[missing,denied,bad,good,good,tree,image,drift,drift,...Array(12).fill(good),paired,paired,paired,good,good,pairedBad,pairedBad];
  if (handles.size || reads<26 || driftOpens!==2 || pairOpens!==3 || pairBadOpens!==2 ||
      acquired.join(",")!==expected.join(",")) throw Error("Unexpected file opens or handle lifetime "+acquired);
  return "actual PE resource group IDs and ordinals, exact 16/32 BGRA from one authorized byte view, atomic second-frame failure, honest COM delegation";
}

let server,chrome;
try {
  const flags=["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror"];
  for(const name of ["extractor","probe"])
    run(...flags,"-c",join(here,name+".c"),"-o",name+".obj");
  run(...flags,"-c",join(here,"../shell-image-lists/icon32.c"),"-o","icon32.obj");
  write("kernel32.def","LIBRARY kernel32.dll\nEXPORTS\nCreateFileW\nReadFile\nCloseHandle\n"+
    "GetLastError\nGetProcessHeap\nHeapAlloc\nHeapReAlloc\nHeapFree\n");
  run("dlltool","-m","i386:x86-64","-d","kernel32.def","-l","kernel32.lib");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","extractor.obj","probe.obj","icon32.obj","kernel32.lib");
  write("first.ico",ico(0));write("second.ico",ico(1));
  write("images.rc",'LANGUAGE 9, 1\n3 ICON "first.ico"\n37 ICON "second.ico"\n');
  run("rc","/FO","images.res","images.rc");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:good.dll","images.res");
  write("reverse.rc",'LANGUAGE 9, 1\n3 ICON "second.ico"\n37 ICON "first.ico"\n');
  run("rc","/FO","reverse.res","reverse.rc");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/out:reverse.dll","reverse.res");
  const good=readWork("good.dll"),bad=Buffer.from(good),original=dib(32,0);
  const found=bad.indexOf(original);
  assert.ok(found>=0 && bad.indexOf(original,found+1)<0,"Authored resource bytes were not uniquely linked");
  bad.writeUInt32LE(1,found+16); // Unsupported compressed DIB, no arbitrary offsets.
  // Mutate only our verified authored PE, preserving the raw image bytes
  // when corrupting directory topology and the exact group-to-image link.
  const nt=good.readUInt32LE(60),opt=nt+24,sections=opt+good.readUInt16LE(nt+20);
  const rva=good.readUInt32LE(opt+112+16);
  let base;
  for(let i=0;i<good.readUInt16LE(nt+6);++i) {
    const s=sections+i*40,delta=rva-good.readUInt32LE(s+12);
    if (delta>=0 && delta<good.readUInt32LE(s+16)) base=good.readUInt32LE(s+20)+delta;
  }
  assert.ok(base!==undefined);
  function idEntry(dir,key) {
    const count=good.readUInt16LE(dir+12)+good.readUInt16LE(dir+14);
    for(let i=0;i<count;++i) {
      const entry=dir+16+8*i;
      if (good.readUInt32LE(entry)===key) return entry;
    }
    assert.fail("Missing authored numeric resource ID "+key);
  }
  const child=(dir,key)=>base+(good.readUInt32LE(idEntry(dir,key)+4)&0x7fffffff);
  const groups=child(base,14),firstGroup=child(groups,3),language=child(firstGroup,0x409);
  const data=base+good.readUInt32LE(language)-rva;
  assert.equal(good.readUInt16LE(data+4),2);
  const tree=Buffer.from(good),image=Buffer.from(good);
  tree.writeUInt32LE(0x80000000,idEntry(base,14)+4);
  image.writeUInt16LE(0xffff,data+6+12);
  const fixtures={"good.dll":good,"bad.dll":bad,"tree.dll":tree,"image.dll":image,
    "reverse.dll":readWork("reverse.dll")};
  const pe=readWork("probe.exe"),wasmBytes=read("process.wasm"),kernel=read("kernelbase.dll");
  const execute=runInThisContext(scripts.map(name=>read(name).toString("utf8")).join("\n")+"\nrunExecutable");
  console.log("Authored AMD64 probe SHA-256",createHash("sha256").update(pe).digest("hex"));
  console.log("Authored resource PE SHA-256",createHash("sha256").update(good).digest("hex"));
  console.log("Node/Wasm:",verify(execute,new WebAssembly.Module(wasmBytes),pe,fixtures,kernel));

  if(process.env.CHROME){
    const html=`<!doctype html><meta charset="utf-8"><output id="result">running</output>
      ${scripts.map(name=>'<script src="/'+name+'"></script>').join("")}
      <script type="module">
      const out=document.getElementById("result");
      const read=async path=>new Uint8Array(await (await fetch("/"+path)).arrayBuffer());
      try {
        const wasm=await WebAssembly.compileStreaming(fetch("/process.wasm"));
        out.textContent="PASS "+(${verify})(runExecutable,wasm,await read("probe.exe"),
          Object.fromEntries(await Promise.all(${JSON.stringify(Object.keys(fixtures))}.map(async name=>[name,await read(name)]))),
          await read("kernelbase.dll"));
      } catch(error) { out.textContent="FAIL "+String(error); }
      </script>`;
    const binary="application/octet-stream";
    const content=new Map([["/",[html,"text/html"]],["/process.wasm",[wasmBytes,"application/wasm"]],
      ["/probe.exe",[pe,binary]],...Object.entries(fixtures).map(([name,data])=>["/"+name,[data,binary]]),
      ["/kernelbase.dll",[kernel,binary]],...scripts.map(name=>["/"+name,[read(name),"text/javascript"]])]);
    server=createServer((req,res)=>{
      const file=content.get(req.url);
      if(!file) return res.writeHead(404).end();
      res.writeHead(200,{"Content-Type":file[1],"Cross-Origin-Opener-Policy":"same-origin",
        "Cross-Origin-Embedder-Policy":"require-corp"}).end(file[0]);
    }).listen(0,"127.0.0.1");
    await once(server,"listening");
    chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage","--disable-gpu","--disable-background-networking",
      "--dump-dom","--virtual-time-budget=30000","--user-data-dir="+join(work,"chromium"),
      "http://127.0.0.1:"+server.address().port+"/"],{stdio:["ignore","pipe","ignore"]});
    let htmlResult="";
    for await(const chunk of chrome.stdout) htmlResult+=chunk;
    assert.match(htmlResult,/<output id="result">PASS [^<]+<\/output>/,htmlResult);
    console.log("Chromium:",htmlResult.match(/<output[^>]+>PASS ([^<]+)/)[1]);
  }
} finally {
  chrome?.kill();
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
