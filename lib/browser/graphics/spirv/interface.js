// SPDX-License-Identifier: MIT
import {logicOutput} from "./logic.js";
// Flatten entry-point blocks into WGSL locations. Shader functions still
// access their original globals, including dynamically indexed varyings.
const builtins=new Map([
  [0,"position"],[3,"clip_distances"],[7,"primitive_index"],[15,"position"],
  [17,"front_facing"],[18,"sample_index"],[20,"sample_mask"],[22,"frag_depth"],
  [24,"num_workgroups"],[26,"workgroup_id"],[27,"local_invocation_id"],
  [28,"global_invocation_id"],[29,"local_invocation_index"],[42,"vertex_index"],[43,"instance_index"],
  [36,"subgroup_size"],[38,"num_subgroups"],[40,"subgroup_id"],[41,"subgroup_invocation_id"],
]);
const unsigned=new Set([7,18,20,29,36,38,40,41,42,43]);

function interpolate(s,location,dec,type) {
  const fromVertex=s.opts.link?.find(x=>x.location===location);
  const interpolation=s.component(type).kind==="int" || dec(14) ? "flat" :
    dec(13) ? "linear" : fromVertex?.interpolation??"perspective";
  const sampling=dec(17) ? "sample" : dec(16) ? "centroid" : fromVertex?.sampling??"center";
  if (s.opts.stage==="vertex") s.varyings.push({location,interpolation,sampling});
  return interpolation==="flat" ? " @interpolate(flat)" :
    " @interpolate("+interpolation+", "+sampling+")";
}

// Lines crossing the eye can project far beyond the viewport. Some
// rasterizers walk the entire projected segment before scissoring.
// Bound it in homogeneous space, leaving a guard band outside the
// visible volume. The GPU clips the line and interpolates its varyings.
// Four distances consume one inter-stage slot, including its location.
export function lineClip(limit,varyings,position,outputs,finish) {
  if (!limit || varyings.length>=limit || varyings.some(v=>v.location>=limit-1)) return false;
  outputs.push("@builtin(clip_distances) lineClip: array<f32, 4>,");
  finish.push("let xy = "+position+".xy * 0.25;",
    "let w = "+position+".w;",
    "output.lineClip = array<f32, 4>(w + xy.x, w - xy.x, w + xy.y, w - xy.y);");
  return true;
}

export function entryPoint(s) {
  const inputs=[],outputs=[],init=[],finish=[];
  const stage=s.opts.stage;
  let invocationIndex,position,sampleIndex,subgroupLane,clipPosition;
  function localIndex() {
    if (!invocationIndex) {
      invocationIndex="in"+inputs.length;
      inputs.push("@builtin(local_invocation_index) "+invocationIndex+": u32");
    }
    return invocationIndex;
  }
  function attribute(type,expr,input,dec,location=dec(30)) {
    const t=s.type(type),bi=dec(11);
    if (bi===undefined) {
      if (t.kind==="struct") {
        for (let i=0;i<t.fields.length;i++) {
          const member=n=>s.member(type,i,n)??(n===30?undefined:dec(n));
          location=attribute(t.fields[i],expr+".m"+i,input,member,member(30)??location);
        }
        return location;
      }
      if (t.kind==="array" || t.kind==="matrix") {
        for(let i=0;i<t.count;i++) location=attribute(t.element,expr+"["+i+"]",input,dec,location);
        return location;
      }
    }
    let attr,name=s.name(type),convert=x=>x;
    if (bi!==undefined) {
      // gl_PerVertex often includes undeclared point size, clip and cull
      // members. Do not enable optional builtins merely by declaring a block.
      if (bi===1 || ([3,4].includes(bi) && !s.writes.has(expr))) return location;
      if (bi===16 && s.opts.pointLocation===undefined) {
        // WebGPU point-list rasterization produces a single pixel.
        init.push(expr+" = vec2f(0.5);");
        return location;
      }
      if (bi===23 && stage==="fragment") {
        // Helper fragments are excluded from the active subgroup ballot.
        s.features.add("subgroups");
        s.subgroupLane=true;
        init.push(expr+" = (subgroupBallot(true)[inputLane >> 5u] & (1u << (inputLane & 31u))) == 0u;");
        return location;
      }
      if (stage==="compute" && [36,38,40,41].includes(bi) && !s.features.has("subgroups")) {
        // The ICD advertises basic subgroup layout only. A partial final
        // subgroup still counts towards NumSubgroups.
        const lanes=s.opts.subgroupSize??1;
        const count=Math.ceil(s.workgroup.reduce((a,b)=>a*b,1)/lanes);
        const value=bi===36 ? lanes+"u" : bi===38 ? count+"u" :
          localIndex()+(bi===40?" / ":" % ")+lanes+"u";
        init.push(expr+" = "+value+";");
        return location;
      }
      if (bi===29) {
        init.push(expr+" = "+localIndex()+";");
        return location;
      }
      if ([4424,4425,4426].includes(bi)) {
        // BaseVertex, BaseInstance and DrawIndex default to zero for a non-indexed single draw.
        s.drawParameters=true;
        return location;
      }
      const builtin=builtins.get(bi);
      if (!builtin && bi!==16) throw Error("Unsupported SPIR-V BuiltIn "+bi);
      if (bi===3) s.features.add("clip-distances");
      if (bi===7) s.features.add("primitive-index");
      if ([36,38,40,41].includes(bi)) s.features.add("subgroups");
      if (bi===20) { expr+="[0]"; type=t.element; }
      if (unsigned.has(bi)) {
        name="u32";
        if (s.name(type)!=="u32") convert=x=>input?"i32("+x+")":"u32("+x+")";
      }
      if (bi===0 && s.opts.flipY) convert=x=>"vec4f("+x+".x, -"+x+".y, "+x+".zw)";
      attr=bi===16?"@location("+s.opts.pointLocation+") @interpolate(linear, center)":"@builtin("+builtin+")";
    } else {
      if (location===undefined) throw Error("Missing location for "+expr);
      attr="@location("+location+")";
      if (input && stage==="vertex" && s.opts.vertexFormats?.[location]===65) {
        // VK_FORMAT_A2B10G10R10_SNORM_PACK32 has no direct WebGPU
        // vertex format. Fetch the packed word, including both alpha bits.
        name="u32";
        convert=x=>{
          const count=t.count??1;
          const values=Array.from({length:count},(_,i)=>{
            const bits=i===3?2:10;
            const v="extractBits(bitcast<i32>("+x+"), "+(i*10)+"u, "+bits+"u)";
            return "max(f32("+v+") / "+(i===3?"1.0":"511.0")+", -1.0)";
          });
          return s.name(type)+"("+values.join(", ")+")";
        };
      }
      if (stage==="vertex" && !input || stage==="fragment" && input)
        attr+=interpolate(s,location,dec,type);
      if (stage==="fragment" && !input && dec(32)!==undefined) {
        attr+=" @blend_src("+dec(32)+")";
        s.features.add("dual-source-blending");
      }
    }
    if (input) {
      const field="in"+inputs.length;
      if (bi===15) position=field;
      if (bi===18) sampleIndex=field;
      if (bi===41) subgroupLane=field;
      inputs.push(attr+" "+field+": "+name);
      const immutable=bi===24 || bi===26;
      init.push((immutable?"let ":"")+expr+" = "+convert(field)+";");
    } else {
      const field="out"+outputs.length;
      if (bi===0) clipPosition="output."+field;
      outputs.push(attr+" "+field+": "+name+",");
      const value=stage==="fragment" && bi===undefined && s.opts.logic
        ? logicOutput(s,location,convert(expr),t.count??1) : convert(expr);
      finish.push("output."+field+" = "+value+";");
    }
    return bi===undefined ? location+1 : location;
  }
  for (const id of s.entry.interfaces) {
    const g=s.globals.get(id);
    if (!g || ![1,3].includes(g.storage) || !s.variables.has(id)) continue;
    attribute(g.type,"g"+id,g.storage===1,n=>s.dec(id,n));
  }
  if (clipPosition && !s.features.has("clip-distances") &&
      lineClip(s.opts.lineClipLimit,s.varyings,clipPosition,outputs,finish)) {
    s.features.add("clip-distances");
  }
  if (s.subgroupLane) {
    if (!subgroupLane) inputs.push("@builtin(subgroup_invocation_id) lane: u32");
    init.unshift("inputLane = "+(subgroupLane??"lane")+";");
  }
  if (s.subpassPosition) {
    if (!position) inputs.push("@builtin(position) fragPosition: vec4f");
    init.push("inputPosition = "+(position??"fragPosition")+";");
  }
  if (s.sampleIndex) {
    if (!sampleIndex) inputs.push("@builtin(sample_index) fragSample: u32");
    init.push("inputSample = "+(sampleIndex??"fragSample")+";");
  }
  let attrs="@"+stage;
  if (stage==="compute") attrs+=" @workgroup_size("+s.workgroup.join(", ")+")";
  const withOutput=outputs.length>0;
  return [
    ...(withOutput ? ["struct Outputs {",...outputs,"}"] : []),
    attrs+" fn main("+inputs.join(", ")+")"+(withOutput?" -> Outputs":"")+" {",
    ...init,"func"+s.entry.id+"("+s.uniformInputs.map(id=>"g"+id).join(", ")+");",
    ...(withOutput ? ["var output: Outputs;",...finish,"return output;"] : []),
    "}",
  ].join("\n");
}
