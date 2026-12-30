// SPDX-License-Identifier: MIT
import {parseArgs} from "node:util";
import {createHash} from "node:crypto";
import {readFileSync,writeFileSync} from "node:fs";
import {recordingCompiler} from "./replay-pulmu.mjs";
import {benchCalls} from "../pulmu/bench/direct-calls.mjs";

const {values,positionals}=parseArgs({allowPositionals:true,options:{
  ...Object.fromEntries(["runtime","site","tail","memory","rounds","warmup","repeats","out"].map(k=>[k,{type:"string"}])),
  "check-cuts":{type:"boolean"},help:{type:"boolean"},
}});
if(values.help) {
  console.log("node dev/bench-pulmu-calls.mjs --runtime DIR --site CALLER_BLOCK,CALLEE,RETURN [--tail INSTRUCTIONS] [--memory shared|exclusive] [--check-cuts] [--rounds N] [--warmup N] [--repeats N] [--out FILE] RECORDING");
} else {
  const pcs=values.site?.split(",");
  if(positionals.length!==1 || pcs?.length!==3 || pcs.some(p=>!p.trim()))
    throw Error("Expected one recording and --site CALLER_BLOCK,CALLEE,RETURN");
  const [caller,target,consumer]=pcs.map(BigInt);
  const mode=values.memory??"shared";
  const rounds=Number(values.rounds??0),warmup=Number(values.warmup??0),repeats=Number(values.repeats??1);
  const tail=Number(values.tail??2),cuts=!!values["check-cuts"];
  if(!["shared","exclusive"].includes(mode) ||
    ![rounds,warmup,repeats].every(n=>Number.isSafeInteger(n)&&n>=0&&n<=10000) ||
    !repeats || cuts && (rounds||warmup))throw Error("Invalid timing or cut settings");
  const {module,sha256}=recordingCompiler(values.runtime);
  const bytes=readFileSync(positionals[0]);
  const inputSha256=createHash("sha256").update(bytes).digest("hex");
  const options={rounds,warmup,repeats,tail,mode,cuts};
  const result=benchCalls(module,JSON.parse(bytes),{caller,target,consumer,...options});
  const json=JSON.stringify({sha256,inputSha256,engine:process.versions.v8,arch:process.arch,options,...result},null,2)+"\n";
  if(values.out)writeFileSync(values.out,json);
  else process.stdout.write(json);
}
