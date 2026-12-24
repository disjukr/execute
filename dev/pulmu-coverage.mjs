// SPDX-License-Identifier: MIT
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

// Count executed PCs, never static coverage or the size of a translation.
// A host shortcut also advertises Tier 3, but it did not use a DLL pack.
export function pulmuCoverage({entries}, {runtime, matches=()=>true, limit=20}={}) {
  const images=new Map(), catalog=new Map();
  const leaf=name=>name.replaceAll("\\","/").split("/").at(-1).toLowerCase();
  if (runtime) {
    const read=path=>existsSync(path) && JSON.parse(readFileSync(path,"utf8"));
    const app=read(join(runtime,"pulmu-application.json"));
    const builtin=!app?.only && read(join(runtime,"tests/pulmu-libraries.json"));
    if (!app && !builtin) throw Error("Missing standalone Pulmu build report");
    for (const image of [...(builtin?.images??[]),...(app?.images??[])]) {
      // Several bundled variants can have the same mapped name (e.g.
      // dxgi.dll and d3d11/dxgi.dll). A trace only supplies a basename.
      // Report the union of possible pages and keep actual hits separate.
      const name=leaf(image.name);
      if (!catalog.has(name)) catalog.set(name,[]);
      catalog.get(name).push({pages:new Map(image.pages.map(page=>[page.base,page])),functions:image.functions});
    }
  }
  let host=0n, unattributed=0n;
  for (const row of entries) {
    const retired=BigInt(row.retired), calls=BigInt(row.calls);
    if (!calls && !retired) continue;
    if (!row.image || !Number.isInteger(row.rva)) { unattributed+=retired; continue; }
    const name=leaf(row.image);
    if (!matches(name)) continue;
    if (row.cache==="host") { host+=retired; continue; }
    let image=images.get(name);
    if (!image) images.set(name,image=new Map());
    let pc=image.get(row.rva);
    if (!pc) image.set(row.rva,pc={image:name,rva:row.rva,calls:0n,retired:0n,packed:0n,hits:0n});
    pc.calls+=calls;
    pc.retired+=retired;
    if (row.cache==="aot") {
      pc.packed+=retired;
      pc.hits+=calls;
    }
  }
  const missing=[], rows=[];
  for (const [image,sites] of images) {
    const pages=new Set(), used=new Set(), packed=new Set(), build=catalog.get(image);
    let calls=0n, retired=0n, hits=0n, blocks=0, aot=0n;
    for (const pc of sites.values()) {
      const base=pc.rva-pc.rva%4096;
      pages.add(base);
      if (build?.some(item=>item.pages.has(base))) packed.add(base);
      if (pc.hits>0n) { used.add(base); ++blocks; }
      calls+=pc.calls;
      hits+=pc.hits;
      retired+=pc.retired;
      aot+=pc.packed;
      if (pc.retired>pc.packed) missing.push({image,rva:pc.rva,missed:pc.retired-pc.packed});
    }
    rows.push({image,pages:pages.size,...(runtime && {planned:packed.size}),hitPages:used.size,
      entries:sites.size,hitEntries:blocks,calls,hits,retired,aot,percent:percent(aot,retired)});
  }
  const desc=(a,b)=>a>b ? -1 : a<b ? 1 : 0;
  rows.sort((a,b)=>desc(a.retired,b.retired));
  const total={image:"Total",pages:0,...(runtime && {planned:0}),hitPages:0,
    entries:0,hitEntries:0,calls:0n,hits:0n,retired:0n,aot:0n};
  for (const row of rows) for (const key of Object.keys(total)) if (key!=="image") total[key]+=row[key];
  total.percent=percent(total.aot,total.retired);
  const unserved=missing.sort((a,b)=>desc(a.missed,b.missed)).slice(0,limit).map(({image,rva,missed})=>{
    const build=catalog.get(image), base=rva-rva%4096;
    const owners=build?.filter(item=>item.pages.has(base))??[];
    const pages=owners.map(item=>item.pages.get(base));
    const names=owners.map(({functions})=>functions.findLast(fn=>
      rva>=fn.rva && (fn.rva===rva || rva<fn.end))?.names?.[0]).filter(Boolean);
    const plan=!build ? "image" : !owners.length ? "page" :
      pages.some(p=>p.entries.includes(rva%4096) && !p.missing?.includes(rva%4096)) ? "root" :
      pages.some(p=>p.missing?.includes(rva%4096)) ? "excluded" : "interior";
    return {image,rva:"0x"+rva.toString(16),...(runtime && {plan,fn:[...new Set(names)].join("|")}),missed};
  });
  return {rows,total,unserved,host,unattributed};
}

function percent(part,total) {
  return total ? Number((part*10000n+total/2n)/total)/100 : 0;
}
