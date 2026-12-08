import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createReadStream,existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {extname,join,resolve,sep} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {runCommand} from '../../../build-tools.js';
import {buildBuiltins,builtinExports,services} from '../../../process/builtins-pe.js';
import {buildGui} from '../../../wine/dlls/build.js';

assert(process.argv[2],'Usage: node lib/tests/fixtures/font-session-hydration/check.mjs BUILD');
const dir=resolve(process.argv[2]),here=import.meta.dirname;
const temp=mkdtempSync(join(tmpdir(),'execute-font-hydration-'));
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],temp);
let server,chrome,socket,chromeDone;
try {
  const wine=resolve(here,'../../../../vendor/wine');
  buildBuiltins(zig,wine,temp);
  for (const dll of Object.keys(services)) {
    writeFileSync(join(temp,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+builtinExports(dll).join('\n')+'\n');
    run('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  // Reuse the exact compact GDI generated Wine fragments and imports.
  // Only the isolated GDI compile/DEF are substituted, never repo sources
  // or any outputs/styles/assets used by the production runtime.
  const gdiSource=resolve(here,'../../../wine/dlls/gdi32.c');
  const def=join(temp,'gdi-test.def');
  writeFileSync(def,readFileSync(resolve(here,'../../../wine/dlls/gdi32.def'),'utf8')+
    '\nFixtureHydrateFontCatalog\nFixtureDropFontCatalog\n');
  const shim=join(temp,'zig-test-overlay');
  writeFileSync(shim,`#!${process.execPath}
const {execFileSync}=require('node:child_process');
const args=process.argv.slice(2);
const gdi=args.indexOf(${JSON.stringify(gdiSource)});
if(args[0]==='cc' && gdi>=0) args[gdi]=${JSON.stringify(join(here,'overlay.c'))};
if(args[0]==='lld-link' && args.includes('/out:gdi32.dll')) {
  const index=args.findIndex(arg=>arg.startsWith('/def:'));
  if(index<0) throw Error('Missing compact GDI definition');
  args[index]='/def:'+ ${JSON.stringify(def)};
}
execFileSync(${JSON.stringify(zig)},args,{stdio:'inherit'});
`,{mode:0o700});
  buildGui(shim,wine,temp,temp);
  const ordinaryGdi=readFileSync(join(dir,'assets','gdi32.dll'));
  const fixtureGdi=readFileSync(join(temp,'gdi32.dll'));
  for (const name of ['FixtureHydrateFontCatalog','FixtureDropFontCatalog']) {
    const symbol=Buffer.from(name+'\0');
    assert(!ordinaryGdi.includes(symbol),'Test entry leaked into the standard compact GDI');
    assert(fixtureGdi.includes(symbol),'Missing entry in the isolated compact GDI test overlay');
  }

  for (const role of ['controller','consumer']) {
    run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
      '-D'+role.toUpperCase(),'-c',join(here,'guest.c'),'-o',role+'.obj');
    run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
      '/out:'+role+'.exe',role+'.obj','kernel32.lib','gdi32.lib');
  }
  server=createServer((req,res)=>{
    const url=new URL(req.url,'http://localhost');
    const generated={'/controller.exe':'controller.exe','/consumer.exe':'consumer.exe','/overlay-gdi32.dll':'gdi32.dll'};
    const authored={'/':'scenario.html','/private.ttf':'private.ttf','/peer.ttf':'peer.ttf'};
    const runtime=resolve(dir,'.'+url.pathname);
    const file=generated[url.pathname] ? join(temp,generated[url.pathname]) :
      authored[url.pathname] ? join(here,authored[url.pathname]) : runtime;
    if ((file===runtime && !runtime.startsWith(dir+sep)) || !existsSync(file))
      return res.writeHead(404).end();
    res.writeHead(200,{
      'Content-Type':{'.html':'text/html','.js':'text/javascript','.wasm':'application/wasm'}[extname(file)] ??
        'application/octet-stream',
      'Cross-Origin-Opener-Policy':'same-origin',
      'Cross-Origin-Embedder-Policy':'require-corp'
    });
    createReadStream(file).pipe(res);
  });
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const profile=join(temp,'profile');
  chrome=spawn(process.env.CHROME ?? 'google-chrome',
    ['--headless=new','--remote-debugging-port=0','--user-data-dir='+profile,'--no-first-run','about:blank'],
    {stdio:'ignore'});
  let launchError;
  chromeDone=new Promise(resolve=>{
    chrome.once('error',error=>{launchError=error;resolve();});
    chrome.once('exit',resolve);
  });
  async function until(check) {
    for (let i=0;i<300;i++) {
      if (launchError) throw launchError;
      const result=await check();
      if (result) return result;
      await delay(100);
    }
    throw Error('Timed out: '+check);
  }
  const portFile=join(profile,'DevToolsActivePort');
  await until(()=>existsSync(portFile));
  const port=readFileSync(portFile,'utf8').split('\n')[0];
  const pages=await (await fetch('http://127.0.0.1:'+port+'/json')).json();
  socket=new WebSocket(pages.find(page=>page.type==='page').webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{
    socket.addEventListener('open',resolve,{once:true});
    socket.addEventListener('error',reject,{once:true});
  });
  const pending=new Map();
  let seq=0;
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    const complete=pending.get(message.id);
    if (complete) {pending.delete(message.id);complete(message);}
  };
  async function call(method,params) {
    const id=++seq;
    const reply=new Promise(resolve=>pending.set(id,resolve));
    socket.send(JSON.stringify({id,method,params}));
    const message=await reply;
    if (message.error) throw Error(message.error.message);
    return message.result;
  }
  await call('Page.navigate',{url:'http://127.0.0.1:'+server.address().port+'/'});
  const result=await until(async()=>{
    const value=await call('Runtime.evaluate',{
      expression:"document.querySelector('#status')?.textContent",
      returnByValue:true
    });
    const text=value.result.value;
    return text && text!=='Running' ? text : undefined;
  });
  assert.equal(result,JSON.stringify(['ready','lost nothing']));
  console.log('AMD64 compact GDI session hydration: atomic commit/rollback, late guest, repeat, isolation, and selected-face teardown passed');
} finally {
  socket?.close();
  chrome?.kill();
  if (chromeDone) await chromeDone;
  if (server) await new Promise(resolve=>server.close(resolve));
  rmSync(temp,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
