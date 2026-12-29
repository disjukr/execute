// SPDX-License-Identifier: MIT
import {createHash} from "node:crypto";
import {readFileSync,mkdirSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {parseArgs} from "node:util";
import {recordingCompiler} from "./replay-pulmu.mjs";
import {benchExit} from "../pulmu/bench/exit.mjs";

const {values,positionals}=parseArgs({allowPositionals:true,options:{
  ...Object.fromEntries(["runtime","compare-runtime","edge","rounds","repeats","warmup","memory",
    "out","save-wasm"].map(key=>[key,{type:"string"}])),
  "extend-exit":{type:"boolean"},"pair-only":{type:"boolean"},checkpoints:{type:"boolean"},slots:{type:"boolean"},help:{type:"boolean"},
}});
if (values.help) {
  console.log("node dev/bench-pulmu-exit.mjs --runtime DIR [--compare-runtime DIR] "+
    "--edge HEAD,SITE,TAIL,NEXT [--extend-exit] [--pair-only] [--checkpoints] [--slots] [--memory exclusive|shared] "+
    "[--rounds N] [--repeats N] [--warmup N] [--out FILE] [--save-wasm NEW_DIR] RECORDING");
} else {
  if (!values.runtime || positionals.length!==1 || !values.edge)
    throw Error("Supply a runtime, four PCs and a single recording");
  const base=recordingCompiler(values.runtime);
  const extendExit=!!values["extend-exit"];
  const other=values["compare-runtime"] ? recordingCompiler(values["compare-runtime"]) : extendExit && base;
  const data=readFileSync(positionals[0]);
  const edge=values.edge.split(",").map(s=>{
    if (!/^(0x[0-9a-f]+|[0-9]+)$/i.test(s)) throw Error("Invalid guest PC");
    return BigInt(s);
  });
  const options={edge,compare:other?.module,extendExit,
    checkpoints:values.checkpoints,slots:values.slots,mode:values.memory,pairOnly:values["pair-only"]};
  for(const name of ["warmup","rounds","repeats"]) if(values[name]!==undefined)
    options[name]=Number(values[name]);
  const dir=values["save-wasm"];
  if (dir) options.save=bytes=>{
    mkdirSync(dir);
    for(const [key,wasm] of Object.entries(bytes))
      writeFileSync(join(dir,key+".wasm"),wasm,{flag:"wx"});
  };
  const result=benchExit(base.module,JSON.parse(data),options);
  const out=JSON.stringify({compiler:base.sha256,candidate:other?.sha256,extendExit,
    input:createHash("sha256").update(data).digest("hex"),node:process.version,v8:process.versions.v8,
    ...result},null,2)+"\n";
  if(values.out) writeFileSync(values.out,out);
  else process.stdout.write(out);
}
