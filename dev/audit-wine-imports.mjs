// Print one row per guest import. Wine spec entries locate candidates;
// reviewing the implementation and its dependencies determines portability.
import { existsSync, readFileSync, readdirSync } from "node:fs";
import { basename, join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { amd64DeferredLibraries, amd64Libraries } from "../lib/browser/amd64-libraries.js";
import { wineSpec } from "../lib/wine/spec.js";
import { builtinExports } from "../lib/process/builtins-pe.js";

const {values, positionals} = parseArgs({allowPositionals:true, options:{
  assets:{type:"string"}, provider:{type:"string",multiple:true}, registry:{type:"boolean"}, i386:{type:"boolean"},
  d3d11:{type:"boolean"},
  "all-exports":{type:"boolean"}, "by-dll":{type:"boolean"}, "all-wine":{type:"boolean"},
  "comctl32-v6":{type:"boolean"},
}});
const summary=values["by-dll"] || (values["all-wine"] && !values["all-exports"]);
if (!positionals.length && !values["all-exports"] && !summary)
  throw Error("Usage: node dev/audit-wine-imports.mjs [--i386 | --d3d11] [--assets DIR] [--provider DLL]... [--comctl32-v6] [--all-exports] [--by-dll] [--all-wine] [IMAGE...]");
if (((summary && values["all-exports"]) || values["all-wine"]) && positionals.length)
  throw Error("Summarize Wine exports and application imports separately");
if (values["all-wine"] && values["comctl32-v6"])
  throw Error("--all-wine already includes separate comctl32 and comctl32_v6 specifications");
const root=resolve(import.meta.dirname,".."), wine=join(root,"vendor/wine/dlls");
const assets=values.assets ?? join(root,"lib/dist/assets");

const x86=values.i386;
function image(file) {
  const data=readFileSync(file);
  const u16=p=>data.readUInt16LE(p), u32=p=>data.readUInt32LE(p);
  const pe=u32(60), opt=pe+24, sections=opt+u16(pe+20);
  if (u16(0)!==0x5a4d || u32(pe)!==0x4550 ||
      u16(pe+4)!==(x86 ? 0x14c : 0x8664) || u16(opt)!==(x86 ? 0x10b : 0x20b))
    throw Error("Expected "+(x86 ? "i386" : "AMD64")+" PE: "+file);
  function offset(rva,code=false) {
    for (let i=0;i<u16(pe+6);i++) {
      const s=sections+40*i, delta=rva-u32(s+12);
      if (delta>=0 && delta<u32(s+16)) {
        if (code && !(u32(s+36)&0x20000000)) return;
        return u32(s+20)+delta;
      }
    }
    if (!code) throw Error("Unmapped RVA in "+file);
  }
  function string(rva) {
    const start=offset(rva), end=data.indexOf(0,start);
    if (end<0) throw Error("Unterminated PE string in "+file);
    return data.toString("ascii",start,end);
  }
  const directories=opt+(x86 ? 96 : 112);
  const directory=i=>i<u32(directories-4) ? u32(directories+8*i) : 0;
  const exports=new Set(), ordinalNames=new Map(), imports=[], stops=new Set();
  if (directory(0)) {
    const d=offset(directory(0)), addrs=offset(u32(d+28));
    for (let i=0;i<u32(d+20);i++) {
      const rva=u32(addrs+4*i);
      if (!rva) continue;
      const key="#"+(u32(d+16)+i);
      exports.add(key);
      // Recognize the UD2 entry points in older PE32 bundles by their code.
      const code=x86 ? offset(rva,true) : undefined;
      if (code!==undefined && u16(code)===0x0b0f) stops.add(key);
    }
    if (u32(d+24)) {
      const names=offset(u32(d+32)), ordinals=offset(u32(d+36));
      for (let i=0;i<u32(d+24);i++) {
        const name=string(u32(names+4*i)), ordinal=u32(d+16)+u16(ordinals+2*i);
        exports.add(name);
        if (stops.has("#"+ordinal)) stops.add(name);
        if (!ordinalNames.has(ordinal)) ordinalNames.set(ordinal, new Set());
        ordinalNames.get(ordinal).add(name);
      }
    }
  }
  for (const delay of [false,true]) {
    const rva=directory(delay ? 13 : 1);
    if (!rva) continue;
    for (let d=offset(rva);u32(d+(delay?4:12));d+=delay?32:20) {
      if (delay && u32(d)!==1) throw Error("Unsupported delay descriptor in "+file);
      const dll=string(u32(d+(delay?4:12))).toLowerCase();
      const lookup=delay ? u32(d+16) : u32(d)||u32(d+16);
      for (let t=offset(lookup);;t+=x86 ? 4 : 8) {
        const thunk=x86 ? BigInt(u32(t)) : data.readBigUInt64LE(t);
        if (!thunk) break;
        const symbol=thunk>>(x86 ? 31n : 63n) ? "#"+(thunk&65535n) : string(Number(thunk)+2);
        imports.push({dll,symbol,kind:delay?"delay":"eager"});
      }
    }
  }
  return {exports,ordinalNames,imports,stops};
}

const catalog=new Map();
if (x86) {
  if (values.d3d11) throw Error("The d3d11 directory contains AMD64 images. Use --d3d11 for the 64-bit inventory.");
  for (const file of readdirSync(assets).filter(n=>/^i386-.+\.dll$/i.test(n)).sort()) {
    const dll=file.slice(5).toLowerCase();
    catalog.set(dll,{source:"bundle",...image(join(assets,file))});
  }
} else {
  for (const dll of amd64Libraries)
    catalog.set(dll,{source:"bundle",...image(join(assets,dll))});
  for (const dll of amd64DeferredLibraries)
    if (existsSync(join(assets,dll))) catalog.set(dll,{source:"bundle",...image(join(assets,dll))});
  // launch.ts replaces the graphics providers after a successful adapter
  // selection. The broker also resolves D3D12 lazily from this directory.
  if (values.d3d11) {
    for (const dll of ["dxgi.dll","dcomp.dll","d3d10.dll","d3d11.dll","d2d1.dll","d3d12.dll"])
      catalog.set(dll,{source:"bundle",...image(join(assets,"d3d11",dll))});
    catalog.set("dwrite.dll",{source:"bundle",...image(join(assets,"directwrite","dwrite.dll"))});
  }
  // The optional App SDK dispatcher adds this library at launch. Include it
  // in the full inventory without assuming an arbitrary app opted into it.
  if ((values["all-exports"] || !positionals.length) && existsSync(join(assets,"coremessaging.dll")))
    catalog.set("coremessaging.dll",{source:"bundle",...image(join(assets,"coremessaging.dll"))});
  const pinned=JSON.parse(readFileSync(join(root,"lib/process/builtin-legacy-ordinals.json"),"utf8"));
  // Registry capability affects calls, never whether the AMD64 DLL exports resolve.
  for (const name of ["ntdll","kernel32","msvcrt","advapi32"]) {
    const exports=new Set(builtinExports(name)), ordinalNames=new Map();
    for (const [index, [symbol]] of (pinned[name] ?? []).entries()) {
      exports.add("#"+(1+index));
      ordinalNames.set(index+1, new Set([symbol]));
    }
    catalog.set(name+".dll",{source:"builtin",exports,ordinalNames});
  }
}
for (const file of values.provider ?? []) {
  const dll=basename(file).toLowerCase();
  if (!catalog.has(dll)) catalog.set(dll,{source:"provider",...image(file)});
}

const contracts=new Map();
for (const line of readFileSync(join(wine,"apisetschema/apisetschema.spec"),"utf8").split(/\r?\n/)) {
  const m=/^apiset\s+(\S+)-\d+\s+=\s*(.*)/.exec(line.split("#")[0].trim());
  if (m) contracts.set(m[1],m[2].trim().split(/\s+/));
}
function host(dll,importer) {
  const targets=contracts.get(dll.replace(/-\d+\.dll$/,""));
  if (!targets) return dll;
  return (targets.find(t=>t.startsWith(importer+":"))?.split(":")[1] || targets[0] || dll).toLowerCase();
}
const specs=new Map();
function spec(dll) {
  if (specs.has(dll)) return specs.get(dll);
  // Select for images whose activation manifest requests Common Controls v6.
  const stem=dll==="comctl32.dll" && values["comctl32-v6"] ? "comctl32_v6" : dll.replace(/\.dll$/,"");
  if (basename(stem)!==stem) throw Error("Expected a DLL basename: "+dll);
  const rows=wineSpec(wine,stem,x86);
  specs.set(dll,rows);
  return rows;
}
// Wine's -import entries take their implementation from the module's link inputs.
// Multiple matching import libraries need link-order review before adding a forwarder.
const linkInputs = new Map();
function importProviders(module, name) {
  if (!linkInputs.has(module)) {
    const file = join(wine, module.replace(/\.dll$/, ""), "Makefile.in");
    const content = existsSync(file) ? readFileSync(file, "utf8").replace(/\\\r?\n/g, " ") : "";
    const imports = /^IMPORTS\s*=\s*([^\r\n]*)/m.exec(content)?.[1] ?? "";
    linkInputs.set(module, imports.split(/\s+/).filter(input => /^[\w-]+$/.test(input))
      .map(input => input + ".dll"));
  }
  return linkInputs.get(module).filter(input => spec(input).has(name)).map(input => [input, name]);
}
function forwardCandidates(module, row) {
  if (!row || row.route !== "wine-import-or-forward") return [];
  const explicit = /^([^.]+)\.(.+)$/.exec(row.target);
  if (explicit) return [[explicit[1].toLowerCase() + ".dll", explicit[2]]];
  return row.importName ? importProviders(module, row.importName) : [];
}
const groups=new Map();
const callable=new Set(["stdcall","cdecl","varargs","thiscall","fastcall"]);
if (!summary)
  console.log("image\tkind\timport_dll\thost_dll\tsymbol\tprovided_by\twine_route\twine_spec\twine_target\tforward_candidates\texported_targets\tordinal_conflict");
function report(importer,kind,dll,module,symbol,row) {
  const entry=catalog.get(module);
  const names = row && entry?.ordinalNames.get(Number(row.ordinal));
  const conflict = row?.name !== "@" && names && !names.has(row.name) ? [...names].join(",") : "";
  const resolved = entry?.exports.has(symbol) && !(symbol.startsWith("#") && conflict && entry.source !== "provider");
  const source=!resolved ? "missing" : entry.stops?.has(symbol) ? "stop" : entry.source;
  if (summary) {
    // Wine declares data and unimplemented stubs alongside callable entries.
    // For an application, count every required symbol, even a Wine stub or an
    // undocumented import. The same host+symbol can recur in many PE images.
    if (kind!=="wine-export" && source==="provider") return;
    if (!groups.has(module)) groups.set(module,new Map());
    if (kind==="wine-export" && !callable.has(row.type)) return;
    groups.get(module).set(symbol,source);
    return;
  }
  const candidates = forwardCandidates(module, row);
  const present = candidates.filter(([dll, name]) => catalog.get(dll)?.exports.has(name) &&
    !catalog.get(dll).stops?.has(name));
  const format = pairs => pairs.map(([dll, name]) => dll + "!" + name).join(",");
  console.log([importer,kind,dll,module,symbol,source,
    row?.route??"no-spec-entry",row?.location??"",row?.target??"",format(candidates),format(present),conflict].join("\t"));
}
if (values["all-exports"] || !positionals.length) {
  const modules=new Set(values["all-wine"] ? [] : catalog.keys());
  if (values["all-wine"]) {
    // Use Wine's build name. Some PE modules keep a suffix such as .drv
    // in the directory name. Skip 16-bit modules and kernel-mode drivers.
    for (const item of readdirSync(wine,{withFileTypes:true})) {
      const dir=join(wine,item.name);
      if (!item.isDirectory() || !existsSync(join(dir,item.name+".spec"))) continue;
      const file=join(dir,"Makefile.in");
      if (!existsSync(file)) continue;
      const module=/^MODULE\s*=\s*(\S+)/m.exec(readFileSync(file,"utf8"))?.[1];
      if (module && /\.(?:dll|drv|acm|cpl|ocx|ax|ds)$/i.test(module))
        modules.add(module.toLowerCase());
    }
  }
  for (const dll of modules) {
    if (summary && values["all-wine"]) groups.set(dll,new Map());
    const seen=new Set();
    for (const [symbol,row] of spec(dll)) {
      if (seen.has(row)) continue;
      seen.add(row);
      report("","wine-export",dll,dll,symbol,row);
    }
  }
}
for (const file of positionals) {
  const importer=basename(file).toLowerCase();
  for (const {dll,symbol,kind} of image(file).imports) {
    // The i386 loader currently binds literal DLL names.
    const module=x86 ? dll : host(dll,importer);
    report(importer,kind,dll,module,symbol,spec(module).get(symbol));
  }
}
if (summary) {
  console.log("architecture\thost_dll\tprovided\ttotal\tpercent\tmissing\tstop");
  function print(dll,provided,total,missing,stop) {
    console.log([x86?"x86":"x64",dll,provided,total,total?(100*provided/total).toFixed(2):"",missing,stop].join("\t"));
  }
  let provided=0,total=0,missing=0,stop=0;
  for (const dll of [...groups.keys()].sort()) {
    const entries=[...groups.get(dll).values()];
    const m=entries.filter(s=>s==="missing").length, t=entries.filter(s=>s==="stop").length;
    const n=entries.length-m-t;
    print(dll,n,entries.length,m,t);
    provided+=n;
    total+=entries.length;
    missing+=m;
    stop+=t;
  }
  print("TOTAL",provided,total,missing,stop);
}
