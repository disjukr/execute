// SPDX-License-Identifier: MIT
// Build a separate local runtime. Its pack includes executable bytes of
// the chosen images and must stay with the application that supplied them.
import { cpSync, existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { basename, dirname, isAbsolute, join, relative, resolve, sep } from "node:path";
import { parseArgs } from "node:util";
import { outputOf } from "../lib/build-tools.js";
import { profilePulmuImages } from "../lib/process/pulmu-analysis.js";
import { appendPulmuManifest, packagePulmuCpu } from "../lib/process/pulmu-aot.js";
import { createPulmuBuildCache } from "../lib/process/pulmu-aot-cache.js";

function outside(root,dir) {
  const path=relative(root,dir);
  return isAbsolute(path) || path===".." || path.startsWith(".."+sep);
}

function physical(path) {
  let parent=path;
  while (!existsSync(parent)) {
    const next=dirname(parent);
    if (next===parent) throw Error("Invalid directory: "+path);
    parent=next;
  }
  return resolve(realpathSync(parent),relative(parent,path));
}

export function buildPulmuApp({runtime,out,trace,image,pages,roots,primary,passes="default",cache,only=false}) {
  if (!runtime || !out || !trace?.length || !image?.length)
    throw Error("Supply --runtime, --out, --trace and --image");
  if (!["none","default","compact"].includes(passes)) throw Error("Unknown --passes setting");
  const src=realpathSync(runtime), dst=physical(resolve(out));
  if (existsSync(dst) || !outside(src,dst)) throw Error("Use a new output directory outside the runtime");
  if (cache) {
    cache=physical(resolve(cache));
    if (!outside(src,cache) || !outside(dst,cache)) throw Error("Keep the build cache outside both runtimes");
  }
  const worker="assets/server-worker.js";
  const server=readFileSync(join(src,worker),"utf8");
  const pattern=/^const pulmuManifest = (.+);$/gm;
  const tables=[...server.matchAll(pattern)];
  if (!server.includes("const standalonePulmu = true;") || tables.length!==1)
    throw Error("Expected a standalone Pulmu CPU runtime");
  const manifest=JSON.parse(tables[0][1]);
  if (!manifest.pages || Object.hasOwn(manifest.pages,"application"))
    throw Error("Use a fresh runtime without an application pack");
  const processModule=new WebAssembly.Module(readFileSync(join(src,"assets/process.wasm")));
  const sections=WebAssembly.Module.customSections(processModule,"execute.pulmu");
  if (sections.length!==1) throw Error("Missing embedded CPU compiler");
  const bytes=new Uint8Array(sections[0]), module=new WebAssembly.Module(bytes);
  const start=performance.now();
  const application=profilePulmuImages(image.map(path=>({name:basename(path),file:readFileSync(path)})),
    trace.map(path=>JSON.parse(readFileSync(path,"utf8"))),{pages,roots,primary});
  if (!application.some(i=>i.pages.length)) throw Error("No sampled executable pages match the supplied images");
  const store=cache && createPulmuBuildCache(cache,bytes,passes,
    passes==="none" ? "" : outputOf(["wasm-opt","--version"]).trim());
  const work=mkdtempSync(join(tmpdir(),"pulmu-app-"));
  try {
    const {manifest:part,totals,analysis}=packagePulmuCpu(work,{module,work,application,profile:{},passes,cache:store});
    if (!totals.verified) throw Error("No translated application blocks");
    const combined=only ? part : appendPulmuManifest(manifest,part);
    const report={passes,only,buildMs:performance.now()-start,totals,images:analysis};
    mkdirSync(dirname(dst),{recursive:true});
    cpSync(src,dst,{recursive:true,errorOnExist:true,force:false,filter(path) {
      if (lstatSync(path).isSymbolicLink()) throw Error("Expected a standalone runtime tree: "+path);
      return true;
    }});
    for (const {name} of part.files) cpSync(join(work,name),join(dst,"assets",name),{errorOnExist:true,force:false});
    writeFileSync(join(dst,worker),server.replace(pattern,()=>"const pulmuManifest = "+JSON.stringify(combined)+";"));
    writeFileSync(join(dst,"pulmu-application.json"),JSON.stringify(report,null,2)+"\n",{flag:"wx"});
    return report;
  } finally {
    rmSync(work,{recursive:true,force:true});
  }
}

if (import.meta.main) {
  const {values}=parseArgs({options:{
    runtime:{type:"string"},out:{type:"string"},trace:{type:"string",multiple:true},
    image:{type:"string",multiple:true},cache:{type:"string"},pages:{type:"string"},
    roots:{type:"string"},primary:{type:"string"},passes:{type:"string"},only:{type:"boolean"},help:{type:"boolean"},
  }});
  if (values.help) {
    console.log("node dev/pulmu-app.mjs --runtime DIR --trace pulmu.json --image FILE --out NEW_DIR\n"+
      "  [--trace FILE ...] [--image FILE ...] [--cache DIR] [--only] [--pages 64] [--roots 64]\n"+
      "  [--primary 8] [--passes none|default|compact]\n"+
      "The local pack contains code from the supplied images. Keep the output and cache private.");
  } else {
    for (const key of ["pages","roots","primary"]) if (values[key]!==undefined) values[key]=Number(values[key]);
    const {totals,buildMs,images}=buildPulmuApp(values);
    console.table(images.map(({name,stats})=>({name,...stats})));
    console.log({...totals,buildMs:Math.round(buildMs)});
  }
}
