// SPDX-License-Identifier: MIT
import {Layout} from "./layout.js";
import {addressLookup} from "./physical.js";

// Vulkan bindings belong to the pipeline layout. Keep the layout's mapping
// stable across stages, even when one stage uses only part of an array.
export class Resources extends Layout {
  variables=new Map();
  resources=new Map();
  writes=new Set();
  internal=[];
  varyings=[];
  pushConstantSize=0;

  global(id) {
    const g=this.globals.get(id);
    if (!g) throw Error("Unknown global %"+id);
    if (this.variables.has(id)) return this.variables.get(id);
    const type=g.type;
    let p={type,expr:"g"+id,storage:g.storage};
    if (g.storage===4) p.shared=p.expr;
    if ([0,2,9,12].includes(g.storage)) {
      const set=this.dec(id,34)??0,binding=this.dec(id,33)??0;
      const push=g.storage===9;
      const array=this.opts.arrays?.[set+"."+binding];
      const descriptor={id,set,binding,storage:g.storage,push,type,array};
      const t=this.type(type);
      p=t.kind==="array" || t.kind==="runtime" ?
        {type,descriptor:{...descriptor,type:t.element},count:t.count??array?.count} :
        this.resource(descriptor);
    } else if (![1,3,4,6].includes(g.storage)) throw Error("Unsupported storage class "+g.storage);
    this.variables.set(id,p);
    return p;
  }

  resource(d,index=0) {
    const {id,set,binding,type,array,push,storage}=d;
    if (array && index>=array.count) throw Error("Descriptor array index out of bounds");
    const group=push ? this.opts.pushSlot?.group??this.opts.pushGroup??0 : set;
    const wgslBinding=push ? this.opts.pushSlot?.binding??0 : (array?.base??2*binding)+index*2;
    const name=storage===0 ? "image"+id+"_"+index : "b"+group+"_"+wgslBinding;
    const reflection={set,binding,group,wgslBinding,...(array && {arrayIndex:index})};
    const t=this.type(type);
    if (storage===0) {
      const object={type,reflection,name,nonWritable:!!this.dec(id,24)};
      if (t.kind==="sampler") {
        // A combined binding may appear as separate texture and sampler
        // variables in a module, sharing one set and binding decoration.
        for (const g of this.globals.values()) {
          if (g.storage!==0 || this.dec(g.id,34)!==set || this.dec(g.id,33)!==binding) continue;
          const base=this.type(g.type);
          if (base.kind==="image" || base.kind==="array" && this.type(base.element).kind==="image") {
            object.reflection.wgslBinding++;
            break;
          }
        }
        return {type,sampler:object};
      }
      if (t.kind==="combined") return {type,image:{...object,type:t.element},
        sampler:{...object,name:name+"s",reflection:{...reflection,wgslBinding:wgslBinding+1}}};
      return {type,image:object};
    }
    let buffer=this.resources.get(name);
    if (!buffer) {
      const uniform=push || storage===2 && !this.dec(type,3);
      buffer={type,name,reflection,uniform,push,atomic:this.atomic.has(name)};
      this.resources.set(name,buffer);
    } else if (buffer.uniform && this.size({type})>this.size({type:buffer.type})) buffer.type=type;
    return {buffer,type,offset:0,storage};
  }

  access(p,indices) {
    for(const index of indices) {
      if (p.descriptor) {
        const {type,descriptor,count}=p;
        if (Number.isInteger(index)) {
          p=this.resource(descriptor,index);
        } else {
          if (!count || count>this.opts.arrays?.[descriptor.set+"."+descriptor.binding]?.count)
            throw Error("Missing descriptor array size for %"+descriptor.id);
          const items=Array.from({length:count},(_,i)=>this.resource(descriptor,i));
          p={type:this.type(type).element,items,index};
        }
      } else if (p.items) {
        const items=p.items.map(x=>this.step(x,index));
        p={type:items[0].type,items,index:p.index};
      } else p=this.step(p,index);
    }
    return p;
  }

  declare(object,kind,syntax,extra={}) {
    const {name,reflection:{group,wgslBinding}}=object;
    const reflection={...object.reflection,kind,...extra};
    const decl="@group("+group+") @binding("+wgslBinding+") "+syntax.replace("$",name)+";";
    const previous=this.resources.get(name);
    if (previous && previous.decl!==decl)
      throw Error("Incompatible uses of descriptor "+group+"."+wgslBinding+": "+previous.decl+" and "+decl);
    this.resources.set(name,{decl,reflection});
    return name;
  }

  sharedType(type) {
    const t=this.type(type);
    if (t.kind==="array") return "array<"+this.sharedType(t.element)+", "+t.count+">";
    if (t.kind==="int" && t.bits===32) return "atomic<u32>";
    throw Error("Unsupported atomic workgroup type %"+type);
  }

  declarations() {
    const lines=[],bindings=[],internal=this.internal;
    if (this.subpassPosition) lines.push("var<private> inputPosition: vec4f;");
    if (this.subgroupLane) lines.push("var<private> inputLane: u32;");
    if (this.sampleIndex) lines.push("var<private> inputSample: u32;");
    for (const [id] of this.variables) {
      if (this.uniformInputs.includes(id)) continue;
      const {type,storage,init}=this.globals.get(id);
      if (![1,3,4,6].includes(storage)) continue;
      const name=storage===4 && this.atomic.has("g"+id) ? this.sharedType(type) : this.name(type);
      lines.push("var<"+(storage===4 ? "workgroup":"private")+"> g"+id+": "+name+
        (init!==undefined && storage!==4 ? " = "+this.constant(init):"")+";");
    }
    for(const r of this.resources.values()) {
      if (r.decl) {
        lines.push(r.decl);
        (r.atomicImage?internal:bindings).push(r.reflection);
        continue;
      }
      const {group,wgslBinding}=r.reflection;
      let code="@group("+group+") @binding("+wgslBinding+") ";
      let kind;
      if (r.uniform) {
        if (r.write) throw Error("Store to uniform buffer");
        const slots=Math.max(1,Math.ceil(this.size({type:r.type})/16));
        code+="var<uniform> "+r.name+": array<vec4<u32>, "+slots+">;";
        if (r.push) this.pushConstantSize=Math.max(this.pushConstantSize,slots*16);
        kind="uniform";
      } else {
        const writable=r.write || r.atomic;
        code+="var<storage, "+(writable?"read_write":"read")+"> "+r.name+": array<"+
          (r.atomic?"atomic<u32>":"u32")+">;";
        kind=writable?"storage":"read-only-storage";
      }
      if (r.physical) {
        this.helpers.set("addressWord",addressLookup(r));
        internal.push({...r.reflection,kind});
      } else if (!r.push) bindings.push({...r.reflection,kind});
      lines.push(code);
    }
    return {lines,bindings,internal};
  }
}
