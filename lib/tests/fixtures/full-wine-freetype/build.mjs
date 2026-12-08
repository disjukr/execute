import assert from 'node:assert/strict';
import {mkdirSync,readFileSync,writeFileSync} from 'node:fs';
import {join,resolve} from 'node:path';
import {runCommand} from '../../../build-tools.js';
import {builtinExports} from '../../../process/builtins-pe.js';

const [directory,pinnedGdi,pinnedWin32u]=process.argv.slice(2);
assert(directory && pinnedGdi,
  'Usage: node lib/tests/fixtures/full-wine-freetype/build.mjs OUT PINNED_GDI32 [PINNED_WIN32U]');
const out=resolve(directory),zig=process.env.ZIG ?? 'zig';
const run=(...args)=>runCommand([zig,...args],out);
mkdirSync(out,{recursive:true});

function pe(bytes) {
  const nt=bytes.readUInt32LE(0x3c),optional=nt+24;
  assert.equal(bytes.readUInt16LE(nt+4),0x8664,'Require real AMD64 PE');
  assert.equal(bytes.readUInt16LE(optional),0x20b);
  const count=bytes.readUInt16LE(nt+6),headers=optional+bytes.readUInt16LE(nt+20);
  const dword=offset=>bytes.readUInt32LE(offset);
  function offset(rva) {
    for (let i=0;i<count;i++) {
      const section=headers+40*i,base=dword(section+12);
      if (rva>=base && rva-base<dword(section+16)) return dword(section+20)+(rva-base);
    }
    throw Error('Unmapped PE RVA');
  }
  function string(rva) {
    const first=offset(rva),end=bytes.indexOf(0,first);
    assert(end>first);
    return bytes.toString('ascii',first,end);
  }
  function directory(index) {return dword(optional+112+8*index);}
  return {offset,string,dword,directory,bytes};
}
function exportsOf(image) {
  const {directory,offset,dword,string,bytes}=image;
  const table=offset(directory(0)), result=new Map();
  const funcs=offset(dword(table+28)),names=offset(dword(table+32)),ords=offset(dword(table+36));
  for (let i=0;i<dword(table+24);i++) {
    const name=string(dword(names+4*i)),ordinal=bytes.readUInt16LE(ords+2*i);
    result.set(name,dword(funcs+4*ordinal));
  }
  return result;
}
function importsOf(image) {
  const {directory,offset,dword,string,bytes}=image,result=new Map();
  for (let entry=offset(directory(1));dword(entry);entry+=20) {
    const name=string(dword(entry+12)).toLowerCase(),list=[];
    for (let thunk=offset(dword(entry));bytes.readBigUInt64LE(thunk);thunk+=8) {
      const value=bytes.readBigUInt64LE(thunk);
      assert(value<0xffffffffn,'Require named PE imports');
      list.push(string(Number(value)+2));
    }
    result.set(name,list.sort());
  }
  return result;
}

const core=['AddFontMemResourceEx','RemoveFontMemResourceEx','CreateCompatibleDC','CreateFontIndirectW',
  'SelectObject','GetTextMetricsW','DeleteObject','DeleteDC'];
const outline=['GetTextFaceW','GetFontData','GetGlyphIndicesW','GetGlyphOutlineW','GetTextExtentPoint32W'];
const raster=['CreateDIBSection','SetBkMode','TextOutW'];
const gdiNames=[...core,...outline,...raster];
const pinnedExports=exportsOf(pe(readFileSync(pinnedGdi)));
for (const name of gdiNames)
  assert(pinnedExports.has(name),'Missing pinned Wine GDI export: '+name);
const win32uStubs={
  NtGdiAddFontMemResourceEx:0x1087,NtGdiRemoveFontMemResourceEx:0x125a,
  NtGdiHfontCreate:0x1233,NtGdiSelectFont:0x126e,NtGdiGetTextMetricsW:0x1229,
  NtGdiGetGlyphIndicesW:0x1204,NtGdiGetGlyphOutline:0x1206,NtGdiGetFontData:0x11fe,
  NtGdiGetTextFaceW:0x1228,NtGdiGetTextExtentExW:0x1227,NtGdiCreateCompatibleDC:0x10ae,
  NtGdiCreateDIBSection:0x10b0,NtGdiSelectBitmap:0x126b,NtGdiDeleteObjectApp:0x118f,
  NtGdiExtTextOutW:0x11c9,NtGdiWaitForTextReady:0x129c
};
if (pinnedWin32u) {
  const image=pe(readFileSync(pinnedWin32u));
  const symbols=exportsOf(image);
  for (const [name,service] of Object.entries(win32uStubs)) {
    assert(symbols.has(name),'Missing pinned Wine syscall export: '+name);
    const code=image.offset(symbols.get(name));
    assert.equal(image.dword(code),0xb8d18b4c,name+' prologue');
    assert.equal(image.dword(code+4),service,name+' service');
  }
}
for (const [dll,names] of [['kernel32',builtinExports('kernel32')],['gdi32',gdiNames]]) {
  writeFileSync(join(out,dll+'.def'),'LIBRARY '+dll+'.dll\nEXPORTS\n'+names.join('\n')+'\n');
  run('dlltool','-m','i386:x86-64','-d',dll+'.def','-l',dll+'.lib');
}
for (const [stage,name,expected] of [[1,'owned-metrics',core],[2,'outline',[...core,...outline]],
                                     [3,'raster',[...gdiNames]]]) {
  run('cc','-target','x86_64-windows-gnu','-O2','-ffreestanding','-fno-builtin','-Werror',
    '-DFONT_STAGE='+stage,'-c',join(import.meta.dirname,'probe.c'),'-o',name+'.obj');
  run('lld-link','/machine:x64','/subsystem:console','/entry:start','/fixed','/nodefaultlib',
      '/out:'+name+'.exe',name+'.obj','kernel32.lib','gdi32.lib');
  const imports=importsOf(pe(readFileSync(join(out,name+'.exe'))));
  assert.deepEqual([...imports.keys()].sort(),['gdi32.dll','kernel32.dll']);
  assert.deepEqual(imports.get('gdi32.dll'),[...expected].sort(),name+' uses only its exact GDI tier');
  console.log(name+': AMD64 stub/import check passed (not executed)');
}
