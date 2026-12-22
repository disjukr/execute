// SPDX-License-Identifier: MIT
import {parseModule} from "./module.js";
import {Resources} from "./resources.js";
import {entryPoint} from "./interface.js";
import {arithmetic,extended} from "./arithmetic.js";
import {controlFlow,crossingValues} from "./flow.js";
import {imageExpression} from "./images.js";
import {atomicImage} from "./image-atomics.js";
import {texelAccess} from "./texels.js";
import {physical,address,offsetPointer} from "./physical.js";
import {advance} from "./layout.js";
import {compositeLoads} from "./composites.js";
import {preRasterEntry,rasterShader} from "./primitives.js";

function subgroup(s,{op,args:[scope,a,b]},ref) {
  if (s.constants.get(scope)!==3) throw Error("Expected Subgroup execution scope");
  s.features.add("subgroups");
  const single={333:"Elect",334:"All",335:"Any",337:"Broadcast",338:"BroadcastFirst",339:"Ballot",
    345:"Shuffle",346:"ShuffleXor",347:"ShuffleUp",348:"ShuffleDown"}[op];
  if (single) {
    const args=a===undefined?[]:[ref(a)];
    if (b!==undefined) args.push("u32("+ref(b)+")");
    return "subgroup"+single+"("+args.join(", ")+")";
  }
  if (op===336) {
    const same=ref(a)+" == subgroupBroadcastFirst("+ref(a)+")";
    return "subgroupAll("+(s.type(s.defs.get(a)).kind==="vector"?"all("+same+")":same)+")";
  }
  if (op===341) {
    const lane="u32("+ref(b)+")";
    return "(("+ref(a)+"["+lane+" >> 5u] & (1u << ("+lane+" & 31u))) != 0u)";
  }
  if (op===342 && a<=2) {
    let ballot=ref(b);
    if (a!==0) {
      s.subgroupLane=true;
      s.helpers.set("ballotMask",[
        "fn ballotMask(endLane:u32) -> vec4u {",
        "let bits=vec4u(clamp(vec4i(i32(endLane))-vec4i(0,32,64,96),vec4i(0),vec4i(32)));",
        "return select((vec4u(1u) << bits) - vec4u(1u),vec4u(0xffffffffu),bits==vec4u(32u));",
        "}",
      ].join("\n"));
      ballot+=" & ballotMask(inputLane"+(a===1?" + 1u":"")+")";
    }
    return "dot(countOneBits("+ballot+"),vec4u(1u))";
  }
  const reduce=["Add","Add","Mul","Mul","Min","Min","Min","Max","Max","Max","And","Or","Xor","All","Any"][op-349];
  if (reduce && (a===0 || a<=2 && (reduce==="Add" || reduce==="Mul"))) {
    return "subgroup"+["","Inclusive","Exclusive"][a]+reduce+"("+ref(b)+")";
  }
  throw Error("Unsupported subgroup operation "+op+" mode "+a);
}

function compileFunction(s,fn,variant,bound,selectionCount) {
  const variables=[],statements=[],params=[];
  for (const id of s.uniformInputs) params.push("g"+id+": "+s.name(s.global(id).type));
  const pointers=new Map(),objects=new Map(),cross=crossingValues(fn),declared=new Set();
  const {loads,skip}=compositeLoads(s,fn);
  const emit=line=>statements.push(line);
  const ref=id=>s.constants.has(id) ? s.constant(id) : "v"+id;
  const index=id=>s.constants.has(id) ? s.constants.get(id)??0 : ref(id);
  const pointer=id=>{
    if (pointers.has(id)) return pointers.get(id);
    const t=s.type(s.defs.get(id));
    return physical(t)?address(s,t,ref(id)):s.global(id);
  };
  const object=id=>objects.get(id)??pointer(id);
  function variable(id,type) {
    if (!declared.has(id)) variables.push("var v"+id+": "+s.name(type)+";");
    declared.add(id);
  }
  function assign(inst,expr) {
    const {id,type}=inst;
    if (cross.has(id)) variable(id,type);
    emit((declared.has(id)?"":"let ")+"v"+id+" = "+expr+";");
  }
  function store(id,expr) {
    const p=pointer(id);
    if (p.expr) {
      s.writes.add(p.expr);
      s.writes.add(p.expr.split("[")[0]);
    }
    if (p.items) {
      emit("switch u32("+p.index+") {");
      for (const [i,item] of p.items.entries()) {
        emit("case "+i+"u: {");
        s.store(item,expr,emit);
        emit("}");
      }
      emit("default: {} }");
    } else s.store(p,expr,emit);
  }
  function dynamic(inst,obj,apply) {
    if (!obj.items) {
      const result=apply(obj);
      if (inst.id) assign(inst,result);
      else emit(result+";");
      return;
    }
    if (inst.id) variable(inst.id,inst.type);
    emit("switch u32("+obj.index+") {");
    for (const [i,item] of obj.items.entries()) {
      emit("case "+i+"u: {");
      dynamic(inst,item,apply);
      emit("}");
    }
    emit("default: {} }");
  }
  function pair(image,sampler) {
    if (image.items) return {...image,items:image.items.map(i=>pair(i,sampler))};
    if (sampler.items) return {...sampler,items:sampler.items.map(i=>pair(image,i))};
    return {image:image.image,sampler:sampler.sampler};
  }

  for (const {id,type} of fn.params) {
    const t=s.type(type);
    if (bound.has(id)) {
      const value=bound.get(id);
      (t.kind==="pointer"?pointers:objects).set(id,value);
    } else if (t.kind==="pointer" && !physical(t)) {
      params.push("a"+id+": ptr<function, "+s.name(t.element)+">");
      pointers.set(id,{type:t.element,expr:"(*a"+id+")",storage:7});
    } else params.push("v"+id+": "+s.name(type));
  }
  for (let i=0;i<selectionCount;i++) params.push("selection"+i+": u32");
  for (const b of fn.blocks.values()) for(const phi of b.phis) variable(phi.id,phi.type);

  function invoke(inst) {
    const [id,...args]=inst.args,callee=s.functions.get(id);
    if (!callee || callee.params.length!==args.length) throw Error("Invalid call to %"+id);
    const bind=new Map(),actual=s.uniformInputs.map(id=>"g"+id),selections=[];
    // The descriptor bindings are static in WGSL, but their selector is
    // evaluated in the caller. Pass it across the call as an ordinary
    // value even when the opaque handle is passed on to another function.
    const select=value=>{
      if (!value.items) return value;
      const index="selection"+selections.length;
      selections.push("u32("+value.index+")");
      return {...value,index,items:value.items.map(select)};
    };
    for (const [i,{id:param,type}] of callee.params.entries()) {
      const t=s.type(type),arg=args[i];
      if (physical(t)) actual.push(ref(arg));
      else if (t.kind==="pointer" && t.storage===7) actual.push("&"+pointer(arg).expr);
      else if (t.kind==="pointer" || ["image","combined","sampler"].includes(t.kind))
        bind.set(param,select(object(arg)));
      else actual.push(ref(arg));
    }
    const call=s.compile(callee,bind,selections.length)+"("+actual.concat(selections).join(", ")+")";
    if (s.type(inst.type).kind==="void") emit(call+";");
    else assign(inst,call);
  }

  function composite(id,indices,expr=ref(id)) {
    let p={type:s.defs.get(id),expr};
    for (const i of indices) p=s.step(p,i);
    return p.expr;
  }

  function logicalCopy(src,dst,value) {
    if (s.name(src)===s.name(dst)) return value;
    const t=s.type(dst),from=s.type(src);
    if (t.kind==="struct") return s.name(dst)+"("+t.fields.map((field,i)=>
      logicalCopy(from.fields[i],field,value+".m"+i)).join(", ")+")";
    if (t.kind==="array") return s.name(dst)+"("+Array.from({length:t.count},(_,i)=>
      logicalCopy(from.element,t.element,value+"["+i+"]")).join(", ")+")";
    throw Error("Incompatible OpCopyLogical types");
  }

  function atomic(inst) {
    const {op,type,args:[ptr,,,v,other,expected]}=inst;
    const p=pointer(ptr);
    if (p.shared) s.atomic.add(p.shared);
    else if (p.buffer) p.buffer.atomic=true;
    else throw Error("Unsupported atomic target %"+ptr);
    const address="&"+(p.buffer?s.word(p):p.expr);
    const operand=id=>"bitcast<u32>("+ref(id)+")";
    if (op===228) { emit("atomicStore("+address+", "+operand(v)+");"); return; }
    // WGSL exposes only a weak exchange. Retry spurious failures of a
    // strong exchange. Signed min/max may alias unsigned accesses to the
    // same storage word, so use the same u32 atomic representation.
    if (op===230 || op===236 || op===238) {
      variable(inst.id,type);
      const result="v"+inst.id;
      const minmax=(op===236?"min":"max")+"(bitcast<i32>(old), bitcast<i32>("+ref(v)+"))";
      emit("loop {");
      emit("let old = "+(op===230?operand(expected):"atomicLoad("+address+")")+";");
      emit("let cas = atomicCompareExchangeWeak("+address+", old, "+
        (op===230?operand(other):"bitcast<u32>("+minmax+")")+");");
      emit(result+" = bitcast<"+s.name(type)+">(cas.old_value);");
      emit("if (cas.exchanged"+(op===230?" || old != cas.old_value":"")+") { break; }");
      emit("}");
      return;
    }
    const fn=({227:"Load",229:"Exchange",231:"CompareExchangeWeak",
      232:"Add",233:"Sub",234:"Add",235:"Sub",237:"Min",239:"Max",240:"And",241:"Or",242:"Xor"})[op];
    if (!fn) throw Error("Unsupported atomic operation "+op);
    const args=op===227 ? [] : op===231 ? [operand(expected),operand(other)] :
      op===232 || op===233 ? ["1u"] : [operand(v)];
    const expr="atomic"+fn+"("+[address,...args].join(", ")+")"+(op===231?".old_value":"");
    assign(inst,s.name(type)==="u32" ? expr : "bitcast<i32>("+expr+")");
  }

  function instruction(inst) {
    if (skip.has(inst)) return;
    const {op,args,type,id}=inst;
    const [a,b,c,...rest]=args;
    switch(op) {
      case 12: {
        if (s.imports.get(a)?.startsWith("NonSemantic.")) return;
        assign(inst,extended(s,inst,ref,store,emit));
        return;
      }
      case 57: invoke(inst); return;
      case 59: {
        const elem=s.type(type).element;
        variable(id,elem);
        pointers.set(id,{type:elem,expr:ref(id),storage:a});
        if (b!==undefined) emit(ref(id)+" = "+ref(b)+";");
        return;
      }
      case 60: {
        const {image}=object(a);
        if (!image) throw Error("Unsupported image atomic target %"+a);
        const pointerFor=s.type(image.type).dim===5?texelAccess:atomicImage;
        pointers.set(id,pointerFor(s,image,op,type,ref(b)));
        return;
      }
      case 61: {
        const p=pointer(a);
        if (loads.has(inst)) {
          // Snapshot each used member at the original load, before any
          // intervening store or control-flow edge.
          for (const extract of loads.get(inst))
            dynamic(extract,p,item=>s.load(s.access(item,extract.args.slice(1))));
        } else if (["sampler","image","combined"].includes(s.type(type).kind)) objects.set(id,p);
        else dynamic(inst,p,item=>s.load(item));
        return;
      }
      case 62: store(a,ref(b)); return;
      case 63: store(a,s.load(pointer(b))); return;
      case 65: case 66: case 67: case 70: {
        const stride=op===67 || op===70;
        let p=pointer(a);
        if (stride) {
          const bytes=s.dec(s.defs.get(a),6)??s.size(p);
          if (!p.buffer || !bytes) throw Error("Missing OpPtrAccessChain stride");
          p=advance(p,ref(b),bytes);
        }
        p=s.access(p,args.slice(stride?2:1).map(index));
        if (physical(s.type(type))) assign(inst,offsetPointer(p));
        else pointers.set(id,p);
        return;
      }
      case 117: case 120:
        if (op===117 ? !physical(s.type(s.defs.get(a))) : !physical(s.type(type)))
          throw Error("Expected PhysicalStorageBuffer pointer");
        assign(inst,ref(a)); return;
      case 68: {
        const p=s.step(pointer(a),b);
        const stride=s.dec(p.type,6);
        assign(inst,"((arrayLength(&"+p.buffer.name+") * 4u - "+p.offset+"u) / "+stride+"u)");
        return;
      }
      case 77: assign(inst,ref(a)+"["+ref(b)+"]"); return;
      case 78: case 82: {
        const base=op===78?a:b,value=op===78?b:a;
        variable(id,type);
        assign(inst,ref(base));
        emit(composite(base,op===78?[index(c)]:[c,...rest],ref(id))+" = "+ref(value)+";");
        return;
      }
      case 79: {
        const length=s.type(s.defs.get(a)).count;
        const values=args.slice(2).map(i=>i===0xffffffff ? s.name(s.type(type).element)+"()" :
          ref(i<length?a:b)+"["+(i<length?i:i-length)+"]");
        assign(inst,s.name(type)+"("+values.join(", ")+")");
        return;
      }
      case 80: assign(inst,s.name(type)+"("+args.map(ref).join(", ")+")"); return;
      case 81: assign(inst,composite(a,args.slice(1))); return;
      case 400: assign(inst,logicalCopy(s.defs.get(a),type,ref(a))); return;
      case 83:
        if (objects.has(a)) objects.set(id,object(a));
        else if (s.type(type).kind==="pointer" && !physical(s.type(type))) pointers.set(id,pointer(a));
        else assign(inst,ref(a));
        return;
      case 86: objects.set(id,pair(object(a),object(b))); return;
      case 100: objects.set(id,object(a)); return;
      case 218: case 219: case 220: case 221: {
        if (s.opts.stage!=="geometry" || op>=220 && s.constants.get(a)!==0)
          throw Error("Invalid or unsupported geometry output stream");
        emit(op===218 || op===220 ? "emitVertex();" : "stripLength=0u;");
        return;
      }
      case 224: case 225: {
        const mask=s.constants.get(op===224?c:b);
        if (mask&0x40) emit("storageBarrier();");
        if (mask&0x800) emit("textureBarrier();");
        if ((mask&0x100) || op===224 && !mask) emit("workgroupBarrier();");
        return;
      }
      case 5380: emit("discard;"); return;
    }
    if (op>=87 && op<=107) dynamic(inst,object(a),obj=>imageExpression(s,op,type,args,obj,ref));
    else if (op>=227 && op<=242) atomic(inst);
    else if (op>=333 && op<=366) assign(inst,subgroup(s,inst,ref));
    else assign(inst,arithmetic(s,inst,ref));
  }

  controlFlow(fn,{ref,emit,instruction,constant:id=>s.constants.get(id),s});
  const result=s.name(fn.result);
  return ["fn "+variant+"("+params.join(", ")+")"+(result==="void"?"":" -> "+result)+" {",
    ...variables,...statements,"}"].join("\n");
}

// A pipeline may specialize the same module with different constants,
// layouts and viewport signs. Keep all translation state per invocation.
export function translate(spirv,opts) {
  if (opts.raster) return rasterShader(opts);
  const module=parseModule(spirv,opts);
  // SPIR-V types alone need not distinguish depth from float samples or
  // mark a storage buffer atomic. When later instructions reveal that
  // information, re-emit earlier loads with their final WGSL types.
  const depth=new Set(),atomic=new Set();
  for (;;) {
    const s=new Resources(module,opts);
    s.depth=depth;
    s.atomic=atomic;
    const before=depth.size+atomic.size;
    const result=compile(s,opts);
    if (depth.size+atomic.size===before) return result;
  }
}

function compile(s,opts) {
  // Passing uniform builtins through private mutable globals erases the
  // workgroup uniformity information required for barrier validation.
  s.uniformInputs=s.entry.interfaces.filter(id=>[24,26].includes(s.dec(id,11)));
  const active=new Set(),functions=new Map(),variants=new Map();
  s.compile=(fn,bound=new Map(),selectionCount=0)=>{
    const key=fn.id+":"+JSON.stringify([...bound]);
    if (functions.has(key)) return variants.get(key);
    if (active.has(fn.id)) throw Error("Recursive shader function %"+fn.id);
    active.add(fn.id);
    const name="func"+fn.id+(bound.size?"b"+variants.size:"");
    variants.set(key,name);
    functions.set(key,compileFunction(s,fn,name,bound,selectionCount));
    active.delete(fn.id);
    return name;
  };
  s.compile(s.functions.get(s.entry.id));
  const main=preRasterEntry(s)??entryPoint(s);
  for (const r of s.resources.values()) if (r.atomic) s.atomic.add(r.name);
  const {lines,bindings,internal}=s.declarations();
  const requires=[...s.features];
  const directives=requires.map(f=>"enable "+(f==="shader-f16"?"f16":f.replaceAll("-","_"))+";");
  if (opts.stage==="fragment") directives.push("diagnostic(off, derivative_uniformity);");
  // A Vulkan reduction operates on the lanes active at this instruction,
  // including those in a divergent branch. Workgroup barriers still
  // require uniform control flow and keep their independent diagnostics.
  if (s.features.has("subgroups")) directives.push("diagnostic(off, subgroup_uniformity);");
  const wgsl=[...directives,...s.structs.values(),...lines,...s.helpers.values(),...functions.values(),main].join("\n");
  return {wgsl,entryPoint:"main",bindings,requires,
    ...(internal.length && {internal}),
    ...(s.expansion && {expansion:s.expansion}),
    ...(s.fetchSamplers && {fetchSamplers:[...s.fetchSamplers.values()]}),
    ...(s.varyings.length && {varyings:s.varyings}),
    ...(s.pushConstantSize && {pushConstantSize:s.pushConstantSize,pushSlot:opts.pushSlot})};
}
