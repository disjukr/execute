// Print one row per guest import. Wine spec entries locate candidates;
// reviewing the implementation and its dependencies determines portability.
import { existsSync, readFileSync, readdirSync } from "node:fs";
import { basename, join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { amd64DeferredLibraries, amd64Libraries } from "../lib/browser/amd64-libraries.js";
import { optional as i386Stops } from "../lib/wine/wow64/exports.js";
import { builtinExports } from "../lib/process/builtins-pe.js";

const {values, positionals} = parseArgs({allowPositionals:true, options:{
  assets:{type:"string"}, provider:{type:"string",multiple:true}, registry:{type:"boolean"}, i386:{type:"boolean"},
  "all-exports":{type:"boolean"}, "comctl32-v6":{type:"boolean"},
}});
if (!positionals.length && !values["all-exports"]) throw Error("Usage: node dev/audit-wine-imports.mjs [--i386] [--assets DIR] [--provider DLL]... [--comctl32-v6] [--all-exports] [IMAGE...]");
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
  function offset(rva) {
    for (let i=0;i<u16(pe+6);i++) {
      const s=sections+40*i, delta=rva-u32(s+12);
      if (delta>=0 && delta<u32(s+16)) return u32(s+20)+delta;
    }
    throw Error("Unmapped RVA in "+file);
  }
  function string(rva) {
    const start=offset(rva), end=data.indexOf(0,start);
    if (end<0) throw Error("Unterminated PE string in "+file);
    return data.toString("ascii",start,end);
  }
  const directories=opt+(x86 ? 96 : 112);
  const directory=i=>i<u32(directories-4) ? u32(directories+8*i) : 0;
  const exports=new Set(), ordinalNames=new Map(), imports=[];
  if (directory(0)) {
    const d=offset(directory(0)), addrs=offset(u32(d+28));
    for (let i=0;i<u32(d+20);i++) if (u32(addrs+4*i)) exports.add("#"+(u32(d+16)+i));
    if (u32(d+24)) {
      const names=offset(u32(d+32)), ordinals=offset(u32(d+36));
      for (let i=0;i<u32(d+24);i++) {
        const name=string(u32(names+4*i)), ordinal=u32(d+16)+u16(ordinals+2*i);
        exports.add(name);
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
  return {exports,ordinalNames,imports};
}

const catalog=new Map();
if (x86) {
  for (const file of readdirSync(assets).filter(n=>/^i386-.+\.dll$/i.test(n)).sort()) {
    const dll=file.slice(5).toLowerCase();
    const stops=new Set(i386Stops[dll.slice(0,-4)] ?? []);
    const entry=image(join(assets,file));
    for (const [ordinal,names] of entry.ordinalNames)
      if ([...names].some(name=>stops.has(name))) stops.add("#"+ordinal);
    catalog.set(dll,{source:"bundle",...entry,stops});
  }
} else {
  for (const dll of amd64Libraries)
    catalog.set(dll,{source:"bundle",...image(join(assets,dll))});
  for (const dll of amd64DeferredLibraries)
    if (existsSync(join(assets,dll))) catalog.set(dll,{source:"bundle",...image(join(assets,dll))});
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
  const rows=new Map();
  if (basename(stem)!==stem) throw Error("Expected a DLL basename: "+dll);
  const file=join(wine,stem,stem+".spec");
  if (existsSync(file)) for (const [i,line] of readFileSync(file,"utf8").split(/\r?\n/).entries()) {
    const m=/^(@|\d+)\s+(\w+)\s+((?:-[^\s]+\s+)*)([^\s(]+)\s*(?:\([^)]*\))?\s*(\S+)?/.exec(line.split("#")[0].trim());
    if (!m) continue;
    const [,ordinal,type,flags,name,target]=m;
    const arch=flags.match(/-arch=([^\s]+)/)?.[1].split(",") ?? [];
    const matches=a=>(x86 ? ["win32","i386"] : ["win64","x86_64"]).includes(a);
    const other=x86 ? /-(x86_64|win64|arm|arm64)\s/ : /-(i386|win32|arm|arm64)\s/;
    if (other.test(flags) || arch.some(a=>a[0]==="!" && matches(a.slice(1))) ||
        (arch.some(a=>a[0]!=="!") && !arch.some(matches))) continue;
    let route="source-review";
    if (type==="stub") route="wine-stub";
    else if (flags.includes("-import") || target?.includes(".")) route="wine-import-or-forward";
    const row={route,name,ordinal,target:target ?? "",importName:flags.includes("-import") ? target ?? name : null,
      location:stem+"/"+stem+".spec:"+(i+1)};
    if (name!=="@" && !flags.includes("-noname")) rows.set(name,row);
    if (ordinal!=="@") rows.set("#"+ordinal,row);
  }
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
console.log("image\tkind\timport_dll\thost_dll\tsymbol\tprovided_by\twine_route\twine_spec\twine_target\tforward_candidates\texported_targets\tordinal_conflict");
function report(importer,kind,dll,module,symbol,row) {
  const entry=catalog.get(module);
  const candidates = forwardCandidates(module, row);
  const present = candidates.filter(([dll, name]) => catalog.get(dll)?.exports.has(name) &&
    !catalog.get(dll).stops?.has(name));
  const format = pairs => pairs.map(([dll, name]) => dll + "!" + name).join(",");
  const names = row && entry?.ordinalNames.get(Number(row.ordinal));
  const conflict = row?.name !== "@" && names && !names.has(row.name) ? [...names].join(",") : "";
  const resolved = entry?.exports.has(symbol) && !(symbol.startsWith("#") && conflict && entry.source !== "provider");
  const source=!resolved ? "missing" : entry.stops?.has(symbol) ? "stop" : entry.source;
  console.log([importer,kind,dll,module,symbol,source,
    row?.route??"no-spec-entry",row?.location??"",row?.target??"",format(candidates),format(present),conflict].join("\t"));
}
if (values["all-exports"]) {
  for (const dll of catalog.keys()) {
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
