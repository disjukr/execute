import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';
import {resolve} from 'node:path';
import {fileURLToPath} from 'node:url';

// Exact ordered native regular IAT from audited Windows 11 Notepad 11.2609.11.0.
// A present binding is not proof of its runtime behavior or application startup.
export const nativeComdlg=[
  '#329','#16','#324','#335','#332','#328','#385','#336','#331','#386','#334',
  'CreatePropertySheetPageW','PropertySheetW','#412','#413','#410','#326','#323',
  '#322','#320','#388','#341','ImageList_Destroy','#338','ImageList_GetIconSize',
  'ImageList_Draw','CreateToolbarEx','#339','#236','InitCommonControlsEx',
];
export const nativeNotepad=['#410','#413'];
const intentionallyMissing=['#16','PropertySheetW','#341','CreateToolbarEx'];

export function capsuleCoverage(image, {notify=false,updown=false}={}) {
  const u16=p=>image.readUInt16LE(p),u32=p=>image.readUInt32LE(p);
  const pe=u32(0x3c),opt=pe+24,sections=opt+u16(pe+20);
  assert.equal(u16(pe+4),0x8664,'guest must be AMD64');
  assert.equal(u16(opt),0x20b,'expected PE32+');
  function raw(rva) {
    for (let i=0;i<u16(pe+6);++i) {
      const s=sections+i*40,d=rva-u32(s+12);
      if (d>=0 && d<u32(s+16)) return u32(s+20)+d;
    }
    throw Error('PE fixture RVA is not backed by file data: '+rva.toString(16));
  }
  function str(rva) {
    const p=raw(rva),end=image.indexOf(0,p);
    assert(end>=p);
    return image.toString('ascii',p,end);
  }
  const rva=u32(opt+112),end=rva+u32(opt+116),dir=raw(rva);
  assert.equal(str(u32(dir+12)).toLowerCase(),'comctl32.dll');
  const first=u32(dir+16),funcs=raw(u32(dir+28));
  const names=raw(u32(dir+32)),ordinals=raw(u32(dir+36));
  const code=new Map(),named=new Map();
  // Only these private ordinal wrappers intentionally forward to USER/GDI.
  const wrappers=new Map([[416,'user32.DrawTextExW'],[417,'gdi32.ExtTextOutW'],
    [420,'gdi32.GetTextExtentPoint32W'],[421,'gdi32.TextOutW']]);
  for (let i=0;i<u32(dir+20);++i) {
    const entry=u32(funcs+i*4);
    if (!entry) continue;
    if (entry>=rva && entry<end) {
      assert.equal(str(entry),wrappers.get(first+i),'Unexpected COMCTL forwarder at #'+(first+i));
      wrappers.delete(first+i);
      continue;
    }
    code.set('#'+(first+i),entry);
  }
  assert.equal(wrappers.size,0,'Missing private COMCTL wrappers');
  for (let i=0;i<u32(dir+24);++i) {
    const name=str(u32(names+i*4)),ordinal='#'+(first+u16(ordinals+i*2));
    assert(code.has(ordinal));
    named.set(name,ordinal);
  }
  for (const [ordinal,name] of [['#17','InitCommonControls'],['#410','SetWindowSubclass'],
    ['#411','GetWindowSubclass'],['#412','RemoveWindowSubclass'],['#413','DefSubclassProc']])
    assert.equal(named.get(name),ordinal,'same implementation by name and ordinal');
  for (const ordinal of ['#236','#320','#322','#323','#324','#326','#328','#329','#331',
    '#332','#334','#335','#336','#338','#339','#385','#386','#388'])
    assert(![...named.values()].includes(ordinal),ordinal+' is a NONAME ABI entry');
  if (notify) assert(code.has('#341') && ![...named.values()].includes('#341'),'#341 is a NONAME ABI entry');
  if (updown) {
    assert.equal(named.get('CreateUpDownControl'),'#16','same UpDown implementation by name and ordinal');
  }
  assert(Number(named.get('InitCommonControlsEx')?.slice(1))>=1000,'exact named bootstrap in fixture band');
  const available=symbol=>code.has(symbol)||named.has(symbol);
  const comdlgMissing=nativeComdlg.filter(s=>!available(s)),notepadMissing=nativeNotepad.filter(s=>!available(s));
  assert.deepEqual(comdlgMissing,intentionallyMissing.filter(symbol=>(!notify || symbol!=='#341') &&
    (!updown || symbol!=='#16')));
  assert.deepEqual(notepadMissing,[]);
  return {sha256:createHash('sha256').update(image).digest('hex'),
    directNotepad:{provided:nativeNotepad.length-notepadMissing.length,total:nativeNotepad.length,missing:notepadMissing},
    nativeComdlg:{provided:nativeComdlg.length-comdlgMissing.length,total:nativeComdlg.length,missing:comdlgMissing}};
}

if (process.argv[2] && fileURLToPath(import.meta.url)===resolve(process.argv[1])) {
  const mode=process.argv[3];
  assert(process.argv.length<=4 && (!mode || ['--notify','--notify-alpha','--updown','--updown-notify'].includes(mode)),
    'Usage: coverage.mjs COMCTL_PE [--notify | --notify-alpha | --updown | --updown-notify]');
  console.log(JSON.stringify(capsuleCoverage(readFileSync(process.argv[2]),{notify:mode==='--notify' || mode==='--notify-alpha' || mode==='--updown-notify',
    updown:mode==='--updown' || mode==='--updown-notify'}),null,2));
}
