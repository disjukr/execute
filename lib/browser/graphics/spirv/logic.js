// SPDX-License-Identifier: MIT
// VkLogicOp in enum order. The operation is on the color representation
// in the attachment, after conversion and before the component write mask.
const operations=[
  "vec4u(0u)","src & dst","src & ~dst","src",
  "~src & dst","dst","src ^ dst","src | dst",
  "~(src | dst)","~(src ^ dst)","~dst","src | ~dst",
  "~src","~src | dst","~(src & dst)","~vec4u(0u)",
];

function formatInfo(format) {
  const m=/^(?:r|rg|rgba|bgra)(8|16|32)([us])(int|norm)$/.exec(format);
  if (m) return {bits:Array(4).fill(Number(m[1])),signed:m[2]==="s",norm:m[3]==="norm"};
  if (format==="rgb10a2unorm" || format==="rgb10a2uint")
    return {bits:[10,10,10,2],signed:false,norm:format.endsWith("norm")};
  // Floating point and sRGB attachments are passed through.
}

// One FS can write several attachments with different signedness and
// component widths. WebGPU handles BGRA swizzles in the attachment view.
export function logicOutput(s,location,expr,count) {
  const {op,formats,samples}=s.opts.logic;
  const info=formatInfo(formats[location]);
  if (!info || op===3) return expr;
  if (!operations[op]) throw Error("Unknown VkLogicOp "+op);
  const {bits,signed,norm}=info;
  const scalar=norm?"f32":signed?"i32":"u32";
  const name="logic"+location,src="source"+location;
  const scale="vec4f("+bits.map(b=>(2**(b-Number(signed))-1)+".0").join(", ")+")";
  const shifts="vec4u("+bits.map(b=>(32-b)+"u").join(", ")+")";
  const mask="vec4u("+bits.map(b=>(2**b-1)+"u").join(", ")+")";
  function pack(value) {
    if (norm) value="round(clamp("+value+", vec4f("+(signed?"-1.0":"0.0")+"), vec4f(1.0)) * "+scale+")";
    return signed?"bitcast<vec4u>(vec4i("+value+"))":"vec4u("+value+")";
  }
  const unpack=signed?"(bitcast<vec4i>(bits << "+shifts+") >> "+shifts+")":"(bits & "+mask+")";
  const code=["fn "+name+"(value:vec4<"+scalar+">) -> vec4<"+scalar+"> {",
    "  let src = "+pack("value")+";"];
  if (operations[op].includes("dst")) {
    const multisampled=samples>1;
    const slot=s.opts.internalSlot??{group:0,binding:1};
    const binding=slot.binding+1+location;
    const sampleType=norm?(multisampled?"unfilterable-float":"float"):signed?"sint":"uint";
    s.internal.push({internal:src,group:slot.group,wgslBinding:binding,location,
      texture:{sampleType,multisampled,viewDimension:"2d"}});
    const texture=multisampled?"texture_multisampled_2d":"texture_2d";
    code.unshift("@group("+slot.group+") @binding("+binding+") var "+src+": "+texture+"<"+scalar+">;");
    s.subpassPosition=true;
    if (multisampled) s.sampleIndex=true;
    const previous="textureLoad("+src+", vec2i(inputPosition.xy), "+(multisampled?"inputSample":"0")+")";
    code.push("  let dst = "+pack(previous)+";");
  }
  code.push("  let bits = "+operations[op]+";",
    "  return "+(norm?"clamp(vec4f("+unpack+") / "+scale+", vec4f(-1.0), vec4f(1.0))":unpack)+";", "}");
  s.helpers.set(name,code.join("\n"));
  if (count===4) return name+"("+expr+")";
  return name+"(vec4<"+scalar+">("+expr+", "+Array(4-count).fill(scalar+"()").join(", ")+"))."+"xyzw".slice(0,count);
}
