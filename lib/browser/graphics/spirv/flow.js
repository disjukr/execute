// SPDX-License-Identifier: MIT
// Reconstruct structured WGSL from the merge and continue targets, keeping
// real loops and branches (in particular for workgroup barriers). Phi copies
// happen on the incoming edge, in parallel, before any break or continue.
export function controlFlow(fn,ctx) {
  const {ref,emit,instruction,constant,s}=ctx;
  const active=new Set(),arrived=new Set(),switches=[];
  const get=id=>{
    const b=fn.blocks.get(id);
    if (!b?.end) throw Error("Incomplete SPIR-V block %"+id);
    return b;
  };
  function phi(from,to) {
    const dest=get(to);
    const moves=[];
    for(const {id,args} of dest.phis) {
      const i=args.findIndex((v,i)=>i%2===1 && v===from);
      if (i<0) throw Error("Missing OpPhi edge "+from+" to "+to);
      const source=args[i-1];
      if (source!==id) moves.push([id,ref(source)]);
    }
    if (!moves.length) return;
    emit("{");
    for (const [id,value] of moves) emit("let next"+id+" = "+value+";");
    for (const [id] of moves) emit("v"+id+" = next"+id+";");
    emit("}");
  }
  function edge(from,to,stop,loop) {
    phi(from,to);
    arrived.add(to);
    if (to===stop) return;
    if (to===switches.at(-1)?.merge) { emit("break;"); return; }
    if (to===loop?.merge) {
      const sw=switches.at(-1);
      if (sw && sw.loop===loop) {
        sw.exitsLoop=true;
        emit("exit"+sw.id+" = true;");
      }
      emit("break;");
      return;
    }
    if (to===loop?.next || to===loop?.head) {
      if (!loop.continuing) emit("continue;");
      return;
    }
    visit(to,stop,loop);
  }
  function visit(id,stop,loop) {
    if (active.has(id)) throw Error("Unstructured branch to %"+id);
    active.add(id);
    const b=get(id);
    if (b.next!==undefined) {
      const inner={merge:b.merge,head:id,next:b.next};
      emit("loop {");
      body(b,b.next,inner);
      if (b.next!==id) {
        emit("continuing {");
        visit(b.next,id,{...inner,continuing:true});
        emit("}");
      }
      emit("}");
      if (b.merge!==stop && arrived.has(b.merge)) visit(b.merge,stop,loop);
    } else body(b,stop,loop);
    active.delete(id);
  }
  function body(b,stop,loop) {
    const {id,end:{op,args}}=b;
    for (const inst of b.ops) instruction(inst);
    const [a,y,n]=args;
    const merge=b.next===undefined ? b.merge : undefined;
    const go=dest=>edge(id,dest,merge??stop,loop);
    if (op===249) go(a);
    else if (op===250) {
      const cond=ref(a);
      if (loop?.continuing && (y===loop.merge || n===loop.merge)) {
        const escape=y===loop.merge;
        const test=escape?cond:"!("+cond+")";
        emit("if ("+test+") {");
        phi(id,loop.merge);
        emit("} else {");
        go(escape?n:y);
        emit("}");
        emit("break if "+test+";");
        return;
      }
      // Keep an early continue and the remaining work in sibling branches
      // when both flow directly into the loop's continuing block. This lets
      // the WGSL uniformity analysis see all invocations reconverge.
      const skip=y===merge?n:y;
      // An immediate bounds-check return can make a following barrier
      // appear divergent. Reconverge all lanes first. Neither branch does
      // any work before this barrier sequence, so no accesses cross it.
      if (constant(a)===undefined && merge!==undefined && (y===merge || n===merge) && !loop && merge!==stop &&
          get(skip).end.op===253 && !get(skip).ops.length && !get(skip).phis.length) {
        const join=get(merge);
        let i=0;
        while ([224,225].includes(join.ops[i]?.op)) i++;
        if (i && !join.phis.length && join.next===undefined) {
          for (const inst of join.ops.slice(0,i)) instruction(inst);
          emit("if ("+(skip===y?cond:"!("+cond+")")+") { return; }");
          body({...join,ops:join.ops.slice(i)},stop,loop);
          return;
        }
      }
      if (merge!==undefined && (y===merge || n===merge) && loop && stop===loop.next &&
          get(skip).end.op===249 && get(skip).end.args[0]===stop) {
        emit("if ("+cond+") {");
        edge(id,y,stop,loop);
        emit("} else {");
        edge(id,n,stop,loop);
        emit("}");
        return;
      }
      if (constant(a)!==undefined) go(constant(a)?y:n);
      else {
        emit("if ("+cond+") {");
        go(y);
        emit("} else {");
        go(n);
        emit("}");
      }
    } else if (op===251) {
      const targets=new Map();
      const signed=s.type(s.defs.get(a)).signed;
      for (let i=2;i<args.length;i+=2) {
        const label=args[i+1];
        if (!targets.has(label)) targets.set(label,[]);
        targets.get(label).push(signed?(args[i]|0)+"i":args[i]+"u");
      }
      // SPIR-V permits a nested if to exit the enclosing switch directly.
      // A branch to the loop merge has to leave the switch first.
      const sw={id,merge,loop};
      switches.push(sw);
      if (loop) emit("var exit"+id+" = false;");
      emit("switch "+ref(a)+" {");
      for(const [label,values] of targets) {
        emit("case "+values.join(", ")+": {");
        go(label);
        emit("}");
      }
      emit("default: {");
      go(y);
      emit("} }");
      switches.pop();
      if (sw.exitsLoop) {
        emit("if (exit"+id+") {");
        const outer=switches.at(-1);
        if (outer && outer.loop===loop) {
          outer.exitsLoop=true;
          emit("exit"+outer.id+" = true;");
        }
        emit("break; }");
      }
    } else if (op===252 || op===4416) {
      emit("discard;");
      emit(s.type(fn.result).kind==="void"?"return;":"return "+s.name(fn.result)+"();");
    } else if (op===253) emit("return;");
    else if (op===254) emit("return "+ref(a)+";");
    else if (op===255) {
      if (s.type(fn.result).kind!=="void") emit("return "+s.name(fn.result)+"();");
    } else throw Error("Missing terminator for %"+id);
    if (merge!==undefined && merge!==stop && arrived.has(merge)) visit(merge,stop,loop);
  }
  visit(fn.first);
}

// A value used in another basic block may outlive the braces enclosing
// its definition. Reserve function-scope temporaries just for these values.
export function crossingValues(fn) {
  const owners=new Map(),cross=new Set();
  for (const b of fn.blocks.values()) {
    for (const phi of b.phis) cross.add(phi.id);
    for (const {id} of b.ops) if (id) owners.set(id,b.id);
  }
  for (const b of fn.blocks.values()) {
    for (const {args} of [...b.ops,...b.phis,b.end]) {
      for (const v of args) if (owners.has(v) && owners.get(v)!==b.id) cross.add(v);
    }
  }
  return cross;
}
