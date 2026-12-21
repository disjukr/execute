// SPDX-License-Identifier: MIT
// Some Vulkan samplers cannot be represented by a GPUSampler. Specialize
// loads on their descriptors, applying the address mode to each texel in
// the footprint before filtering. Ordinary draws retain hardware sampling.
export function manualAddress(desc) {
  return desc.unnormalizedCoordinates || desc.addressModeU>=3 || desc.addressModeV>=3 || desc.addressModeW>=3;
}

export function samplingState(s,sampler,required) {
  if (!sampler) throw Error("Missing image sampler");
  const {set,binding,arrayIndex=0}=sampler.reflection;
  const key=[set,binding,arrayIndex].join(".");
  const samplers=s.fetchSamplers??=new Map();
  if (!samplers.has(key) || required) samplers.set(key,{key,set,binding,arrayIndex,required});
  const state=s.opts.fetchSamplers?.[key]??{};
  if (required || manualAddress(state)) return state;
}

function scalar(n) {
  return Math.fround(n).toString()+"f";
}

function wrap(p,n,mode) {
  switch (mode) {
    case 0: return "(("+p+" % "+n+" + "+n+") % "+n+")";
    case 1: {
      const x=wrap(p,"(2*"+n+")",0);
      return "min("+x+",2*"+n+"-1-"+x+")";
    }
    case 4: return "min(max("+p+", -1-"+p+"), "+n+"-1)";
    default: return "clamp("+p+",0,"+n+"-1)";
  }
}

function texelFunction(name,tex,count,layer,result,desc) {
  const int=count===1?"i32":"vec"+count+"i";
  const coords=[],border=[];
  for (let i=0;i<count;i++) {
    const field=count===1?"":"."+"xyz"[i],p="p"+field,n="n"+field;
    const mode=desc["addressMode"+"UVW"[i]]??2;
    if (mode===3) border.push(p+"<0 || "+p+">="+n);
    coords.push(wrap(p,n,mode));
  }
  const color=desc.borderColor??0;
  const missing=color>=4 ? result+"(1)" :
    color>=2 && result!=="f32" ? result+"(0,0,0,1)" : result+"()";
  return [
    "fn "+name+"(p: "+int+", n: "+int+", mip: i32"+(layer?", layer: i32":"")+") -> "+result+" {",
    ...(border.length?["if ("+border.join(" || ")+") { return "+missing+"; }"]:[]),
    "return textureLoad("+tex+", "+int+"("+coords.join(", ")+")"+(layer?", layer":"")+", mip);",
    "}",
  ].join("\n");
}

function levelFunction(name,tex,count,layer,result,desc,compare,gather) {
  const int=count===1?"i32":"vec"+count+"i",float=count===1?"f32":"vec"+count+"f";
  const read=p=>{
    const value=name+"Read("+p+", n, mip"+(layer?", layer":"")+")";
    if (compare) {
      const op=["","<","==","<=",">","!=",">=",""][desc.compareOp];
      return op ? "select(0.0f,1.0f,reference "+op+" "+value+")" : desc.compareOp===7?"1.0f":"0.0f";
    }
    return gather && result!=="f32"?value+"[component]":value;
  };
  const filterable=result.includes("f32");
  const out=gather && result==="f32"?"vec4f":result;
  const pos=desc.unnormalizedCoordinates ? "coord" : "coord * "+float+"(n)";
  const code=[
    "fn "+name+"At(coord: "+float+", delta: "+int+", mip: i32"+(layer?", layer: i32":"")+
      (compare?", reference: f32":gather?", component: i32":"")+", linear: bool) -> "+out+" {",
    "let n = "+int+"(textureDimensions("+tex+", mip));",
    "let pos = "+pos+";",
  ];
  if (gather) {
    const taps=["0,1","1,1","1,0","0,0"].map(p=>read("p + vec2i("+p+")"));
    code.push("let p = vec2i(floor(pos - vec2f(0.5))) + delta;","return "+out+"("+taps.join(", ")+");","}");
    return code.join("\n");
  }
  if (filterable && (desc.magFilter || desc.minFilter)) {
    const mix=(axis,rest)=>{
      if (axis<0) return read("p + "+int+"("+rest.join(", ")+")");
      const a=count===1?"a":"a."+"xyz"[axis];
      return "mix("+mix(axis-1,[0,...rest])+", "+mix(axis-1,[1,...rest])+", "+a+")";
    };
    code.push("if (linear) {",
      "let origin = pos - "+float+"(0.5);",
      "let a = fract(origin);",
      "let p = "+int+"(floor(origin)) + delta;",
      "return "+mix(count-1,[])+";",
      "}");
  }
  code.push("return "+read(int+"(floor(pos)) + delta")+";","}");
  return code.join("\n");
}

export function sampleByLoad(s,t,tex,sampler,desc,{xy,layer,depth,grad,bias,lod,offset,reference,gather,component}) {
  if (t.dim>2 || t.ms || depth && t.dim!==1) throw Error("Unsupported sampled image dimension "+t.dim);
  const compare=reference!==undefined;
  const count=t.dim+1;
  const float=count===1?"f32":"vec"+count+"f",int=count===1?"i32":"vec"+count+"i";
  const result=depth?"f32":"vec4<"+s.name(t.element)+">";
  const out=gather && depth?"vec4f":result;
  const name="sample_"+tex+"_"+sampler.name+(compare?"_cmp":"")+(gather?"_gather":"");
  if (!s.helpers.has(name)) {
    const code=[
      texelFunction(name+"Read",tex,count,layer,result,desc),
      levelFunction(name,tex,count,layer,result,desc,compare,gather),
      "fn "+name+"(coord: "+float+", delta: "+int+", lod: f32"+(layer?", slice: f32":"")+
        (compare?", reference: f32":gather?", component: i32":"")+") -> "+out+" {",
      "let last = i32(textureNumLevels("+tex+")) - 1;",
      "let level = clamp(lod + "+scalar(desc.mipLodBias??0)+", "+scalar(desc.minLod??0)+", "+scalar(desc.maxLod??1000)+");",
      "let linear = select("+!!desc.minFilter+", "+!!desc.magFilter+", level <= 0.0);",
      "let mip = clamp(level, 0.0, f32(last));",
    ];
    if (layer) code.push("let layer = clamp(i32(round(slice)), 0, i32(textureNumLayers("+tex+"))-1);");
    const read=i=>name+"At(coord, delta, "+i+(layer?", layer":"")+
      (compare?", reference":gather?", component":"")+", linear)";
    if (!gather && result.includes("f32") && desc.mipmapMode===1)
      code.push("return mix("+read("i32(mip)")+", "+read("min(i32(mip)+1,last)")+", fract(mip));");
    else code.push("return "+read(gather?"0":"i32(ceil(mip - 0.5))")+";");
    code.push("}");
    s.helpers.set(name,code.join("\n"));
  }
  let level=lod??"0.0f";
  if (!lod && !gather && !desc.unnormalizedCoordinates && (grad || s.opts.stage==="fragment")) {
    const size=float+"(textureDimensions("+tex+"))";
    const [dx,dy]=grad??["dpdx("+xy+")","dpdy("+xy+")"];
    level="log2(max(length("+dx+" * "+size+"), length("+dy+" * "+size+")))";
    if (bias) level+=" + "+bias;
  }
  const args=[xy,offset??int+"()",level];
  if (layer) args.push(layer);
  if (compare) args.push(reference);
  else if (gather) args.push("i32("+component+")");
  return name+"("+args.join(", ")+")";
}
