// SPDX-License-Identifier: MIT
// Offline only. Preserve guest addresses and the five-i64 CPU ABI. Only
// the physical replay arena (which fits completely below 4 GiB) changes
// index type. Never use a lowered module on a live guest mapping.
import {execFileSync} from "node:child_process";
import {mkdtempSync,readFileSync,writeFileSync,rmdirSync,unlinkSync,existsSync} from "node:fs";
import {join} from "node:path";
import {tmpdir} from "node:os";
import {assemble,directMemory} from "./cycle.mjs";

function binaryen(bytes,low) {
  // Binary stdin on Windows can stop at a 0x1a in the code section.
  const dir=mkdtempSync(join(tmpdir(),"pulmu-width-"));
  const input=join(dir,"input.wasm"),output=join(dir,"output.wasm");
  try {
    writeFileSync(input,bytes,{flag:"wx",mode:0o600});
    execFileSync("wasm-opt",[input,"--all-features","--quiet",...(low?["--memory64-lowering"]:[]),"-o",output],
      {windowsHide:true,env:{...process.env,BINARYEN_CORES:"1"}});
    return readFileSync(output);
  } finally {
    if (existsSync(input)) unlinkSync(input);
    if (existsSync(output)) unlinkSync(output);
    rmdirSync(dir);
  }
}

// Keep the operands and evaluation order. Discarding the high half
// before add/sub/mul is valid only under the *outer* low-word projection.
// The narrow expression remains a zero-extended i64 for its consumers.
export function projectLowWord(lines) {
  const out=[];
  let arithmetic=0,masks=0;
  function low(line) {
    if (/^local\.get \$[\w.]+$/.test(line)) return [line,"i32.wrap_i64"];
    const k=/^i64\.const (-?\d+)$/.exec(line);
    if (k) return ["i32.const "+BigInt.asIntN(32,BigInt(k[1]))];
  }
  for (const line of lines) {
    if (line!=="i64.and" || out.at(-1)!=="i64.const 4294967295") {
      out.push(line);
      continue;
    }
    out.pop();
    const op=/^i64\.(add|sub|mul)$/.exec(out.at(-1));
    const left=op && low(out.at(-3)),right=op && low(out.at(-2));
    if (left && right) {
      out.length-=3;
      out.push(...left,...right,"i32."+op[1],"i64.extend_i32_u");
      arithmetic++;
    } else {
      out.push("i32.wrap_i64","i64.extend_i32_u");
      masks++;
    }
  }
  return {lines:out,arithmetic,masks};
}

function projections(wasm) {
  const dir=mkdtempSync(join(tmpdir(),"pulmu-projection-"));
  const file=join(dir,"body.wasm");
  try {
    writeFileSync(file,wasm,{flag:"wx",mode:0o600});
    const text=execFileSync("wasm2wat",[file,"--enable-threads","--enable-memory64","--enable-tail-call","--generate-names"],
      {windowsHide:true,encoding:"utf8",maxBuffer:8*1024*1024});
    const original=text.trim().split(/\r?\n/).map(line=>line.trim());
    const {lines,arithmetic,masks}=projectLowWord(original);
    return {reference:assemble(original.join("\n")),narrow:assemble(lines.join("\n")),arithmetic,masks};
  } finally {
    if (existsSync(file)) unlinkSync(file);
    rmdirSync(dir);
  }
}

const engines=new WeakMap();
function memoryVariant(module,low) {
  if (!engines.has(module)) engines.set(module,[]);
  const byWidth=engines.get(module);
  if (byWidth[+low]) return byWidth[+low];
  const [execution]=WebAssembly.Module.customSections(module,"pulmu.execution");
  let cache;
  return byWidth[+low]={low,execution:new WebAssembly.Module(binaryen(new Uint8Array(execution),low)),
    adapter:bytes=>cache??=new WebAssembly.Module(binaryen(bytes,low))};
}

// Send both arms through the same toolchain. Include the unchanged
// memory64 row to expose any cost of reassembling the Wasm itself.
export function physicalWidths(context,additional=[]) {
  const {module,part,wide,mode,plan,save}=context;
  const rows=[],stats={};
  const inputs=[];
  if (wide) inputs.push(["body",plan.wasm.fixed]);
  else {
    const {reference,narrow,arithmetic,masks}=projections(plan.wasm.fixed);
    Object.assign(stats,{arithmetic,masks});
    inputs.push(["body",reference],["projected",narrow]);
  }
  if (!plan.identical) inputs.push(["current",plan.wasm.tier2]);
  for (const {name,image} of additional) if (image) inputs.push([name,image]);
  for (const low of [false,true]) {
    const memory=memoryVariant(module,low);
    for (const [label,input] of inputs) {
      const name=label+(low?"M32":"M64");
      const data=directMemory(module,part,wide,mode,memory);
      const bytes=binaryen(input,low);
      save?.({[name]:bytes});
      const {env,epoch}=data;
      const base=label==="current"||label==="body"||label==="projected"?context.head&-4096n:0n;
      const start=performance.now();
      const f=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
      rows.push({...data,name,installMs:performance.now()-start,bytes:bytes.length,
        run:budget=>f(0n,base,epoch,0n,budget)});
    }
  }
  return {stats,rows};
}
