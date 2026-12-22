// SPDX-License-Identifier: MIT
import {vertexInputs} from "./vertex-fetch.js";
import {lineClip} from "./interface.js";

// WebGPU cannot write storage buffers in a vertex shader and has no
// geometry stage. Run those stages on the GPU before rasterization.
// Each invocation owns a fixed, disjoint span of records. Emitting a
// vertex stores the strip length with it. A new strip starts at length 1.
// The raster stage uses those lengths to skip incomplete primitives.
function stageFields(s) {
  const inputs=[],outputs=[];
  function walk(id,expr,input,dec,location=dec(30)) {
    const t=s.type(id),bi=dec(11);
    if (bi===undefined && t.fields) {
      for (const [i,field] of t.fields.entries()) {
        const member=n=>s.member(id,i,n)??(n===30?undefined:dec(n));
        location=walk(field,expr+".m"+i,input,member,member(30)??location);
      }
      return location;
    }
    if (bi===undefined && (t.kind==="array" || t.kind==="matrix")) {
      for (let i=0;i<t.count;i++) location=walk(t.element,expr+"["+i+"]",input,dec,location);
      return location;
    }
    if (!input && bi!==undefined && !s.writes.has(expr) && !s.writes.has(expr.split(".")[0]))
      return location;
    if (bi===undefined && location===undefined) throw Error("Missing stage location for "+expr);
    const key=bi===undefined?"a"+location:"b"+bi;
    const interpolation=s.component(id).kind==="int" || dec(14)?"flat":
      (dec(13)?"linear, ":"perspective, ")+(dec(17)?"sample":dec(16)?"centroid":"center");
    const size=16*Math.ceil(s.size({type:id})/16);
    (input?inputs:outputs).push({expr,bi,location,key,interpolation,size,type:s.name(id),count:t.count??1});
    return bi===undefined?location+1:location;
  }
  let lanes=0;
  for (const id of s.entry.interfaces) {
    const g=s.globals.get(id);
    if (!g || ![1,3].includes(g.storage) || !s.variables.has(id)) continue;
    let type=g.type,expr="g"+id;
    if (s.opts.stage==="geometry" && g.storage===1 && s.type(type).kind==="array") {
      lanes=s.type(type).count;
      expr+="[lane]";
      type=s.type(type).element;
    }
    walk(type,expr,g.storage===1,n=>s.dec(id,n));
  }
  return {inputs,outputs,lanes};
}

const record=(name,fields)=>[
  "struct "+name+" {",
  "  @size(16) stripLength: u32,",
  ...fields.map(f=>"  @size("+f.size+") "+f.key+": "+f.type+","),
  "}",
].join("\n");

const params=n=>"struct Parameters { counts:vec4u, first:vec4u, draw:vec4u, viewport:vec4f,"+
  (n?" streams:array<vec4u, "+n+">,":"")+" }";

function declare(opts,internal,code,name,kind,type) {
  const slot=opts.internalSlot??{group:0,binding:0};
  // The physical address and color snapshot slots are shared by stages.
  const binding=slot.binding+10+internal.filter(b=>b.primitive).length;
  internal.push({internal:name,group:slot.group,wgslBinding:binding,kind,primitive:true});
  const mode=kind==="uniform"?"uniform":kind==="storage"?"storage, read_write":"storage, read";
  code.push("@group("+slot.group+") @binding("+binding+") var<"+mode+"> "+name+": "+type+";");
}

// Primitive assembly in Vulkan order, including alternating strip winding.
const primitiveIndex=[
  "fn primitiveVertex(prim:u32, i:u32, odd:bool) -> u32 {",
  "  switch params.draw.z {",
  "    case 0u: { return prim; }",
  "    case 1u: { return prim*2u+i; }",
  "    case 2u: { return prim+i; }",
  "    case 3u: { return prim*3u+i; }",
  "    case 4u: { return prim+select(i,3u-i,odd && i!=0u); }",
  "    case 5u: { return select(prim+1u+i,0u,i==2u); }",
  "    case 6u: { return prim*4u+i; }",
  "    case 7u: { return prim+i; }",
  "    case 8u: { return prim*6u+i; }",
  "    default: { return 2u*prim+i; }",
  "  }",
  "}",
].join("\n");

function vertexStage(s,inputs,bindings,code) {
  const init=vertexInputs(s,inputs,bindings,code);
  declare(s.opts,s.internal,code,"indices","read-only-storage","array<u32>");
  for (const binding of bindings)
    declare(s.opts,s.internal,code,"vertices"+binding,"read-only-storage","array<u32>");
  return [
    "  let instance=params.first.y + invocation/params.counts.x;",
    "  let index=params.first.x + invocation%params.counts.x;",
    "  var vertex=index;",
    "  if (params.draw.x!=0u) {",
    "    let byteOffset=params.draw.y+index*params.draw.x;",
    "    let word=indices[byteOffset/4u];",
    "    vertex=select(word,(word >> ((byteOffset&2u)*8u)) & 65535u,params.draw.x==2u)+params.first.z;",
    "  }",
    ...init,
  ];
}

function geometryStage(s,inputs,lanes,code,expansion) {
  const source=s.opts.preRaster.source;
  if (!source) throw Error("Missing vertex stage for geometry pipeline");
  const {invocations,maxVertices}=expansion;
  code.push(primitiveIndex,record("VertexInput",source.fields));
  declare(s.opts,s.internal,code,"previousStage","read-only-storage","array<VertexInput>");
  const setup=[
    "  let prim=(invocation/"+invocations+"u)%params.counts.z;",
    "  let base=(invocation/"+invocations+"u)/params.counts.z * params.counts.x;",
    "  writeHead=invocation*"+maxVertices+"u;",
    "  writeEnd=writeHead+"+maxVertices+"u;",
  ];
  const laneInputs=[];
  for (const {key,bi,expr,type} of inputs) {
    if (!expr.includes("[lane]")) {
      const value=bi===7?"prim":bi===8?"invocation%"+invocations+"u":undefined;
      if (!value) throw Error("Unsupported geometry built-in "+bi);
      setup.push("  "+expr+" = "+type+"("+value+");");
      continue;
    }
    const field=source.fields.find(f=>f.key===key);
    if (!field && bi===undefined) throw Error("Missing vertex output "+key);
    const value=field?"v."+key:bi===1?"1.0":type+"()";
    laneInputs.push("    "+expr+" = "+value+";");
  }
  if (lanes) setup.push("  for (var lane=0u; lane<"+lanes+"u; lane++) {",
    "    let v=previousStage[base+primitiveVertex(prim,lane,(prim & 1u)!=0u)];",...laneInputs,"  }");
  return setup;
}

export function preRasterEntry(s) {
  const geometry=s.opts.stage==="geometry";
  if (!geometry && s.opts.stage!=="vertex") return;
  const vi=s.opts.preRaster;
  const writes=[...s.resources.values()].some(r=>r.write || r.atomic || r.reflection?.access?.includes("write"));
  const {inputs,outputs,lanes}=stageFields(s);
  if (!geometry && !writes && !vi?.force &&
      !outputs.some(f=>f.bi===10 || f.bi===1 && vi?.topology===0 ||
        vi?.last && f.bi===undefined && f.interpolation==="flat")) return;
  if (!vi) throw Error("Missing pipeline state for pre-raster shader");
  const bindings=[],fields=outputs.map(({expr,...field})=>field);
  const code=[record("VertexRecord",fields)];
  const topology=geometry?(s.execution.has(27)?0:s.execution.has(28)?2:s.execution.has(29)?4:undefined):vi.topology;
  const maxVertices=geometry?s.execution.get(26)?.[0]:1;
  const invocations=geometry?s.execution.get(0)?.[0]??1:1;
  if (topology===undefined || !maxVertices) throw Error("Missing geometry output mode");
  const expansion=s.expansion={geometry,bindings,fields,topology,maxVertices,invocations,
    stride:16+fields.reduce((n,f)=>n+f.size,0)};
  const setup=geometry?geometryStage(s,inputs,lanes,code,expansion):vertexStage(s,inputs,bindings,code);
  code.push(params(bindings.length));
  declare(s.opts,s.internal,code,"params","uniform","Parameters");
  declare(s.opts,s.internal,code,"stageResult","storage","array<VertexRecord>");
  const values=outputs.map(f=>", "+f.expr).join("");
  if (geometry) code.push(
    "var<private> writeHead:u32;",
    "var<private> writeEnd:u32;",
    "var<private> stripLength:u32;",
    "fn emitVertex() {",
    "  if (writeHead>=writeEnd) { return; }",
    "  stripLength++;",
    "  stageResult[writeHead]=VertexRecord(stripLength"+values+");",
    "  writeHead++;",
    "}");
  code.push(
    "@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) gid:vec3u, @builtin(num_workgroups) grid:vec3u) {",
    "  let invocation=gid.x+gid.y*64u*grid.x;",
    "  if (invocation>=params.counts.w) { return; }",
    ...setup,"  func"+s.entry.id+"();");
  if (!geometry) code.push("  stageResult[invocation]=VertexRecord(1u"+values+");");
  code.push("}");
  return code.join("\n");
}

export function primitiveLayout(expansion) {
  const {fields,topology}=expansion;
  const point=topology===0 && fields.some(f=>f.bi===1);
  const arity=topology===0?1:topology<=2?2:3;
  let pointLocation;
  if (point) {
    pointLocation=0;
    while (fields.some(f=>f.location===pointLocation)) pointLocation++;
  }
  return {pointLocation,arity,vertices:point?6:arity,rasterTopology:point?3:arity===1?0:arity===2?1:3};
}

export function rasterShader(opts) {
  const {fields,geometry,last}=opts.raster;
  const {pointLocation,arity,vertices}=primitiveLayout(opts.raster);
  const has=bi=>fields.some(f=>f.bi===bi);
  const internal=[],requires=[];
  const code=[record("VertexRecord",fields),params(0),primitiveIndex];
  declare(opts,internal,code,"params","uniform","Parameters");
  declare(opts,internal,code,"rasterInput","read-only-storage","array<VertexRecord>");
  code.push("struct Outputs {","@builtin(position) pos: vec4f,");
  const finish=[];
  for (const f of fields) {
    if (f.bi===3) {
      code.unshift("enable clip_distances;");
      requires.push("clip-distances");
      code.push("@builtin(clip_distances) distances: "+f.type+",");
      finish.push("output.distances=v."+f.key+";");
    } else if (f.bi===undefined) {
      code.push("@location("+f.location+") @interpolate("+f.interpolation+") "+f.key+": "+f.type+",");
      finish.push("output."+f.key+"=v."+f.key+";");
    }
  }
  if (arity===2 && !has(3) &&
      lineClip(opts.lineClipLimit,fields.filter(f=>f.bi===undefined),"output.pos",code,finish)) {
    code.unshift("enable clip_distances;");
    requires.push("clip-distances");
  }
  if (pointLocation!==undefined) code.push("@location("+pointLocation+") @interpolate(linear, center) point: vec2f,");
  code.push("}",
    "@vertex fn main(@builtin(vertex_index) id:u32) -> Outputs {",
    "var output:Outputs;",
    "output.pos=vec4f(2.0,2.0,2.0,1.0);",
    "let primitiveId=id/"+vertices+"u;",
    "let base=(primitiveId/params.counts.z)*params.counts.x;",
    "let prim=primitiveId%params.counts.z;",
    "var odd=(prim & 1u)!=0u;");
  if (geometry) code.push(
    "let n=rasterInput[base+prim+"+(arity-1)+"u].stripLength;",
    "if (n<"+arity+"u) { return output; }",
    "odd=((n-"+arity+"u) & 1u)!=0u;");
  if (pointLocation!==undefined) code.push("let corner=0u;");
  else {
    code.push("var corner=id%"+arity+"u;");
    // Rotate triangles without changing face orientation. The first
    // WebGPU vertex now supplies Vulkan's selected flat attributes.
    if (last && arity===2) code.push("corner=1u-corner;");
    if (last && arity===3) code.push(
      "let step=select(2u,1u,params.draw.z==5u || (params.draw.z==4u && odd));",
      "corner=(corner+step)%3u;");
  }
  code.push("let v=rasterInput[base+primitiveVertex(prim,corner,odd)];");
  if (has(10)) code.push("if (u32(v.b10)!=params.draw.w) { return output; }");
  code.push("var position="+(has(0)?"v.b0":"output.pos")+";");
  if (opts.flipY) code.push("position.y=-position.y;");
  if (pointLocation!==undefined) code.push(
    "let corners=array<vec2f,6>(vec2f(0,0),vec2f(0,1),vec2f(1,0),vec2f(1,0),vec2f(0,1),vec2f(1,1));",
    "let coord=corners[id%6u];",
    "output.point=coord;",
    "let delta=(coord*2.0-1.0)*vec2f(1.0,-1.0)*v.b1*position.w/params.viewport.xy;",
    "position=vec4f(position.xy+delta,position.zw);");
  code.push("output.pos=position;",...finish,"return output;","}");
  return {wgsl:code.join("\n"),entryPoint:"main",bindings:[],internal,requires};
}
