// Run the guest proof with a matching built core and checked-in browser workers.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createReadStream} from "node:fs";
import {access, mkdtemp, readFile, rm, writeFile} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {basename, extname, join, resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {runInThisContext,runInNewContext} from "node:vm";
import {runCommand} from "../../../build-tools.js";
import {buildDxgiFactory} from "../../../wine/dxgi/build.js";

assert(process.argv[2],"Usage: node lib/tests/fixtures/dxgi-factory/check.mjs BUILD [--runtime]");
const build=resolve(process.argv[2]),assets=join(build,"assets");
const runtimeOnly=process.argv.includes("--runtime");
const repo=resolve(import.meta.dirname,"../../../.."), browser=join(repo,"lib/browser");
const work=await mkdtemp(join(tmpdir(),"execute-dxgi-factory-"));
try {
  const zig=process.env.ZIG ?? "zig";
  const run=(...args)=>runCommand([zig,...args],work);
  if (runtimeOnly) {
    await writeFile(join(work,"dxgi-runtime.def"),"LIBRARY dxgi.dll\nEXPORTS\nCreateDXGIFactory1\nCreateDXGIFactory2\n");
    run("dlltool","-m","i386:x86-64","-d","dxgi-runtime.def","-l","dxgi-factory.lib");
  } else {
    buildDxgiFactory(zig,process.env.EXECUTE_WINE_SOURCE ?? join(repo,"vendor/wine"),work,join(work,"dxgi.dll"));
  }
  await writeFile(join(work,"kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\nGetCommandLineW\nExitProcess\nCreateEventW\nCloseHandle\nDuplicateHandle\nWaitForSingleObject\nResetEvent\n");
  run("dlltool","-m","i386:x86-64","-d","kernel32.def","-l","kernel32.lib");
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-idirafter",join(process.env.EXECUTE_WINE_SOURCE ?? join(repo,"vendor/wine"),"include"),
    "-Werror",...(runtimeOnly ? ["-DTEST_DXGI_RUNTIME"] : []),"-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:dxgi-factory.exe","probe.obj","dxgi-factory.lib","kernel32.lib");
} catch(error) {
  await rm(work,{recursive:true,force:true});
  throw error;
}
if (runtimeOnly) {
  try {
    const read=name=>readFile(join(assets,name));
    const sources=await Promise.all(["process-services.js","pe.js","api-set-schema.js","run.js"].map(read));
    const terminate=runInNewContext(sources[0].toString()+"\nRPC_PROCESS_TERMINATE");
    const run=runInThisContext([...sources,"runExecutable"].join("\n"));
    const module=new WebAssembly.Module(await read("process.wasm"));
    const program=await readFile(join(work,"dxgi-factory.exe"));
    const libraries={"kernelbase.dll":await read("kernelbase.dll"),"dxgi.dll":await read("dxgi.dll")};
    for (const kind of [0,1,2]) {
      let queries=0;
      assert.equal(run(module,program,()=>{},{libraries,commandLine:String(kind),request(q) {
        if (q.op==="dxgiAdapterKind") {
          ++queries;
          return {status:0,values:[kind]};
        }
        if (q.op===terminate) return {status:0,values:[q.timeout]};
        if (q.op==="libraryOpen") return {status:2};
        assert.fail("Unexpected runtime DXGI request "+q.op);
      }}),42,"adapter kind "+kind);
      assert.equal(queries,1);
    }
    console.log("AMD64 runtime DXGI and DXCore adapters preserve identity and report supported properties");
  } finally {
    await rm(work,{recursive:true,force:true});
  }
  process.exit(0);
}
const files={
  "/":join(import.meta.dirname,"probe.html"),
  "/process-group.js":join(build,"process-group.js"),
  "/dxgi-factory.exe":join(work,"dxgi-factory.exe"),
  "/dxgi.dll":join(work,"dxgi.dll"),
};
for(const file of ["renderer-client.js","renderer-protocol.js","renderer-endpoint.js","renderer-worker.js",
                   "contract.js","webgpu.js","webgl2-textures.js"])
  files["/graphics/"+file]=join(browser,"graphics",file);
const server = createServer(async (req,res) => {
  const file=Object.hasOwn(files,req.url) ? files[req.url]
    : req.url?.startsWith("/assets/") && join(assets,basename(req.url));
  try { if(!file) throw Error("Missing"); await access(file); }
  catch { res.writeHead(404).end(); return; }
  const types={".js":"text/javascript",".html":"text/html",".wasm":"application/wasm"};
  res.writeHead(200,{"Content-Type":types[extname(file)]??"application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"});
  createReadStream(file).pipe(res);
});
await new Promise(r => server.listen(0,"127.0.0.1",r));
const profile = await mkdtemp(join(tmpdir(),"execute-dxgi-factory-browser-"));
const software = process.env.EXECUTE_WEBGPU_SOFTWARE === "1";
const chrome = spawn(process.env.CHROME || "google-chrome", [
  "--headless=new", "--remote-debugging-port=0", "--no-first-run",
  "--user-data-dir=" + profile,
  ...(software ? [
    "--enable-unsafe-webgpu", "--use-angle=swiftshader", "--enable-unsafe-swiftshader",
    "--enable-features=Vulkan", "--use-vulkan=swiftshader",
  ] : []),
  "about:blank",
], {stdio:"ignore"});
let socket, launchError;
chrome.on("error", error => { launchError = error; });
try {
  let port;
  for (let i=0; i<100 && !port; i++) {
    if (launchError) throw launchError;
    if (chrome.exitCode !== null) throw new Error("Chromium exited: " + chrome.exitCode);
    try { [port] = (await readFile(join(profile,"DevToolsActivePort"),"utf8")).split("\n"); }
    catch (error) { if (error.code !== "ENOENT") throw error; }
    if (!port) await sleep(100);
  }
  assert.ok(port,"No browser debugging endpoint");
  const pages = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
  socket = new WebSocket(pages.find(p => p.type === "page").webSocketDebuggerUrl);
  await new Promise((resolve,reject) => { socket.onopen=resolve; socket.onerror=reject; });
  let nextId=0;
  function cdp(method,params={}) {
    return new Promise((resolve,reject) => {
      const id=++nextId;
      const timer=setTimeout(() => reject(new Error("DXGI browser test timed out")),20000);
      socket.onmessage=({data})=>{
        const reply=JSON.parse(data);
        if(reply.id!==id) return;
        clearTimeout(timer);
        const error=reply.error?.message || reply.result?.exceptionDetails?.exception?.description;
        if(error) reject(new Error(error));
        else resolve(reply.result);
      };
      socket.send(JSON.stringify({id,method,params}));
    });
  }
  await cdp("Page.navigate",{url:`http://127.0.0.1:${server.address().port}/`});
  let ready=false;
  for (let i=0; !ready && i<100; i++) {
    try {
      ready=(await cdp("Runtime.evaluate",{expression:"!!window.run",returnByValue:true})).result.value;
    } catch(error) {
      if (!/Cannot find default execution context|Execution context was destroyed/.test(error.message)) throw error;
    }
    if(!ready) await sleep(100);
  }
  assert.ok(ready,"Page did not launch the DXGI Factory1 probe");
  const {result:{value:result}}=await cdp("Runtime.evaluate",{
    expression:"window.run",awaitPromise:true,returnByValue:true,
  });
  assert.equal(result.exit,42,"guest DXGI factory/adapter failed; see numbered checks in probe.c");
  if(software) assert.equal(result.kind,"software","browser must identify its SwiftShader fallback as software");
  console.log("AMD64 DXGI Factory7/Adapter4 and DXCore: browser-scoped "+result.kind+
    " adapter identity, descriptors, private data, generations, adapter events, and unsupported operations passed");
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode === null) {
    chrome.kill();
    await new Promise(r => chrome.once("exit",r));
  }
  await new Promise(r => server.close(r));
  await rm(profile,{recursive:true,force:true,maxRetries:5,retryDelay:100});
  await rm(work,{recursive:true,force:true});
}
