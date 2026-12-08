import { createHash } from "node:crypto";

// Fixture-only augmentation of an unsigned x64 Wine GDI32 PE. Preserve every
// preexisting export name, ordinal and target and append only two forwarders.
// No existing executable section is changed.
const dpiExports=["CreateDPIScaledDIBSection","GetDCDpiScaleValue"];
const forwardModule="execute-wine-gdi-dpi";

function parse(image) {
  const u16=p=>image.readUInt16LE(p),u32=p=>image.readUInt32LE(p);
  const pe=u32(0x3c),opt=pe+24,n=u16(pe+6),sections=opt+u16(pe+20);
  if (u16(0)!==0x5a4d || u32(pe)!==0x4550 || u16(pe+4)!==0x8664 ||
      u16(opt)!==0x20b || u32(opt+108)<5 || u32(opt+144) || u32(opt+148))
    throw Error("Expected an unsigned AMD64 Wine PE");
  function fileOffset(rva,len) {
    for (let i=0;i<n;++i) {
      const s=sections+40*i,offset=rva-u32(s+12);
      const size=u32(s+16),raw=u32(s+20);
      if (offset>=0 && offset<=size && len<=size-offset && raw+offset+len<=image.length)
        return raw+offset;
    }
    throw Error("Export data outside original PE sections");
  }
  function readName(rva) {
    const start=fileOffset(rva,1),end=image.indexOf(0,start);
    if (end<start || end-start>1024 || fileOffset(rva,end-start+1)!==start)
      throw Error("Invalid export string");
    return image.toString("ascii",start,end);
  }
  const exp=u32(opt+112),length=u32(opt+116),d=fileOffset(exp,40);
  const base=u32(d+16),count=u32(d+20),nameCount=u32(d+24);
  if (!count || count+2>0xffff || nameCount>count)
    throw Error("Unexpected GDI32 export count");
  const f=fileOffset(u32(d+28),count*4),namesOff=fileOffset(u32(d+32),nameCount*4),
    ordsOff=fileOffset(u32(d+36),nameCount*2);
  const functions=Array.from({length:count},(_,i)=>{
    const target=u32(f+i*4);
    return target>=exp && target<exp+length ? readName(target) : target;
  });
  const names=Array.from({length:nameCount},(_,i)=>{
    const idx=u16(ordsOff+i*2);
    if (idx>=count) throw Error("Invalid original export ordinal");
    return [readName(u32(namesOff+i*4)),idx];
  });
  return {pe,opt,n,sections,exp,d,base,module:readName(u32(d+12)),functions,names,fileOffset};
}

export function addWineGdiDpiExports(original) {
  if (original.subarray(0x40,0x50).toString()!=="Wine builtin DLL")
    throw Error("Expected a pinned Wine image, never a Windows DLL");
  const old=parse(original);
  if (old.module.toLowerCase()!=="gdi32.dll" || dpiExports.some(name=>old.names.some(([n])=>n===name)))
    throw Error("Expected full Wine GDI32 without DPI additions");
  const get=p=>original.readUInt32LE(p);
  function align(n,a) {
    if (!a || (a&(a-1)) || a>65536) throw Error("Invalid PE alignment");
    return Math.ceil(n/a)*a;
  }
  const {opt}=old,sectionAlign=get(opt+32),fileAlign=get(opt+36);
  const va=align(get(opt+56),sectionAlign),raw=align(original.length,fileAlign);
  const newSect=old.sections+40*old.n;
  if (newSect+40>get(opt+60) || original.subarray(newSect,newSect+40).some(n=>n))
    throw Error("No unused PE section-header slot for the opt-in export table");
  const fn=[...old.functions,...dpiExports.map(name=>forwardModule+"."+name)];
  const names=[...old.names,...dpiExports.map((name,i)=>[name,old.functions.length+i])]
    .sort(([a],[b])=>a<b ? -1 : a>b ? 1 : 0);
  const fnStart=40,nameStart=fnStart+fn.length*4,ordStart=nameStart+names.length*4;
  const stringsStart=ordStart+names.length*2;
  const strings=[],interned=new Map();
  let size=stringsStart;
  function intern(name) {
    if (interned.has(name)) return interned.get(name);
    const ptr=va+size,buf=Buffer.from(name+"\0","ascii");
    interned.set(name,ptr);strings.push(buf);size+=buf.length;
    return ptr;
  }
  const module=intern(old.module);
  const fns=fn.map(target=>typeof target==="string" ? intern(target) : target);
  const namePointers=names.map(([name])=>intern(name));
  const rawSize=align(size,fileAlign),overlay=Buffer.alloc(raw+rawSize);
  original.copy(overlay);
  const data=overlay.subarray(raw,raw+size);
  original.copy(data,0,old.d,old.d+40);
  for (const [p,value] of [[12,module],[20,fn.length],[24,names.length],[28,va+fnStart],
      [32,va+nameStart],[36,va+ordStart]]) data.writeUInt32LE(value,p);
  fns.forEach((target,i)=>data.writeUInt32LE(target,fnStart+i*4));
  names.forEach(([,ordinal],i)=>{
    data.writeUInt32LE(namePointers[i],nameStart+i*4);data.writeUInt16LE(ordinal,ordStart+i*2);
  });
  Buffer.concat(strings).copy(data,stringsStart);
  overlay.write(".egdix",newSect,6,"ascii");
  for (const [p,value] of [[8,size],[12,va],[16,rawSize],[20,raw],[36,0x40000040]])
    overlay.writeUInt32LE(value,newSect+p);
  overlay.writeUInt16LE(old.n+1,old.pe+6);
  for (const [p,value] of [[8,get(opt+8)+rawSize],[56,align(va+size,sectionAlign)],
      [64,0],[112,va],[116,size]]) overlay.writeUInt32LE(value,opt+p);

  const after=parse(overlay),afterNames=new Map(after.names);
  if (after.base!==old.base || after.names.length!==old.names.length+2 ||
      after.functions.length!==old.functions.length+2 ||
      old.names.some(([name,ordinal])=>afterNames.get(name)!==ordinal) ||
      old.functions.some((target,i)=>after.functions[i]!==target) ||
      dpiExports.some((name,i)=>afterNames.get(name)!==old.functions.length+i ||
        after.functions[old.functions.length+i]!==forwardModule+"."+name))
    throw Error("DPI augmentation changed an existing Wine GDI32 export");
  return overlay;
}

// The sole accepted PE is the actual locally built pinned Wine image used
// by the fixture. Wine's lazily initialized BIDI debug channels start with
// 0xff. No logging setup is installed in this isolated run; apply ordinary
// non-tracing FIXME+ERR policy to those two verified .data objects only.
// Instructions, runtime markers, import/export bytes, and the original
// image given to the DPI artifact handoff are all untouched.
export function configurePinnedWineBidiTrace(original) {
  const expected="85499663dbfcd7d05c702f2836e75aff4143c81f794ea624370c47e5382726fa";
  if (createHash("sha256").update(original).digest("hex")!==expected)
    throw Error("Unverified Wine GDI BIDI debug channel offsets");
  const image=Buffer.from(original), parsed=parse(original);
  const u32=p=>original.readUInt32LE(p);
  const symbols=u32(parsed.pe+12),count=u32(parsed.pe+16),strings=symbols+18*count;
  const stringsEnd=strings+u32(strings), offsets=[];
  if (!(symbols>0 && count>0 && stringsEnd<=original.length)) throw Error("Invalid COFF symbol table");
  for (let i=0;i<count;) {
    const p=symbols+18*i;
    i+=1+original[p+17];
    if (u32(p)) continue;
    const nameStart=strings+u32(p+4);
    if (nameStart<strings+4 || nameStart>=stringsEnd) throw Error("Invalid COFF symbol name");
    const end=original.indexOf(0,nameStart);
    if (end<0 || end>=stringsEnd) throw Error("Unterminated COFF symbol name");
    if (original.toString("ascii",nameStart,end)!=="__wine_dbch_bidi") continue;
    const index=original.readInt16LE(p+12)-1;
    if (index<0 || index>=parsed.n || original[p+16]!==3) throw Error("Expected static Wine data symbol");
    const section=parsed.sections+40*index;
    if (original.toString("ascii",section,section+5)!==".data" || !(u32(section+36)&0x80000000) ||
        (u32(section+36)&0x20000000)) throw Error("Invalid Wine debug data section");
    const rva=u32(section+12)+u32(p+8),raw=parsed.fileOffset(rva,16);
    if (original[raw]!==0xff || original.toString("ascii",raw+1,raw+5)!=="bidi" ||
        original.subarray(raw+5,raw+16).some(n=>n)) throw Error("Invalid Wine debug channel record");
    offsets.push(rva);
    image[raw]=0x03; // Wine's FIXME|ERR; TRACE and lazy-init bits are off.
  }
  if (offsets.sort((a,b)=>a-b).join(",")!==[0x502e0,0x502f0].join(","))
    throw Error("Unexpected pinned BIDI debug channel RVAs");
  return image;
}

// The fixture's trap DLL has to export the normal bundled Kernel32 Worker
// APIs too. Copy only exact checked thunks from this Wasm build, not guessed
// gate numbers, host functions, or returning success for any unused APIs.
export function readWorkerKernelThunks(module,names,{fontHeap=false}={}) {
  const memory=new WebAssembly.Memory({address:"i64",initial:256n,maximum:262144n,shared:true});
  const browser=Object.fromEntries(WebAssembly.Module.imports(module).map(({name,kind})=>[
    name,kind==="memory" ? memory : ()=>{throw Error("Unexpected import while reading bundled DLL: "+name);},
  ]));
  const core=new WebAssembly.Instance(module,{browser}).exports;
  core.initializeProcessMemory();
  function getThunks(index,expected,mapping) {
    const bytes=Buffer.from(core.memory.buffer,Number(core.builtinImage(index)),core.builtinSize(index));
    const pe=parse(bytes),exportsByName=new Map(pe.names);
    if (pe.module.toLowerCase()!==expected) throw Error("Expected bundled "+expected);
    return Object.entries(mapping).map(([name,source])=>{
      const rva=pe.functions[exportsByName.get(source)];
      if (typeof rva!=="number" || !rva) throw Error("Expected bundled gate "+source);
      const offset=pe.fileOffset(rva,12),code=bytes.subarray(offset,offset+12);
      if (code[0]!==0x48 || code[1]!==0xb8 || code[10]!==0xff || code[11]!==0xe0)
        throw Error("Expected bundled absolute-jump gate "+source);
      return `.globl ${name}\n${name}:\n.byte ${Array.from(code).join(",")}\n`;
    }).join("");
  }
  const thunks=getThunks(1,"kernel32.dll",Object.fromEntries(names.map(name=>[name,name])));
  if (!fontHeap) return thunks;

  // Keep the full Wine BIDI implementation. Its two imported heap calls
  // invoke Execute's existing process heap, not the native NTDLL PE's
  // private heap layout and not a pretend allocator.
  return thunks+getThunks(2,"ntdll.dll",{HeapAlloc:"RtlAllocateHeap",HeapFree:"RtlFreeHeap"});
}
