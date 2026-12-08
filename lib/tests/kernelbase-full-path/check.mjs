import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {variants,routes,cwds,absentExport,image} from "./cases.mjs";
const [runtime,pe,mode="candidate"]=process.argv.slice(2);
if(!runtime||!pe||!["prior","candidate","env"].includes(mode))
  throw Error("usage: check.mjs RUNTIME PE [prior|candidate|env]");
const asset=name=>readFileSync(join(runtime,"assets",name)),bin=name=>readFileSync(join(pe,name));
const module=new WebAssembly.Module(asset("process.wasm"));
const run=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
  .map(name=>asset(name).toString()).concat("runExecutable").join("\n"));
const write=()=>{throw Error("Unexpected guest output");};
for(const dll of variants) for(const route of routes){
  for(const {cwd,tag} of (mode==="prior"?cwds.slice(0,1):cwds)){
    const requests=[];
    const result=()=>run(module,bin(route+".exe"),write,{
      imagePath:image(route),cwd,commandLine:tag+(mode==="env"?"E":"-"),
      libraries:{"kernelbase.dll":mode==="prior"?asset(dll):bin(dll)},
      request(q) {
        requests.push(q.op);
        if(q.op==="libraryOpen")return {status:2};
        if(q.op===7)return {status:0,values:[q.timeout]};
        throw Error("Unexpected broker request "+q.op);
      },
    });
    if(mode==="prior") assert.throws(result,absentExport);
    else assert.equal(result(),42,JSON.stringify({cwd,dll,route,mode}));
    console.log(JSON.stringify({cwd,dll,route,mode,outcome:mode==="prior"?"missing GetFullPathNameW":42,requests}));
  }
}
