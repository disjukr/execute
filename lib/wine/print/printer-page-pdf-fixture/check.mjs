import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { runInThisContext } from 'node:vm';
import { runCommand } from '../../../build-tools.js';

const [runtime, fixture, contextPath = join(import.meta.dirname,'../profile-raster-context.mjs')] =
  process.argv.slice(2);
assert(runtime && fixture, 'usage: node check.mjs BUILD OPT_IN_GDI_DLL [PRINT_PROFILE_MODULE]');
const {createProfileRasterContext}=await import(pathToFileURL(resolve(contextPath)).href);
const assets=name=>readFileSync(join(runtime,'assets',name));
const tmp=mkdtempSync(join(tmpdir(),'execute-printer-page-pdf-'));
const zig=(...args)=>runCommand([process.env.ZIG ?? 'zig',...args],tmp);
const names=['C:\\Fixtures\\private-print-page-one.bin','C:\\Fixtures\\private-print-page-two.bin'];
const size=20+13*18*4;

function transaction() {
  let staged=[], published, aborted;
  return {
    writer:{
      async write(bytes) {staged.push(Buffer.from(bytes));},
      async close() {published=Buffer.concat(staged); staged=[];},
      async abort(reason) {aborted=reason; staged=[];},
    },
    state:()=>({published,aborted,staged:staged.length}),
  };
}

function verifyPage(pdf, page, color, inkY, clearY) {
  const ppm=execFileSync('pdftoppm',['-r','72','-f',String(page),'-l',String(page),'-'],{input:pdf});
  const header=Buffer.from('P6\n72 108\n255\n');
  assert.deepEqual(ppm.subarray(0,header.length),header);
  function pixel(x,y) {
    const i=header.length+(Math.floor((y+0.5)*4.5)*72+Math.floor((x+0.5)*4))*3;
    return [...ppm.subarray(i,i+3)];
  }
  assert.deepEqual(pixel(8,inkY),color);
  for (const [x,y] of [[8,clearY],[4,inkY],[16,inkY],[8,1],[8,23]]) {
    assert.deepEqual(pixel(x,y),[255,255,255]);
  }
}

async function stage(ctx, doc, packet) {
  const page=await ctx.beginPage(doc), layout=ctx.layout;
  const meta=new DataView(packet.buffer,packet.byteOffset,20);
  const [w,h,stride,xdpi,ydpi]=[0,4,8,12,16].map(offset=>meta.getUint32(offset,true));
  assert.deepEqual([w,h,xdpi,ydpi],[
    layout.printable.right-layout.printable.left,layout.printable.bottom-layout.printable.top,
    layout.xDpi,layout.yDpi,
  ]);
  assert.equal(stride,page.stride);
  assert.equal(page.pixels.length,packet.length-20);
  page.pixels.set(packet.subarray(20));
  await ctx.endPage(doc,page.page);
}

try {
  for (const [dll, names] of Object.entries({
    kernel32:'ExitProcess CreateFileW WriteFile CloseHandle',
    gdi32:'CreateFixturePrinterDC BeginFixturePrinterPage EndFixturePrinterPage GetPixel ' +
      'GetDeviceCaps PatBlt SelectClipRgn IntersectClipRect SelectObject CreateSolidBrush DeleteObject DeleteDC',
  })) {
    writeFileSync(join(tmp,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+names.replaceAll(' ','\n')+'\n');
    zig('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
  }
  zig('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
    '-c',join(import.meta.dirname,'probe.c'),'-o','probe.obj');
  zig('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
    '/out:probe.exe','probe.obj','kernel32.lib','gdi32.lib');
  const run=runInThisContext(['process-services.js','pe.js','api-set-schema.js','run.js']
    .map(name=>assets(name).toString().replaceAll('export function ','function ')).join('\n')+'\nrunExecutable');
  const module=new WebAssembly.Module(assets('process.wasm')), exe=readFileSync(join(tmp,'probe.exe'));
  const launch=(gdi,request)=>run(module,exe,()=>{},{
    libraries:{'gdi32.dll':gdi,'kernelbase.dll':assets('kernelbase.dll')},request,
  });
  assert.throws(()=>launch(assets('gdi32.dll')),
    /Missing export (?:CreateFixturePrinterDC|BeginFixturePrinterPage|EndFixturePrinterPage) in gdi32\.dll/i);
  let active, n=0;
  const receipts=[];
  assert.equal(launch(readFileSync(fixture),q=>{
    switch(q.op) {
      case 7: return {status:0,values:[q.timeout]}; // Existing process termination receipt.
      case 'libraryOpen': return {status:2};
      case 'fileOpen':
        assert.equal(q.path,names[n]); assert.equal(q.mode,1); assert.equal(active,undefined);
        active={handle:0x40000001+4*n};
        return {status:0,values:[active.handle]};
      case 'fileWrite':
        assert.equal(q.handle,active?.handle); assert.equal(q.bytes.length,size);
        assert.equal(active.copy,undefined);
        active.copy=Uint8Array.from(q.bytes);
        return {status:0,values:[q.bytes.length]};
      case 'fileClose':
        assert.equal(q.handle,active?.handle); assert.ok(active.copy);
        receipts.push(active.copy); active=undefined; n++;
        return {status:0};
      default: throw Error('Unexpected test request: '+q.op);
    }
  }),42,'authored real private printer HDC control');
  assert.equal(n,2);
  const ctx=createProfileRasterContext({
    paperWidthTenthMm:254,paperHeightTenthMm:381,margins:{left:42,top:63,right:28,bottom:32},
    xDpi:18,yDpi:16,
  });
  const out=transaction(), good=ctx.beginDocument(out.writer);
  for (const receipt of receipts) {
    await stage(ctx,good,receipt);
    assert.ok(out.state().staged>0);
    assert.equal(out.state().published,undefined);
  }
  const summary=await ctx.endDocument(good), pdf=out.state().published;
  assert.deepEqual(summary,{pages:2,bytes:pdf.length});
  const meta=execFileSync('pdfinfo',['-'],{input:pdf,encoding:'utf8'});
  assert.match(meta,/^Pages:\s+2$/m);
  assert.match(meta,/^Page size:\s+72 x 108 pts/m);
  verifyPage(pdf,1,[0,0,255],8,16);
  verifyPage(pdf,2,[255,0,0],16,8);
  const canceled=transaction(), bad=ctx.beginDocument(canceled.writer);
  await stage(ctx,bad,receipts[0]);
  assert.ok(canceled.state().staged>0);
  const reason=new Error('canceled after staging actual printer raster');
  await ctx.abortDocument(bad,reason);
  assert.deepEqual(canceled.state(),{published:undefined,aborted:reason,staged:0});
  console.log('Real AMD64 private printer HDC pages produced two decoded PDF pages; exact colored/clipped pixels, no publication before finish, and aborted staged guest pixels discarded.');
} finally {
  rmSync(tmp,{recursive:true,force:true});
}
