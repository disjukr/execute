// SPDX-License-Identifier: MIT
// Local values use ordinary WGSL types. For interface blocks retain Vulkan's
// explicit offsets and strides, including layouts that have no WGSL struct
// equivalent (for example a row-major matrix followed by a packed scalar).
function add(base,offset) {
  if (base===0) return offset;
  if (offset===0) return base;
  if (typeof base==="number" && typeof offset==="number") return base+offset;
  return "("+uint(base)+" + "+uint(offset)+")";
}
function uint(v) { return typeof v==="number" ? v+"u" : v; }
const times=(i,step)=>typeof i==="number" ? i*step : "u32("+i+") * "+step+"u";
const inSlot=p=>typeof p.offset==="number" ? p.offset&15 : p.inSlot;
const slot=offset=>typeof offset==="number" ? (offset>>>4)+"u" : "("+offset+") / 16u";

export function advance(p,index,stride=1) {
  const delta=times(index,stride);
  const next={...p,offset:add(p.offset,delta)};
  // A dynamic array index preserves the byte within a uniform slot
  // when the element stride is an exact multiple of the slot size.
  if (p.buffer.uniform && typeof next.offset!=="number") {
    const base=inSlot(p);
    next.inSlot=base===undefined ? undefined :
      typeof delta==="number" ? (base+delta)&15 : stride%16===0 ? base : undefined;
  }
  return next;
}

function floatLiteral(v) {
  if (!Number.isFinite(v)) {
    const bits=new Uint32Array(new Float32Array([v]).buffer)[0];
    return "asFloat("+bits+"u)";
  }
  if (Object.is(v,-0)) return "-0.0f";
  return (Number.isInteger(v) && Math.abs(v)<1e21 ? v+".0" : String(v))+"f";
}

export class Layout {
  constructor(module,opts) {
    Object.assign(this,module);
    this.opts=opts;
    this.structs=new Map();
    this.typeNames=new Map();
    this.literals=new Map();
    this.features=new Set();
    this.helpers=new Map();
  }

  name(id) {
    let name=this.typeNames.get(id);
    if (name) return name;
    const t=this.type(id);
    switch (t.kind) {
      case "bool": case "void": name=t.kind; break;
      case "pointer":
        if (t.storage!==5349) throw Error("Unsupported pointer value %"+id);
        name="vec2<u32>";
        break;
      case "int":
        if (t.bits===64) { name="vec2<u32>"; break; }
        if (t.bits>32) throw Error("Unsupported "+t.bits+"-bit integer");
        name=t.signed?"i32":"u32";
        break;
      case "float":
        if (t.bits>32) throw Error("Unsupported "+t.bits+"-bit float");
        if (t.bits===16 && this.opts.features?.includes("shader-f16")) {
          this.features.add("shader-f16");
          name="f16";
        } else name="f32";
        break;
      case "vector": name="vec"+t.count+"<"+this.name(t.element)+">"; break;
      case "matrix": {
        const column=this.type(t.element);
        name="mat"+t.count+"x"+column.count+"<"+this.name(column.element)+">";
        break;
      }
      case "array": name="array<"+this.name(t.element)+", "+t.count+">"; break;
      case "struct": {
        name="S"+id;
        const fields=t.fields.map((field,i)=>"m"+i+": "+this.name(field)+",");
        this.structs.set(id,"struct "+name+" { "+fields.join(" ")+" }");
        break;
      }
      default: throw Error("Cannot materialize "+t.kind+" %"+id+" in WGSL");
    }
    this.typeNames.set(id,name);
    return name;
  }

  component(id) {
    const t=this.type(id);
    return t.kind==="vector" ? this.type(t.element) : t;
  }

  shape(id,leaf) {
    const t=this.type(id);
    return t.kind==="vector" ? "vec"+t.count+"<"+leaf+">" : leaf;
  }

  literal(id,v) {
    const t=this.type(id);
    if (v===null) return this.name(id)+"()";
    if (t.kind==="int" && t.bits===64) return "vec2u("+v[0]+"u,"+v[1]+"u)";
    if (Array.isArray(v)) return this.name(id)+"("+v.map((x,i)=>this.literal(t.fields?.[i]??t.element,x)).join(", ")+")";
    if (t.kind==="bool") return v ? "true":"false";
    if (t.kind==="int") return t.signed ? (v|0)+"i" : (v>>>0)+"u";
    if (t.kind==="float") {
      if (!Number.isFinite(v)) this.helpers.set("asFloat","fn asFloat(bits: u32) -> f32 { return bitcast<f32>(bits); }");
      const s=floatLiteral(v);
      return this.name(id)==="f16" ? "f16("+s+")" : s;
    }
    throw Error("Invalid literal for %"+id);
  }

  constant(id) {
    if (!this.literals.has(id)) this.literals.set(id,this.literal(this.defs.get(id),this.constants.get(id)));
    return this.literals.get(id);
  }

  // Index one logical value, preserving its physical memory layout. For
  // row-major matrices, stepping one column changes just the scalar offset.
  step(p,index) {
    const t=this.type(p.type);
    let type=t.element,offset=0,stride=p.stride,row=p.row,spacing,scale;
    const buffer=!!p.buffer;
    if (t.kind==="struct") {
      if (!Number.isInteger(index) || t.fields[index]===undefined) throw Error("Invalid struct index "+index);
      type=t.fields[index];
      if (buffer) {
        offset=this.member(t.id,index,35);
        if (offset===undefined) throw Error("Missing Offset for %"+t.id+" member "+index);
        stride=this.member(t.id,index,7);
        row=!!this.member(t.id,index,4);
      }
    } else if (t.kind==="array" || t.kind==="runtime") {
      if (buffer) scale=this.dec(t.id,6)??this.size({...p,type});
    } else if (t.kind==="matrix") {
      if (buffer) {
        const scalar=this.size({type:this.type(type).element});
        scale=row?scalar:stride??this.size({type});
        if (row) spacing=stride;
      }
    } else if (t.kind==="vector") {
      if (buffer) scale=p.spacing??this.size({type});
    } else throw Error("Cannot index "+t.kind);
    if (buffer) {
      const next=scale===undefined ? advance(p,offset) : advance(p,index,scale);
      return {...next,type,stride,row,spacing};
    }
    const suffix=t.kind==="struct" ? ".m"+index : "["+index+"]";
    return {...p,type,expr:p.expr+suffix};
  }

  size(p) {
    const t=this.type(p.type);
    if (t.kind==="struct") return t.fields.reduce((bytes,_,i)=>{
      const field=this.step({type:p.type,buffer:true,offset:0},i);
      return Math.max(bytes,field.offset+this.size(field));
    },0);
    if (t.kind==="array") return t.count*(this.dec(t.id,6)??this.size({...p,type:t.element}));
    if (t.kind==="runtime") return 0;
    if (t.kind==="matrix") return (p.row?this.type(t.element).count:t.count)*(p.stride??this.size({type:t.element}));
    if (t.kind==="vector") return t.count*this.size({type:t.element});
    if (t.kind==="pointer" && t.storage===5349) return 8;
    return (t.bits??32)/8;
  }

  word(p) {
    // Storage slots are individual u32s. A uniform array has a required
    // stride of 16 bytes, so index its vec4 slots in two steps.
    const {buffer,offset}=p;
    if (buffer.physical) return buffer.name+"[addressWord("+p.address+", "+uint(offset)+")]";
    const index=typeof offset==="number" ? (offset>>>2)+"u" : "("+offset+") / 4u";
    if (buffer.uniform) {
      const byte=inSlot(p);
      const lane=byte!==undefined ? (byte>>>2)+"u" : "(("+offset+") / 4u) % 4u";
      return buffer.name+"["+slot(offset)+"]["+lane+"]";
    }
    return buffer.name+"["+index+"]";
  }

  load(p) {
    if (p.shared && this.atomic.has(p.shared)) {
      const value="atomicLoad(&"+p.expr+")";
      return this.name(p.type)==="u32" ? value : "bitcast<i32>("+value+")";
    }
    if (!p.buffer) return p.expr;
    const t=this.type(p.type);
    // Read contiguous 32-bit lanes together. Row-major columns, packed
    // scalars and vectors crossing a slot still need individual loads.
    if (p.buffer.uniform && t.kind==="vector" && t.count<=4 && (p.spacing??4)===4) {
      const offset=inSlot(p), element=this.type(t.element);
      if (offset!==undefined && offset%4===0 && offset+4*t.count<=16 &&
          element.bits===32 && (element.kind==="int" || element.kind==="float")) {
        const swizzle=t.count===4 ? "" : "."+"xyzw".slice(offset/4,offset/4+t.count);
        const word=p.buffer.name+"["+slot(p.offset)+"]"+swizzle;
        return element.kind==="int" && !element.signed ? word : "bitcast<"+this.name(p.type)+">("+word+")";
      }
    }
    if (t.count!==undefined || t.fields) {
      const count=t.count??t.fields.length;
      if (t.kind==="array") return this.loadArray(p);
      return this.name(p.type)+"("+Array.from({length:count},(_,i)=>this.load(this.step(p,i))).join(", ")+")";
    }
    let word=this.word(p);
    if (p.buffer.atomic) word="atomicLoad(&"+word+")";
    if (t.kind==="pointer" || t.bits===64) {
      const high=this.word(advance(p,4));
      return "vec2u("+word+", "+(p.buffer.atomic?"atomicLoad(&"+high+")":high)+")";
    }
    if (t.kind==="bool") return "("+word+" != 0u)";
    const name=this.name(p.type);
    if (t.bits<32) {
      const shift="((("+uint(p.offset)+") & 3u) * 8u)";
      if (t.kind==="float") return name+"(unpack2x16float("+word+")["+shift+" / 16u])";
      const source=t.signed ? "bitcast<i32>("+word+")" : word;
      return "extractBits("+source+", "+shift+", "+t.bits+"u)";
    }
    return name==="u32" ? word : "bitcast<"+name+">("+word+")";
  }

  loadArray(p) {
    const t=this.type(p.type),name="load"+p.buffer.name+"_"+p.type+"_"+(p.stride??0)+(p.row?"r":"");
    const pointer=p.address!==undefined;
    if (!this.helpers.has(name)) {
      const type=this.name(p.type);
      const element=this.load(this.step({...p,offset:"base",inSlot:undefined,address:pointer?"addr":undefined},"i"));
      this.helpers.set(name,"fn "+name+"("+(pointer?"addr:vec2u, ":"")+"base:u32) -> "+type+" { var result:"+type+
        "; for(var i=0u;i<"+t.count+"u;i++){ result[i]="+element+"; } return result; }");
    }
    return name+"("+(pointer?p.address+", ":"")+uint(p.offset)+")";
  }

  store(p,expr,write) {
    if (p.shared && this.atomic.has(p.shared)) {
      write("atomicStore(&"+p.expr+", bitcast<u32>("+expr+"));");
      return;
    }
    if (!p.buffer) { write(p.expr+" = "+expr+";"); return; }
    p.buffer.write=true;
    const t=this.type(p.type);
    if (t.kind==="array") {
      const i="j"+p.type;
      write("for (var "+i+"=0u; "+i+"<"+t.count+"u; "+i+"++) {");
      this.store(this.step(p,i),expr+"["+i+"]",write);
      write("}");
    } else if (t.fields || t.count) {
      for (let i=0;i<(t.count??t.fields.length);i++)
        this.store(this.step(p,i),expr+(t.fields?".m"+i:"["+i+"]"),write);
    } else {
      const word=this.word(p);
      if (t.kind==="pointer" || t.bits===64) {
        for (let i=0;i<2;i++) {
          const w=this.word(advance(p,i*4));
          const part=expr+"["+i+"]";
          write(p.buffer.atomic?"atomicStore(&"+w+", "+part+");":w+" = "+part+";");
        }
        return;
      }
      let value=t.kind==="bool" ? "select(0u,1u,"+expr+")" :
        this.name(p.type)==="u32" ? expr : "bitcast<u32>("+expr+")";
      if (t.bits<32) {
        const shift="((("+uint(p.offset)+") & 3u) * 8u)";
        if (t.kind==="float") value="pack2x16float(vec2f(f32("+expr+"),0.0))";
        const mask=(2**t.bits-1)+"u";
        // Independent lanes may be written by different invocations.
        p.buffer.atomic=true;
        write("atomicAnd(&"+word+", ~("+mask+" << "+shift+"));");
        write("atomicOr(&"+word+", ("+value+" & "+mask+") << "+shift+");");
      } else if (p.buffer.atomic) write("atomicStore(&"+word+", "+value+");");
      else write(word+" = "+value+";");
    }
  }
}
