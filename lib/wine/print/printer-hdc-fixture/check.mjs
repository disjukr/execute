import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { runInThisContext } from 'node:vm';
import { runCommand } from '../../../build-tools.js';

const [runtime, fixture] = process.argv.slice(2);
assert(runtime && fixture,'usage: node check.mjs BUILD GDI32_FIXTURE_DLL');
const assets=name=>readFileSync(join(runtime,'assets',name));
const dir=mkdtempSync(join(tmpdir(),'execute-printer-hdc-fixture-'));
const zig=(...args)=>runCommand([process.env.ZIG ?? 'zig',...args],dir);
try {
  for (const [dll, exports] of Object.entries({
    kernel32:'ExitProcess',
    gdi32:'CreateFixturePrinterDC CreateCompatibleDC CreateDIBSection SelectObject DeleteObject ' +
      'DeleteDC GetDeviceCaps GetClipBox SetPixel GetPixel',
  })) {
    writeFileSync(join(dir,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+exports.replaceAll(' ','\n')+'\n');
    zig('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  zig('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
    '-c',join(import.meta.dirname,'probe.c'),'-o','probe.obj');
  zig('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
    '/out:probe.exe','probe.obj','kernel32.lib','gdi32.lib');
  const run=runInThisContext(['process-services.js','pe.js','api-set-schema.js','run.js']
    .map(name=>assets(name).toString().replaceAll('export function ','function ')).join('\n')+'\nrunExecutable');
  const module=new WebAssembly.Module(assets('process.wasm'));
  const exe=readFileSync(join(dir,'probe.exe'));
  const launch=gdi=>run(module,exe,()=>{},{libraries:{'gdi32.dll':gdi,'kernelbase.dll':assets('kernelbase.dll')}});
  assert.throws(()=>launch(assets('gdi32.dll')),/Missing export CreateFixturePrinterDC in gdi32\.dll/i);
  assert.equal(launch(readFileSync(fixture)),42,'authored AMD64 private printer HDC checks');
  console.log('AMD64 guest private HDC: independent profile caps, memory DIB control, no printer raster, and stale numeric generation rejected; ordinary constructor missing as expected.');
} finally {
  rmSync(dir,{recursive:true,force:true});
}
