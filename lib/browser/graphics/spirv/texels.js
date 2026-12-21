// SPDX-License-Identifier: MIT
// A buffer view's format belongs to the descriptor, not the SPIR-V type.
// The Vulkan host supplies its VkFormat, byte offset within the binding,
// element count and byte stride in a vec4u alongside the storage words.
const layouts=[];
for (const [base,count,bits,fp] of [[9,1,8],[16,2,8],[37,4,8],[51,4,8],
    [70,1,16,true],[77,2,16,true],[91,4,16,true]]) {
  for (const [delta,kind] of [[0,"unorm"],[1,"snorm"],[4,"uint"],[5,"sint"],[6,"float"]])
    if (delta!==6 || fp) layouts.push({vk:base+delta,count,bits,kind});
}
for (let i=0;i<12;i++) layouts.push({vk:98+i,count:1+Math.floor(i/3),bits:32,kind:["uint","sint","float"][i%3]});
layouts.push({vk:44,count:4,bits:8,kind:"unorm"},{vk:64,count:4,bits:10,kind:"unorm"},
  {vk:68,count:4,bits:10,kind:"uint"},{vk:122,count:3,bits:11,kind:"float"});

function scalar(kind) { return kind==="uint"?"u32":kind==="sint"?"i32":"f32"; }
function width(bits,i) { return bits===10 && i===3 ? 2 : bits===11 && i===2 ? 10 : bits; }
function mask(bits) { return (2**bits-1)+"u"; }

function readTexel(fmt,word) {
  const {kind,bits,count,vk}=fmt;
  const base=scalar(kind);
  function component(i) {
    if (i>=count) return base+"("+(i===3?1:0)+")";
    const index=vk===44?[2,1,0,3][i]:i;
    const n=width(bits,i),value=word((index*bits)>>>5),shift=(index*bits)%32;
    if (bits===32) return base==="u32" ? value : "bitcast<"+base+">("+value+")";
    if (kind==="sint") return "extractBits(bitcast<i32>("+value+"), "+shift+"u, "+n+"u)";
    if (kind==="uint" || bits===10 || bits===11) {
      const v="extractBits("+value+", "+shift+"u, "+n+"u)";
      if (bits===11) return "unpack2x16float("+v+" << "+(16-n-1)+"u).x";
      return kind==="uint" ? v : "f32("+v+")/"+(2**n-1)+".0";
    }
    return "unpack"+32/bits+"x"+bits+kind+"("+value+")["+shift/bits+"]";
  }
  return "vec4<"+base+">("+[0,1,2,3].map(component).join(", ")+")";
}

function packedWords({kind,bits,count,vk}) {
  if (bits===32)
    return Array.from({length:count},(_,i)=>"bitcast<u32>(value["+i+"])");
  if (kind==="uint" || kind==="sint" || bits===10) {
    const words=[];
    for (let i=0;i<count;i++) {
      const n=width(bits,i),src="value["+i+"]";
      const v=kind==="unorm"?"u32(round(clamp("+src+",0.0,1.0)*"+(2**n-1)+".0))":"bitcast<u32>("+src+")";
      const part="(("+v+" & "+mask(n)+") << "+i*bits%32+"u)";
      const j=i*bits>>>5;
      words[j]=words[j] ? words[j]+" | "+part : part;
    }
    return words;
  }
  const fn="pack"+32/bits+"x"+bits+kind;
  if (bits===8) return [fn+"(value"+(vk===44?".bgra":"")+")"];
  return count===4 ? [fn+"(value.xy)",fn+"(value.zw)"] : [fn+"(value.xy)"];
}

function helper(s,name,buf,params,component,write) {
  const t="vec4<"+component+">";
  const body=[
    "fn "+name+"(index: u32"+(write?", value: "+t:"")+")"+(write?"":" -> "+t)+" {",
    "if (index >= "+params+".z) { return"+(write?"":" "+t+"()")+"; }",
    "let pos = "+params+".y + "+params+".w*index;",
    "let off = pos >> 2u;",
    "let shift = (pos & 3u) * 8u;",
    "switch "+params+".x {",
  ];
  const at=i=>buf.name+"[off+"+i+"u]";
  const word=i=>{
    const v=buf.atomic ? "atomicLoad(&"+at(i)+")" : at(i);
    return i===0 ? "("+v+" >> shift)" : v;
  };
  for (const fmt of layouts) {
    if (scalar(fmt.kind)!==component || (write && fmt.vk===122)) continue;
    body.push("case "+fmt.vk+"u: {");
    if (!write) body.push("return "+readTexel(fmt,word)+";");
    else {
      const size=fmt.bits*fmt.count;
      for (const [i,v] of packedWords(fmt).entries()) {
        if (size<32) {
          // Adjacent invocations can write separate texels of one word.
          body.push("atomicAnd(&"+at(i)+", ~("+mask(size)+" << shift));",
            "atomicOr(&"+at(i)+", (("+v+") & "+mask(size)+") << shift);");
        } else body.push("atomicStore(&"+at(i)+", "+v+");");
      }
    }
    body.push("}");
  }
  body.push("default: {"+(write?"":" return "+t+"();")+"}","}","}");
  s.helpers.set(name,body.join("\n"));
}

export function texelAccess(s,image,op,type,coord,value) {
  const {name,reflection}=image;
  const params=s.declare({name:name+"Params",reflection:{...reflection,wgslBinding:reflection.wgslBinding+1}},
    "uniform","var<uniform> $: vec4u",{texel:"params"});
  if (op===104) return s.name(type)+"("+params+".z)";
  if (![60,95,98,99].includes(op)) throw Error("Unsupported texel buffer opcode "+op);
  const component=s.name(s.type(image.type).element);
  if (!["f32","i32","u32"].includes(component)) throw Error("Invalid texel component "+component);
  let buf=s.resources.get(name);
  if (!buf) {
    buf={name,reflection:{...reflection,texel:"data"},atomic:s.atomic.has(name)};
    s.resources.set(name,buf);
  }
  const write=op===99;
  if (op===60 || write) {
    if (s.opts.stage==="vertex") throw Error("Texel buffer write in a vertex stage requires writable vertex storage");
    buf.atomic=true;
  }
  if (op===60) {
    if (component==="f32") throw Error("Texel atomics require a 32-bit integer");
    return {type:s.type(type).element,buffer:buf,offset:params+".y + u32("+coord+")*4u"};
  }
  const fn=(write?"put_":"get_")+name;
  if (!s.helpers.has(fn)) helper(s,fn,buf,params,component,write);
  return fn+"(u32("+coord+")"+(write?", "+value:"")+")";
}
