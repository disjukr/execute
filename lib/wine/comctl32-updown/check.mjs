import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {existsSync,mkdtempSync,readFileSync,rmSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {setTimeout as sleep} from 'node:timers/promises';

const [runtime,output,selection,comctlPath,shellPath]=process.argv.slice(2);
assert(runtime && output && selection && (process.argv.length===5 || process.argv.length===7) && process.env.CHROME,
  'Usage: CHROME=chromium node check.mjs RUNTIME OUTPUT [--expect-no-send | --expect-no-child | OPTED_USER_PE] [COMPOSED_COMCTL_PE SHELL_PE]');
const mode=selection.startsWith('--') ? selection : null;
assert(!mode || ['--expect-no-send','--expect-no-child'].includes(mode),'unknown check mode');
const stage=resolve(runtime),artifacts=resolve(output);
const asset=name=>readFileSync(join(stage,'assets',name));
const authored=name=>readFileSync(name==='comctl32.dll' && comctlPath ? resolve(comctlPath) :
  name==='shell32.dll' && shellPath ? resolve(shellPath) : join(artifacts,name));
const companion=mode==='--expect-no-child' ? asset('user32-notify-fixture.dll') :
                mode ? asset('user32.dll') : readFileSync(resolve(selection));
const sha=bytes=>createHash('sha256').update(bytes).digest('hex');
const capsuleHash=sha(authored('comctl32.dll'));
console.log(JSON.stringify({mode:mode ?? 'owned-child-updown',comctl:capsuleHash,
  probe:sha(authored('probe.exe')),user32:sha(companion),process:sha(asset('process.wasm'))}));

const temp=mkdtempSync(join(tmpdir(),'execute-updown-browser-'));
let server,chrome,socket;
try {
  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
  <main class="execute-workarea" id="workarea" style="position:relative;width:400px;height:250px"></main>
  <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const display=document.querySelector("#workarea");
    const state=window.updownResult={done:false,marks:[],pixels:null};
    try {
      const read=async path=>{
        const result=await fetch(path);
        if(!result.ok) throw Error("Fixture asset "+path+" missing");
        return new Uint8Array(await result.arrayBuffer());
      };
      const prefix=["C:","ExecuteFixture",""].join(String.fromCharCode(92)),path=prefix+"updown.exe";
      const files={[path]:await read("/probe.exe"),[prefix+"comctl32.dll"]:await read("/comctl32.dll"),
        [prefix+"user32.dll"]:await read("/opted-user32.dll")};
      for (const name of ["kernelbase.dll","gdi32.dll"]) files[prefix+name]=await read("/assets/"+name);
      if (${!!shellPath}) files[prefix+"shell32.dll"]=await read("/shell32.dll");
      const baseURL=new URL("/assets/",location.href);
      const core=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      state.code=await runProcessGroup(core,files,path,bytes=>{
        const message=new TextDecoder().decode(bytes).trim();
        state.marks.push(message);
        if (message==="updown-ready") {
          const canvas=display.querySelector(".execute-visible-child-fixture canvas");
          const points=[[6,7],[6,6],[9,4],[32,7],[32,6],[29,4],[19,7],[0,0]];
          if (canvas && canvas.width===39 && canvas.height===15) {
            const ctx=canvas.getContext("2d");
            state.pixels=points.map(([x,y])=>Array.from(ctx.getImageData(x,y,1,1).data));
          }
        }
        if (message==="updown-closed")
          state.closed=display.querySelectorAll(".execute-visible-child-fixture").length===0;
      },{baseURL,display,testVisibleChildWindows:true,testUpDownFixtureSha:${JSON.stringify(capsuleHash)}});
    } catch (error) {state.error=String(error);}
    state.done=true;
  </script>`;
  server=createServer((request,response)=>{
    const path=new URL(request.url,'http://127.0.0.1').pathname;
    const headers={'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp'};
    try {
      if (path==='/') return response.writeHead(200,{...headers,'Content-Type':'text/html'}).end(html);
      if (path==='/opted-user32.dll') return response.writeHead(200,headers).end(companion);
      if (['/probe.exe','/comctl32.dll'].includes(path) || (shellPath && path==='/shell32.dll')) return response.writeHead(200,headers).end(authored(path.slice(1)));
      if (path==='/process-group.js' || path==='/style.css' || /^\/assets\/[a-z0-9_.-]+$/.test(path)) {
        const mime={js:'text/javascript',wasm:'application/wasm',css:'text/css'}[path.split('.').at(-1)];
        return response.writeHead(200,{...headers,'Content-Type':mime ?? 'application/octet-stream'})
          .end(readFileSync(join(stage,path.slice(1))));
      }
      response.writeHead(404).end();
    } catch { if (!response.headersSent) response.writeHead(404); response.end(); }
  }).listen(0,'127.0.0.1');
  await once(server,'listening');
  const profile=join(temp,'chrome');
  chrome=spawn(process.env.CHROME,['--headless','--no-sandbox','--disable-dev-shm-usage',
    '--remote-debugging-port=0','--user-data-dir='+profile,'about:blank'],{stdio:'ignore'});
  async function until(check) {
    for (let i=0;i<300;++i) {
      const found=await check();
      if (found) return found;
      await sleep(100);
    }
    throw Error('Timed out on AMD64 guest UpDown');
  }
  const active=join(profile,'DevToolsActivePort');
  await until(()=>existsSync(active));
  const url='http://127.0.0.1:'+readFileSync(active,'utf8').split('\n')[0]+'/json';
  const pages=await (await fetch(url)).json();
  socket=new WebSocket(pages.find(page=>page.type==='page').webSocketDebuggerUrl);
  await new Promise((ok,bad)=>{socket.onopen=ok;socket.onerror=bad;});
  let seq=0;
  const requests=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data),complete=requests.get(reply.id);
    if (complete) {requests.delete(reply.id);complete(reply);}
  };
  const call=(method,params)=>new Promise((ok,bad)=>{
    const id=++seq;requests.set(id,reply=>reply.error?bad(reply.error):ok(reply.result));
    socket.send(JSON.stringify({id,method,params}));
  });
  const evaluate=async expression=>(await call('Runtime.evaluate',{expression,returnByValue:true})).result.value;
  const waitFor=async fn=>{
    try {
      return await until(async()=>{
        const status=await evaluate('window.updownResult');
        return status && (status.done || fn(status)) ? status : null;
      });
    } catch (error) {
      const state=await evaluate('JSON.stringify({result:window.updownResult,canvasSizes:[...document.querySelectorAll("canvas")].map(c=>[c.width,c.height])})');
      throw Error(error.message+': '+state);
    }
  };
  await call('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/'});
  if (mode) {
    const result=await waitFor(()=>false);
    if (mode==='--expect-no-send') assert.match(result.error ?? '',/Missing export SendMessageW in .*user32[.]dll/i);
    else assert.equal(result.code,40,JSON.stringify(result));
    assert.deepEqual(result.marks,[]);
    console.log('Expected negative: '+JSON.stringify(result));
  } else {
    const ready=await waitFor(s=>s.marks.includes('updown-ready'));
    assert(!ready.done,JSON.stringify(ready));
    const ink=[20,33,46,255],face=[247,249,251,255],edge=[105,116,124,255],gap=[231,234,237,255];
    assert.deepEqual(ready.pixels,[ink,face,ink,ink,face,ink,gap,edge]);
    async function click(side) {
      const pos=await evaluate(`(()=>{
        const canvas=document.querySelector(".execute-visible-child-fixture canvas");
        const r=canvas?.getBoundingClientRect();
        if(!r) return null;
        const x=r.left+(r.width*${side})/39,y=r.top+r.height/2;
        return document.elementFromPoint(x,y)===canvas ? {x,y} : null;
      })()`);
      assert(pos,'Actual child canvas pointer target');
      await call('Input.dispatchMouseEvent',{...pos,type:'mousePressed',button:'left',clickCount:1});
      await call('Input.dispatchMouseEvent',{...pos,type:'mouseReleased',button:'left',clickCount:1});
    }
    await click(33);
    assert((await waitFor(s=>s.marks.includes('accepted'))).marks.includes('accepted'));
    await click(4);
    assert((await waitFor(s=>s.marks.includes('vetoed'))).marks.includes('vetoed'));
    await click(19.5);
    await click(33);
    const result=await waitFor(()=>false);
    assert.equal(result.error,undefined,JSON.stringify(result));
    assert.equal(result.code,42,JSON.stringify(result));
    assert(result.closed,JSON.stringify(result));
    assert.deepEqual(result.marks,['updown-ready','accepted','vetoed','updown-closed']);
    console.log('PASS real browser UpDown range, arrows, click, parent veto and destroy');
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const exit=once(chrome,'exit'); chrome.kill();
    await Promise.race([exit,sleep(1500)]);
  }
  server?.close();
  rmSync(temp,{recursive:true,force:true,maxRetries:5,retryDelay:100});
}
