// SPDX-License-Identifier: MIT
// Vertex input for stages executed as WebGPU compute passes. These are
// the same VkFormat -> GPUVertexFormat mappings as hardware vertex fetch.
function fields(attr) {
  if (attr.format===65 || attr.format===64 || attr.format===68)
    return {kind:attr.format===65?"snorm":attr.format===64?"unorm":"uint",bits:[10,10,10,2]};
  const match=/^(float|sint|uint|unorm|snorm)(8|16|32)(?:x(\d))?(-bgra)?$/.exec(attr.vtx);
  if (!match) throw Error("Unsupported vertex input format "+attr.format);
  return {kind:match[1],bits:Array(Number(match[3]??1)).fill(Number(match[2])),bgra:!!match[4]};
}

// A legal Vulkan offset may place an attribute between WebGPU words.
function readFunction(binding) {
  const words="vertices"+binding;
  return [
    "fn fetch"+binding+"(byteOffset:u32) -> u32 {",
    "  let word=byteOffset / 4u;",
    "  let shift=(byteOffset & 3u) * 8u;",
    "  let low="+words+"[word] >> shift;",
    "  if (shift==0u || word+1u>=arrayLength(&"+words+")) { return low; }",
    "  return low | ("+words+"[word+1u] << (32u-shift));",
    "}",
  ].join("\n");
}

function unpack(kind,value,width,bit) {
  if (kind==="float")
    return width===32?"bitcast<f32>("+value+")":"unpack2x16float("+value+")["+(bit/16)+"]";
  const signed=kind[0]==="s";
  let v=signed?"bitcast<i32>("+value+")":value;
  if (width!==32) v="extractBits("+v+", "+bit+"u, "+width+"u)";
  if (kind==="snorm") return "max(-1.0, f32("+v+") / "+(2**(width-1)-1)+".0)";
  if (kind==="unorm") return "f32("+v+") / "+(2**width-1)+".0";
  return v;
}

export function vertexInputs(s,inputs,bindings,code) {
  const vi=s.opts.preRaster;
  const lines=[];
  for (const input of inputs) {
    const {location,bi,type,count,expr}=input;
    if (bi!==undefined) {
      const value=({5:"vertex",6:"instance",42:"vertex",43:"instance",
        4424:"params.first.z",4425:"params.first.y",4426:"params.first.w"})[bi];
      if (!value) throw Error("Unsupported vertex built-in "+bi);
      lines.push(expr+" = "+type+"("+value+");");
      continue;
    }
    const attr=vi.attributes.find(a=>a.location===location);
    if (!attr) throw Error("Missing vertex attribute "+location);
    const {kind,bits,bgra}=fields(attr);
    const binding=attr.binding;
    if (!bindings.includes(binding)) {
      bindings.push(binding);
      code.push(readFunction(binding));
    }
    const slot="params.streams["+bindings.indexOf(binding)+"]";
    const lane=attr.instance?"instance":"vertex";
    const base="base"+location;
    lines.push("let "+base+"="+slot+".x + "+slot+".y * "+lane+" + "+(attr.offset??0)+"u;");
    const terms=[];
    let offset=0;
    for (const width of bits) {
      const word=Math.floor(offset/32);
      const value="fetch"+binding+"("+base+" + "+word*4+"u)";
      terms.push(unpack(kind,value,width,offset%32));
      offset+=width;
    }
    if (bgra) [terms[0],terms[2]]=[terms[2],terms[0]];
    while (terms.length<count) terms.push(terms.length===3?"1":"0");
    lines.push(expr+" = "+type+"("+terms.slice(0,count).join(", ")+");");
  }
  return lines;
}
