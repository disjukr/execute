import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { Worker } from 'node:worker_threads';
import { buildBuiltins } from '../../../process/builtins-pe.js';
import { runCommand } from '../../../build-tools.js';
import { overlays } from './overlay.mjs';

const [runtime,gdi,wine]=process.argv.slice(2);
assert(runtime && gdi && wine,'usage: node check.mjs BUILD OPT_IN_GDI_DLL PINNED_WINE');
const dir=mkdtempSync(join(tmpdir(),'execute-worker-page-'));
const assets=join(dir,'assets'),build=join(dir,'build');
const zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],build);
const exactPe='c5064d3fcd494e36cbe1ad5b690408ea9f6489c5937d6be13c2ad468618fa95d';
const exactGdi='a5c217c498bb4b7f53147d71d27b37fa433140a8367719717e8713c522585085';
const sum=bytes=>createHash('sha256').update(bytes).digest('hex');
const fixturePath='C:\\Fixtures\\private-print-worker-page.exe';

function assemble() {
  buildBuiltins(zig,resolve(wine),build);
  for (const [name,exports] of Object.entries({
    kernel32:'ExitProcess',
    gdi32:'CreateFixturePrinterDC BeginFixturePrinterPage EndFixturePrinterPage DeleteDC ' +
      'CreateSolidBrush SelectObject DeleteObject GetPixel GetDeviceCaps IntersectClipRect PatBlt',
  })) {
    writeFileSync(join(build,name+'.def'),'LIBRARY '+name+'.dll\nEXPORTS\n'+exports.replaceAll(' ','\n')+'\n');
    run('dlltool','-m','i386:x86-64','-d',name+'.def','-l',name+'.lib');
  }
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
    '-c',join(import.meta.dirname,'probe.c'),'-o','probe.obj');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
    '/timestamp:0','/out:probe.exe','probe.obj','kernel32.lib','gdi32.lib','guest-gui.obj');
  return readFileSync(join(build,'probe.exe'));
}

async function launch({module,exe,dll,authorized}) {
  const worker=new Worker(new URL('./node-worker.mjs',import.meta.url),{
    workerData:{directory:assets,entry:'server-worker.js'},
  });
  let timer;
  try {
    return await new Promise((resolve,reject)=>{
      let root,received;
      timer=setTimeout(()=>reject(Error('Private printer worker fixture timed out')),10000);
      worker.on('error',reject);
      worker.on('message',message=>{
        switch (message.kind) {
          case 'privatePrintResult': received=message;break;
          case 'root': root=message;break;
          case 'drained': resolve({root,received});break;
          case 'processStarted':case 'processClosed':break;
          default: reject(Error('Unexpected test/host request '+message.kind));
        }
      });
      worker.postMessage({module,path:fixturePath,filesystemFirst:[],files:{
        [fixturePath]:exe,'gdi32.dll':dll,'kernelbase.dll':readFileSync(join(assets,'kernelbase.dll')),
      },...(authorized ? {privatePrintFixture:authorized} : {})});
    });
  } finally {
    clearTimeout(timer);
    await worker.terminate();
  }
}

try {
  mkdirSync(build,{recursive:true});
  const dll=readFileSync(gdi);
  assert.equal(sum(dll),exactGdi,'Use the exact verified opt-in printer page DLL');
  cpSync(join(runtime,'assets'),assets,{recursive:true});
  const read=name=>readFileSync(join(assets,name),'utf8');
  const {run:privateRun,processWorker,serverWorker}=overlays({
    run:read('run.js'),processWorker:read('process-worker.js'),serverWorker:read('server-worker.js'),
  });
  for (const [name,text] of [['run.js',privateRun],['process-worker.js',processWorker],['server-worker.js',serverWorker]]) {
    writeFileSync(join(assets,name),text);
  }
  cpSync(join(import.meta.dirname,'broker.mjs'),join(assets,'fixture-print-broker.mjs'));
  mkdirSync(join(assets,'print-profile'));
  for (const name of ['profile-raster-context.mjs','page-surface.mjs','raster-document.mjs','raster-pdf.mjs']) {
    cpSync(join(import.meta.dirname,'..',name),join(assets,'print-profile',name));
  }
  const exe=assemble();
  assert.equal(sum(exe),exactPe,'Use the pinned Zig, Wine and private thunk mapping for the authored PE');
  const module=new WebAssembly.Module(readFileSync(join(assets,'process.wasm')));
  const base={module,exe,dll};
  const off=await launch(base);
  assert.deepEqual([off.root?.code,off.received],[43,undefined],JSON.stringify(off.root));
  const bad=await launch({...base,authorized:{sha:'0'.repeat(64),action:'finish'}});
  assert.deepEqual([bad.root?.code,bad.received],[43,undefined],JSON.stringify(bad.root));
  const yes=await launch({...base,authorized:{sha:exactPe,action:'finish'}});
  assert.equal(yes.root?.code,42,JSON.stringify(yes.root));
  assert.ok(yes.received?.stagedOnly && !yes.received.aborted && yes.received.pdf instanceof Uint8Array);
  const pdf=Buffer.from(yes.received.pdf);
  const meta=execFileSync('pdfinfo',['-'],{input:pdf,encoding:'utf8'});
  assert.match(meta,/^Pages:\s+1$/m);
  assert.match(meta,/^Page size:\s+72 x 108 pts/m);
  const ppm=execFileSync('pdftoppm',['-r','72','-f','1','-l','1','-'],{input:pdf});
  const header=Buffer.from('P6\n72 108\n255\n');
  assert.deepEqual(ppm.subarray(0,header.length),header);
  const pixel=(x,y)=>[...ppm.subarray(header.length+(y*72+x)*3,header.length+(y*72+x)*3+3)];
  assert.deepEqual(pixel(30,40),[0,0,255]);
  assert.deepEqual(pixel(12,40),[255,255,255]);
  assert.deepEqual(pixel(30,70),[255,255,255]);
  const cancel=await launch({...base,authorized:{sha:exactPe,action:'abort'}});
  assert.equal(cancel.root?.code,42,JSON.stringify(cancel.root));
  assert.deepEqual(cancel.received,{kind:'privatePrintResult',stagedOnly:true,aborted:true,pdf:null});
  console.log('Authored exact AMD64 PE SHA-256:',exactPe);
  console.log('Real Node Execute process/broker workers: one private GDI raster, decoded PDF, precommit abort, disabled and wrong-digest controls passed.');
} finally {
  rmSync(dir,{recursive:true,force:true});
}
