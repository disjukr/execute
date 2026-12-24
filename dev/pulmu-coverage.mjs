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
      const pages=new Map(image.pages.map(page=>[page.base,page]));
      catalog.set(leaf(image.name),{pages,functions:image.functions});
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
      if (build?.pages.has(base)) packed.add(base);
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
    const build=catalog.get(image), page=build?.pages.get(rva-rva%4096);
    const fn=build?.functions.findLast(fn=>rva>=fn.rva && (fn.rva===rva || rva<fn.end));
    const plan=!build ? "image" : !page ? "page" : page.missing?.includes(rva%4096) ? "excluded" :
      page.entries.includes(rva%4096) ? "root" : "interior";
    return {image,rva:"0x"+rva.toString(16),...(runtime && {plan,fn:fn?.names?.[0]??""}),missed};
  });
  return {rows,total,unserved,host,unattributed};
}

function percent(part,total) {
  return total ? Number((part*10000n+total/2n)/total)/100 : 0;
}
