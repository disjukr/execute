// SPDX-License-Identifier: MIT
import {parseArgs} from "node:util";
import {writeFileSync} from "node:fs";
import {recordingCompiler} from "./replay-pulmu.mjs";
import {benchRecovery} from "../pulmu/bench/recovery.mjs";

const {values}=parseArgs({options:{
  ...Object.fromEntries(["runtime","rounds","repeats","warmup","memory","out"].map(k=>[k,{type:"string"}])),
  help:{type:"boolean"},
}});
if(values.help) {
  console.log("node dev/bench-pulmu-deopt.mjs --runtime DIR [--memory exclusive|shared] "+
    "[--rounds EVEN] [--repeats N] [--warmup N] [--out FILE]");
} else {
  if(!values.runtime) throw Error("Supply --runtime");
  const {module,sha256}=recordingCompiler(values.runtime);
  const options={mode:values.memory};
  for(const key of ["rounds","repeats","warmup"]) if(values[key]!==undefined) options[key]=Number(values[key]);
  const results=[false,true].map(wide=>benchRecovery(module,{...options,wide}));
  const body=JSON.stringify({compiler:sha256,node:process.version,v8:process.versions.v8,results},null,2)+"\n";
  if(values.out) writeFileSync(values.out,body);
  else process.stdout.write(body);
}
