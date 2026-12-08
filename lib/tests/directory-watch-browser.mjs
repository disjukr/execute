// Standalone Chromium fixture; does not build or install any guest DLL.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {createServer} from "vite";

async function until(fn) {
  for (let n=0;n<200;n++) {
    const value=await fn();
    if (value) return value;
    await sleep(50);
  }
  throw Error("Browser fixture did not finish");
}
const vite=await createServer({configFile:false,root:resolve(import.meta.dirname,".."),
  logLevel:"error",optimizeDeps:{noDiscovery:true,include:[]},server:{host:"127.0.0.1",port:0,strictPort:true}});
const profile=mkdtempSync(join(tmpdir(),"execute-dir-watch-"));
let browser,socket;
try {
  await vite.listen();
  browser=spawn(process.env.CHROME || "google-chrome",["--headless=new","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+vite.httpServer.address().port+"/tests/directory-watch.html"],{stdio:"ignore"});
  let browserError;
  browser.on("error",error=>{ browserError=error; });
  const portPath=join(profile,"DevToolsActivePort");
  await until(()=>{
    if (browserError) throw browserError;
    return existsSync(portPath);
  });
  const port=readFileSync(portPath,"utf8").split("\n")[0];
  const page=await until(async()=>{
    const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
    return pages.find(item=>item.url.endsWith("/tests/directory-watch.html"));
  });
  socket=new WebSocket(page.webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{
    socket.addEventListener("open",resolve,{once:true});
    socket.addEventListener("error",reject,{once:true});
  });
  let id=0;
  async function evaluate(expression) {
    const request=++id;
    return new Promise(resolve=>{
      const receive=event=>{
        const result=JSON.parse(event.data);
        if (result.id!==request) return;
        socket.removeEventListener("message",receive);
        resolve(result.result?.result?.value);
      };
      socket.addEventListener("message",receive);
      socket.send(JSON.stringify({id:request,method:"Runtime.evaluate",params:{expression,returnByValue:true}}));
    });
  }
  const result=await until(()=>evaluate("document.querySelector('#result')?.textContent?.match(/^(?!Running$).+/)?.[0]"));
  assert.equal(result,"Passed");
  console.log("Chromium worker: scoped directory watch, delayed readiness, cancellation and iterator lifecycle passed");
} finally {
  if (socket) socket.close();
  if (browser?.pid && browser.exitCode===null) {
    await new Promise(resolve=>{ browser.once("exit",resolve); browser.kill(); });
  }
  await vite.close();
  rmSync(profile,{recursive:true,force:true});
}
