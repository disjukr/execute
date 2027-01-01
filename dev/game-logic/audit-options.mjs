// SPDX-License-Identifier: MIT
// Keep the existing compiler cache and named outputs as defaults.
// A release comparison can select its own runtime and result directory.
import {mkdirSync} from "node:fs";
import {join} from "node:path";
import {parseArgs} from "node:util";
import {readPe32Compiler} from "../../pulmu/bench/pe32.mjs";
import {buildPulmuCompiler} from "../../pulmu/runtime/js/build.mjs";

const flag={type:"boolean"};
const path={type:"string"};
const cachedCompiler="build/wasm-compare/compiler.wasm";

export function auditOptions(kind,args=process.argv.slice(2)) {
  const series=kind==="runs";
  const {values,positionals}=parseArgs({args,allowPositionals:series,options:{
    compiler:path,out:path,help:flag,
    ...(!series&&{shared:flag,checkpoints:flag,cached:flag}),
    ...(kind==="auto"&&{slots:flag,matrix:flag}),
  }});
  if(values.help) {
    const flags=series?" | [SAVED.json]":
      " [--cached] [--shared] [--checkpoints]"+(kind==="auto"?" [--matrix] [--slots]":"");
    console.log("node dev/game-logic/audit-"+kind+".mjs [--compiler DIR|WASM] [--out DIR]"+flags);
    process.exit(0);
  }
  if(values.compiler==="" || values.out==="")throw Error("Expected a nonempty audit path");
  if(values.compiler && values.cached)throw Error("Choose one of --compiler and --cached");
  if(positionals.length>1 || (positionals.length && (values.compiler || values.out)))
    throw Error("Summarizing a saved series takes one input file and no build options");
  const out=values.out??"build";
  const compiler=values.compiler??((series||values.cached)?cachedCompiler:undefined);
  return {...values,out,compiler,report:positionals[0]};
}

export function auditTarget(kind) {
  const options=auditOptions(kind);
  const mode=options.shared?"shared":"exclusive";
  const bytes=options.compiler?readPe32Compiler(options.compiler):buildPulmuCompiler();
  mkdirSync(options.out,{recursive:true});
  return {...options,checkpoints:!!options.checkpoints,bytes,mode,prefix:join(options.out,"a01-"+kind+"-"+mode)};
}
