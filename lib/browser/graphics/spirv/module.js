// SPDX-License-Identifier: MIT
// SPIR-V binary grammar. Keep IDs as map keys, never allocate by the guest's
// bound. The binary may be a subarray of a transport packet.
const model={vertex:0,geometry:3,fragment:4,compute:5};
const decoder=new TextDecoder();
function string(words,start) {
  const bytes=new Uint8Array(words.buffer,words.byteOffset+4*start,4*(words.length-start));
  const end=bytes.indexOf(0);
  if (end<0) throw Error("Unterminated SPIR-V string");
  return [decoder.decode(bytes.subarray(0,end)),start+1+(end>>2)];
}

function decorate(map,key,number,value=1) {
  if (!map.has(key)) map.set(key,new Map());
  map.get(key).set(number,value);
}

const arithmetic=new Map([
  [128,(a,b)=>a+b],[130,(a,b)=>a-b],[132,Math.imul],
  [134,(a,b)=>b ? Math.trunc((a>>>0)/(b>>>0)) : 0],[135,(a,b)=>b ? Math.trunc(a/b) : 0],
  [137,(a,b)=>b ? (a>>>0)%(b>>>0) : 0],[138,(a,b)=>b ? a%b : 0],
  [139,(a,b)=>b ? a-b*Math.floor(a/b) : 0],[126,a=>-a],
  [164,(a,b)=>a===b],[165,(a,b)=>a!==b],[166,(a,b)=>a||b],[167,(a,b)=>a&&b],
  [168,a=>!a],[169,(a,b,c)=>a?b:c],[170,(a,b)=>a===b],[171,(a,b)=>a!==b],
  [172,(a,b)=>(a>>>0)>(b>>>0)],[173,(a,b)=>a>b],[174,(a,b)=>(a>>>0)>=(b>>>0)],[175,(a,b)=>a>=b],
  [176,(a,b)=>(a>>>0)<(b>>>0)],[177,(a,b)=>a<b],[178,(a,b)=>(a>>>0)<=(b>>>0)],[179,(a,b)=>a<=b],
  [194,(a,b)=>a>>>b],[195,(a,b)=>a>>b],[196,(a,b)=>a<<b],[197,(a,b)=>a|b],
  [198,(a,b)=>a^b],[199,(a,b)=>a&b],[200,a=>~a],
  [113,a=>a],[114,a=>a],[115,a=>a],[124,a=>a],
]);

function constantOperation([op,...args],get) {
  if (op===81) return args.slice(1).reduce((x,i)=>x[i],get(args[0]));
  if (op===79) {
    const v=[...get(args[0]),...get(args[1])];
    return args.slice(2).map(i=>v[i]??0);
  }
  const fn=arithmetic.get(op);
  if (!fn) throw Error("Unsupported OpSpecConstantOp "+op);
  const values=args.map(get),vector=values.find(Array.isArray);
  return vector ? vector.map((_,i)=>fn(...values.map(v=>Array.isArray(v)?v[i]:v))) : fn(...values);
}

export function parseModule(bytes,opts) {
  if (!(bytes instanceof Uint8Array) || bytes.length<20 || bytes.length%4)
    throw Error("Invalid SPIR-V length");
  if (bytes.byteOffset%4) bytes=Uint8Array.from(bytes);
  const words=new Uint32Array(bytes.buffer,bytes.byteOffset,bytes.length/4);
  if (words[0]!==0x07230203 || !words[3] || words[4]!==0) throw Error("Invalid SPIR-V header");
  const types=new Map(),defs=new Map(),constants=new Map(),globals=new Map(),functions=new Map();
  const decorations=new Map(),members=new Map(),modes=[],imports=new Map();
  const dec=(id,n)=>decorations.get(id)?.get(n);
  const member=(id,i,n)=>members.get(id+"."+i)?.get(n);
  function type(id) {
    const t=types.get(id);
    if (!t) throw Error("Undefined SPIR-V type %"+id);
    return t;
  }
  function value(id) {
    if (!constants.has(id)) throw Error("Expected constant %"+id);
    return constants.get(id);
  }
  function define(id,t) {
    if (!id || id>=words[3] || defs.has(id)) throw Error("Invalid SPIR-V result id %"+id);
    defs.set(id,t);
  }
  let entry,func,block,volatile=false;
  for (let pos=5;pos<words.length;) {
    const size=words[pos]>>>16,op=words[pos]&65535;
    if (!size || size>words.length-pos) throw Error("Malformed SPIR-V instruction at word "+pos);
    const w=words.subarray(pos+1,pos+size);
    pos+=size;
    const [a,b,c,d,e]=w;
    if ([0,2,3,4,5,6,7,8,10,14,17,317,330,256,257].includes(op)) continue;
    if (op===11) { imports.set(a,string(w,1)[0]); continue; }
    if (op===15) {
      const [name,end]=string(w,2);
      if (model[opts.stage]===a && name===(opts.entryPoint??"main"))
        entry={id:b,interfaces:[...w.subarray(end)]};
      continue;
    }
    if (op===16 || op===331) { modes.push({id:a,mode:b,args:[...w.subarray(2)]}); continue; }
    if (op===71) { if (b===21) volatile=true; decorate(decorations,a,b,c); continue; }
    if (op===72) { if (c===21) volatile=true; decorate(members,a+"."+b,c,d); continue; }
    if (op===39) continue; // OpTypeForwardPointer is completed by OpTypePointer.
    if (op>=19 && op<=33) {
      define(a,0);
      const kind=["void","bool","int","float","vector","matrix","image","sampler","combined","array","runtime","struct","opaque","pointer","function"][op-19];
      const t={id:a,kind};
      if (op===21 || op===22) Object.assign(t,{bits:b,signed:!!c});
      if (op===23 || op===24) Object.assign(t,{element:b,count:c});
      if (op===25) Object.assign(t,{element:b,dim:c,depth:d,arrayed:!!e,ms:!!w[5],storage:w[6]===2,format:w[7]});
      if (op===27 || op===28 || op===29) t.element=b;
      if (op===28) t.count=value(c);
      if (op===30) t.fields=[...w.subarray(1)];
      if (op===32) Object.assign(t,{storage:b,element:c});
      types.set(a,t);
      continue;
    }
    if ((op>=41 && op<=52) || op===1) {
      define(b,a);
      const t=type(a),spec=opts.spec?.[dec(b,1)];
      let v;
      if (op===1 || op===46) v=null;
      else if (op===44 || op===51) v=[...w.subarray(2)].map(value);
      else if (op===52) v=constantOperation(w.subarray(2),value);
      else if (t.kind==="bool") v=spec===undefined ? op===41 || op===48 : !!spec;
      else if (spec!==undefined) v=spec;
      else if (t.kind==="float") {
        const data=new DataView(w.buffer,w.byteOffset+8);
        v=t.bits===64 ? data.getFloat64(0,true) : t.bits===16 ? data.getFloat16(0,true) : data.getFloat32(0,true);
      } else v=c;
      if (t.kind==="int" && v!==null)
        v=t.bits===64 ? [v>>>0,spec===undefined?d:Math.floor(v/4294967296)>>>0] : t.signed ? v|0 : v>>>0;
      constants.set(b,v);
      continue;
    }
    if (op===59 && !func) { define(b,a); globals.set(b,{id:b,type:type(a).element,storage:c,init:d}); continue; }
    if (op===54) {
      define(b,a);
      func={id:b,result:a,params:[],blocks:new Map()};
      functions.set(b,func);
      continue;
    }
    if (op===56) { func=block=undefined; continue; }
    if (!func) throw Error("Unsupported module instruction "+op);
    if (op===55) { define(b,a); func.params.push({type:a,id:b}); continue; }
    if (op===248) {
      define(a,0);
      block={id:a,phis:[],ops:[]};
      func.first??=a;
      func.blocks.set(a,block);
      continue;
    }
    if (!block) throw Error("Missing SPIR-V basic block");
    if (op===246 || op===247) {
      block.merge=a;
      if (op===246) block.next=b;
      continue;
    }
    if ((op>=249 && op<=255) || op===4416) { block.end={op,args:[...w]}; continue; }
    const result=![62,63,64,99,218,219,220,221,224,225,228,5380].includes(op);
    if (result) define(b,a);
    const inst={op,args:[...w.subarray(result ? 2 : 0)],type:result?a:undefined,id:result?b:undefined};
    if (op===245) block.phis.push(inst);
    else block.ops.push(inst);
  }
  if (!entry || !functions.has(entry.id)) throw Error("Missing SPIR-V "+opts.stage+" entry point "+(opts.entryPoint??"main"));
  let workgroup=[1,1,1];
  const execution=new Map();
  for (const {id,mode,args} of modes) if (entry.id===id) {
    execution.set(mode,args);
    if (mode===17) workgroup=args;
    if (mode===38) workgroup=args.map(value);
  }
  for (const [id,v] of constants) if (dec(id,11)===25 && Array.isArray(v)) workgroup=v;
  // Rebase both decorations together. Opaque function arguments, separate
  // samplers and descriptor arrays must all see the same remapped slot.
  if (opts.descriptorMap) for (const [id] of globals) {
    if (dec(id,33)===undefined) continue;
    const slot=opts.descriptorMap[(dec(id,34)??0)+"."+dec(id,33)];
    if (!slot) continue;
    decorate(decorations,id,34,slot.set);
    decorate(decorations,id,33,slot.binding);
  }
  return {type,defs,constants,globals,functions,dec,member,entry,imports,workgroup,execution,volatile};
}
