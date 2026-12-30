// SPDX-License-Identifier: MIT
import {parseArgs} from "node:util";
import {createHash} from "node:crypto";
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {join} from "node:path";
import {sampleV8} from "./sample-pulmu-v8.mjs";
import {recordingCompiler} from "./replay-pulmu.mjs";
import {calculation} from "../pulmu/bench/calculation.mjs";
import {benchCalls} from "../pulmu/bench/direct-calls.mjs";

const {values,positionals}=parseArgs({allowPositionals:true,options:{
  ...Object.fromEntries(["runtime","compare-runtime","site","via","other-target","share-with","outer","abi","timed","calculation","tail","memory","rounds","warmup","repeats","out","save-wasm","profile-v8","v8-ms"].map(k=>[k,{type:"string"}])),
  indirect:{type:"boolean"},"check-cuts":{type:"boolean"},prepared:{type:"boolean"},"leaf-only":{type:"boolean"},help:{type:"boolean"},
}});
if(values.help) {
  console.log("node dev/bench-pulmu-calls.mjs --runtime DIR [--compare-runtime DIR] --site CALLER_BLOCK,CALLEE,RETURN [--indirect [--other-target CALLEE] | --via INTERIOR_CALLER [--share-with OTHER_ROOT] | --share-with OTHER_CALLER,OTHER_RETURN | --outer CALLER,RETURN] [--abi dispatch,call,return,live,flags,simd,x87,hold,stack,pages,budget,exit,adaptive,lazy,cold,words,reals,inline,bounds,slots,sparse] [--timed groupLive,groupFlags] [--prepared] [--leaf-only] [--calculation overlap|bounds|sweep|field|vector|object-call|tls-call|fpstatus] [--tail INSTRUCTIONS] [--memory shared|exclusive] [--check-cuts] [--rounds N] [--warmup N] [--repeats N] [--save-wasm NEW_DIR] [--out FILE] RECORDING");
} else {
  const pcs=values.site?.split(",");
  if(positionals.length!==1 || pcs?.length!==3 || pcs.some(p=>!p.trim()))
    throw Error("Expected one recording and --site CALLER_BLOCK,CALLEE,RETURN");
  const [caller,target,consumer]=pcs.map(BigInt);
  const via=values.via===undefined?undefined:BigInt(values.via);
  const alternate=values["other-target"]===undefined?undefined:BigInt(values["other-target"]);
  const mode=values.memory??"shared";
  const rounds=Number(values.rounds??0),warmup=Number(values.warmup??0),repeats=Number(values.repeats??1);
  const tail=Number(values.tail??2),cuts=!!values["check-cuts"];
  if(!["shared","exclusive"].includes(mode) ||
    ![rounds,warmup,repeats].every(n=>Number.isSafeInteger(n)&&n>=0&&n<=10000) ||
    !repeats || cuts && (rounds||warmup))throw Error("Invalid timing or cut settings");
  const {module,sha256}=recordingCompiler(values.runtime);
  const other=values["compare-runtime"] && recordingCompiler(values["compare-runtime"]);
  const bytes=readFileSync(positionals[0]);
  const inputSha256=createHash("sha256").update(bytes).digest("hex");
  const options={rounds,warmup,repeats,tail,mode,cuts,abi:values.abi,timed:values.timed?.split(","),
    indirect:values.indirect,prepared:values.prepared,leafOnly:values["leaf-only"]};
  if (values.calculation!==undefined) {
    if(!(options.indirect?["object-call","tls-call"]:options.leafOnly?["vector","field"]:["overlap","bounds","sweep","field","fpstatus"]).includes(values.calculation))throw Error("Unknown direct call calculation");
    options.control=calculation(values.calculation);
  }
  const dir=values["save-wasm"],names=values["profile-v8"];
  if(names && (other || rounds || warmup || cuts || repeats!==1 || !dir))
    throw Error("Use the V8 profiling driver separately from timing, cuts and comparisons");
  if(dir) {
    mkdirSync(dir);
    const artifacts=new Map();
    options.save=(name,bytes)=>{
      artifacts.set(name,bytes);
      writeFileSync(join(dir,name+".wasm"),bytes,{flag:"wx"});
    };
    if(names)options.inspect=context=>sampleV8({...context,save:group=>{
      for(const [key,body] of Object.entries(group))options.save(key,body);
    }},artifacts,names.split(","),Number(values["v8-ms"]));
  }
  const peer=values["share-with"]?.split(",")??[];
  if(peer.length && (peer.length!==(via===undefined?2:1) || peer.some(x=>!x.trim())))
    throw Error("Expected --share-with CALLER,RETURN or one alternate root with --via");
  const [shareWith,shareReturn]=peer.map(BigInt);
  let chain;
  if(values.outer!==undefined) {
    const pair=values.outer.split(",");
    if(pair.length!==2 || pair.some(v=>!v.trim()))throw Error("Expected --outer CALLER,RETURN");
    const [outer,returnPC]=pair.map(BigInt);
    chain={outer,middle:caller,returnPC};
    if(values.calculation!==undefined && values.calculation!=="bounds")
      throw Error("Only bounds has a direct nested call comparison");
  }
  const result=benchCalls(module,JSON.parse(bytes),{caller,target,consumer,via,shareWith,shareReturn,chain,alternate,compare:other?.module,...options});
  const json=JSON.stringify({sha256,candidateSha256:other?.sha256,inputSha256,engine:process.versions.v8,arch:process.arch,options,...result},null,2)+"\n";
  if(values.out)writeFileSync(values.out,json);
  else process.stdout.write(json);
}
