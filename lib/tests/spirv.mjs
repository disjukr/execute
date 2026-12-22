// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {test} from "node:test";
import {translate} from "../browser/graphics/spirv/translate.js";
import {Layout} from "../browser/graphics/spirv/layout.js";
import {descriptorPlan,fetchSamplers,needsSamplerState,packedDescriptors,pushSlot,refineLayout,shaderSlots,tierOneFormat} from "../browser/graphics/vulkan-layout.js";
import {primitiveCount,primitiveOptions} from "../browser/graphics/vulkan-primitives.js";
import {addressWords,atomicVolume,countingVertex,moduleWords,packedVertex,sampleDepth,sampleEdge,solidFragment,splitGeometry,sumWords} from "./fixtures/spirv.js";

test("subgroup reductions and ballot prefixes use the active lanes",()=>{
  const code=moduleWords([
    [17,1], [17,61], [17,63], [17,64], [14,0,1],
    [15,5,10,0x6e69616d,0,8], [16,10,17,32,1,1], [71,8,11,29],
    [19,1], [33,2,1], [21,3,32,0], [20,4], [23,5,3,4], [43,3,6,3],
    [32,7,1,3], [59,7,8,1], [41,4,9],
    [54,1,10,0,2], [248,11], [61,3,12,8], [338,3,13,6,12], [339,5,14,6,9],
    [342,3,15,6,2,14], [354,3,16,6,0,12], [357,3,17,6,0,12], [360,3,18,6,0,12],
    [253], [56],
  ],19);
  const {wgsl,requires}=translate(new Uint8Array(code.buffer),{stage:"compute"});
  assert.deepEqual(requires,["subgroups"]);
  assert.match(wgsl,/@builtin\(subgroup_invocation_id\)/);
  assert.match(wgsl,/subgroupBroadcastFirst\(v12\)/);
  assert.match(wgsl,/subgroupBallot\(true\)/);
  assert.match(wgsl,/countOneBits\(v14 & ballotMask\(inputLane\)\)/);
  for (const operation of ["Min","Max","Or"]) assert.ok(wgsl.includes("subgroup"+operation+"(v12)"));
});

test("consecutive workgroup barriers after an immediate return guard reconverge first",()=>{
  const code=moduleWords([
    [17,1], [14,0,1], [15,5,10,0x6e69616d,0,8], [16,10,17,8,1,1], [71,8,11,29],
    [19,1], [33,2,1], [21,3,32,0], [20,4], [43,3,5,0], [43,3,6,2],
    [32,7,1,3], [59,7,8,1], [43,3,9,264],
    [54,1,10,0,2], [248,11], [61,3,12,8], [170,4,13,12,5], [247,15,0], [250,13,14,15],
    [248,14], [253], [248,15], [225,6,9], [224,6,6,9], [253], [56],
  ],16);
  const {wgsl}=translate(new Uint8Array(code.buffer),{stage:"compute"});
  assert.match(wgsl,/workgroupBarrier\(\);[\s\S]*if \(v13\) \{ return; \}/);
});

test("a runtime descriptor index follows a sampled image through a function call",()=>{
  const code=moduleWords([
    [17,1], [14,0,1], [15,5,20,0x6e69616d,0,14], [16,20,17,2,1,1],
    [71,11,34,0], [71,11,33,0], [71,14,11,29],
    [19,1], [33,2,1], [21,3,32,0], [22,4,32], [23,5,4,4], [43,3,6,2],
    [25,7,4,1,0,0,0,1,0], [27,8,7], [28,9,8,6], [32,10,0,9], [59,10,11,0],
    [32,12,0,8], [32,13,1,3], [59,13,14,1], [33,15,5,8],
    [23,16,4,2], [43,4,17,0], [44,16,18,17,17],
    [54,1,20,0,2], [248,21], [61,3,22,14], [65,12,23,11,22], [61,8,24,23],
    [57,5,25,26,24], [253], [56],
    [54,5,26,0,15], [55,8,27], [248,28], [88,5,29,27,18,2,17], [254,29], [56],
  ],30);
  const {wgsl,bindings}=translate(new Uint8Array(code.buffer),{stage:"compute",arrays:{"0.0":{base:2,count:2}}});
  assert.deepEqual(bindings.map(b=>b.wgslBinding).sort(),[2,3,4,5]);
  assert.match(wgsl,/fn func26b\d+\(selection0: u32\)/);
  assert.match(wgsl,/switch u32\(selection0\)/);
  assert.match(wgsl,/func26b\d+\(u32\(v22\)\)/);
});

test("integer image atomics and read-only cube views use distinct WebGPU resources",()=>{
  const opts={stage:"compute"};
  const atomic=translate(new Uint8Array(atomicVolume.buffer),opts);
  assert.deepEqual(atomic.bindings,[]);
  assert.equal(atomic.internal[0].atomicImage,true);
  assert.match(atomic.wgsl,/atomicAdd[\s\S]*atomicOr/);
  const cube=moduleWords([
    [17,1], [14,0,1], [15,5,12,0x6e69616d,0], [16,12,17,1,1,1],
    [71,9,34,0], [71,9,33,2], [71,9,24],
    [19,1], [33,2,1], [21,3,32,0], [43,3,4,0], [43,3,5,1],
    [23,6,3,3], [25,7,3,3,0,0,0,2,33], [32,8,0,7], [59,8,9,0],
    [23,10,3,4], [44,6,11,4,4,5], [54,1,12,0,2], [248,13], [61,7,14,9],
    [98,10,15,14,11], [253], [56],
  ],16);
  const {wgsl,bindings}=translate(new Uint8Array(cube.buffer),opts);
  assert.equal(bindings[0].viewDimension,"2d-array");
  assert.match(wgsl,/texture_2d_array<u32>/);
  assert.match(wgsl,/textureLoad\(.*\.xy, i32\(.*\[2\]\), 0\)/);
});

test("packed descriptor sets retain array elements, dynamic offsets and later rebindings",()=>{
  const ids=[1,2,3,4,5,6];
  const limits={maxBindGroups:4,maxBindingsPerBindGroup:1000};
  const conn={dev:{limits},get:id=>{
    const count=id===3?2:1;
    return {order:[0,1],bindings:new Map([[0,{count}],[1,{count:1}]]),
      dynamic:id===3?["0:0","0:1","1:0"]:["1:0"]};
  }};
  assert.equal(descriptorPlan(conn,ids.slice(0,4)),undefined);
  const plan=descriptorPlan(conn,ids);
  assert.equal(plan.layouts.length,4);
  const opts={stage:"compute"};
  shaderSlots(conn,ids,opts);
  const {bindings}=translate(new Uint8Array(sampleEdge.buffer),opts);
  const dkey=(b,i)=>b+i*1000;
  const state={
    sets:ids.map(id=>({desc:new Map([[0,{buffer:id}],[1,{imageView:id}],[1000,{buffer:id+10}]])})),
    dyn:ids.map(id=>id===3?[11,22,33]:[id]),
  };
  const packed=packedDescriptors(plan,state,dkey);
  for (const b of bindings) {
    const desc=packed.sets[b.group].desc.get(b.binding);
    if (b.kind==="storage") assert.equal(desc.buffer,1);
    else assert.equal(desc.imageView,6);
  }
  const {set,binding}=plan.descriptorMap["2.0"];
  const layout=plan.layouts[set],index=layout.dynamic.indexOf(binding+":0");
  assert.ok(index>=0);
  assert.deepEqual(packed.dyn[set].slice(index,index+2),[11,22]);
  assert.equal(packed.sets[set].desc.get(dkey(binding,1)).buffer,13);
  state.sets[2]=state.sets[0];
  assert.equal(packedDescriptors(plan,state,dkey).sets[set].desc.get(dkey(binding,1)).buffer,11);
  assert.equal(packed.sets[set].desc.get(dkey(binding,1)).buffer,13);
  for (const slot of [opts.pushSlot,opts.internalSlot]) {
    assert.ok(slot.group<limits.maxBindGroups);
    assert.ok(slot.binding>=2*plan.layouts[slot.group].size);
  }
});

test("Vulkan samplers preserve filtering at the border without specializing ordinary color samples",()=>{
  const input=new Uint8Array(sampleEdge.buffer);
  const res=translate(input,{stage:"compute"});
  assert.match(res.wgsl,/textureSampleLevel/);
  const state={op:"vkCreateSampler",id:99,addressModeU:2,minFilter:1,magFilter:1,borderColor:4};
  const conn={get:id=>{assert.equal(id,99);return {state}}};
  const sets=[];
  sets[5]={desc:new Map([[1,{sampler:99}]])};
  const bind=()=>fetchSamplers(conn,[{res}],sets,b=>b);
  assert.equal(bind(),undefined);
  assert.equal(needsSamplerState([{res}]),false);
  const depth=translate(new Uint8Array(sampleDepth.buffer),{stage:"compute"});
  assert.equal(needsSamplerState([{res},{res:depth}]),true);
  const depthSamplers=fetchSamplers(conn,[{res:depth}],sets,b=>b);
  assert.equal(depthSamplers["5.1.0"].minFilter,1);
  assert.match(translate(new Uint8Array(sampleDepth.buffer),
    {stage:"compute",fetchSamplers:depthSamplers}).wgsl,/mix\(mix\(/);
  state.addressModeU=3;
  const samplers=bind();
  assert.deepEqual(samplers,{"5.1.0":{addressModeU:3,minFilter:1,magFilter:1,borderColor:4}});
  const variant=translate(input,{stage:"compute",fetchSamplers:samplers});
  assert.match(variant.wgsl,/p\.x<0 \|\| p\.x>=n\.x/);
  assert.match(variant.wgsl,/mix\(mix\(/);
  assert.match(variant.wgsl,/textureLoad/);
  assert.doesNotMatch(variant.wgsl,/textureSampleLevel/);
});

test("smooth draws can use the vertex stage even with last-vertex provoking mode",()=>{
  function options(last,interpolation,topology=3) {
    const opts={stage:"vertex",relink:{0:interpolation}};
    primitiveOptions({stages:[{stage:1},{stage:16}],rasterizationState:{provokingVertexLast:last},
      inputAssemblyState:{topology}},opts,[],()=>{});
    return opts.preRaster;
  }
  assert.equal(options(true,"linear, center").force,false);
  assert.equal(options(false,"flat").force,false);
  assert.equal(options(true,"flat").force,true);
  assert.equal(options(false,"perspective, center",5).force,true);
});

test("long line guard planes respect clip features, existing outputs and inter-stage limits",()=>{
  const vertex=location=>moduleWords([
    [17,1], [17,32], [14,0,1], [15,0,10,0x6e69616d,0,6,8,9],
    [71,6,30,0], [71,8,11,0], location===undefined?[71,9,11,3]:[71,9,30,location],
    [19,1], [33,2,1], [22,3,32], [23,4,3,4],
    [32,5,1,4], [59,5,6,1], [32,7,3,4], [59,7,8,3],
    // The second output is either a user location or gl_ClipDistance[1].
    [21,17,32,0], [43,17,13,1], [28,14,3,13], [32,15,3,14], [46,14,16],
    [59,location===undefined?15:7,9,3],
    [54,1,10,0,2], [248,11], [61,4,12,6], [62,8,12], [62,9,location===undefined?16:12], [253], [56],
  ],18);
  const line=(words,topology=1,feature=true,dynamicStates=[])=>{
    const opts={stage:"vertex",flipY:true};
    const device={features:new Set(feature?["clip-distances"]:[]),limits:{maxInterStageShaderVariables:16}};
    primitiveOptions({stages:[{stage:1}],inputAssemblyState:{topology},dynamicState:{dynamicStates}},
      opts,[],()=>{},device);
    return translate(new Uint8Array(words.buffer),opts);
  };
  const free=vertex(14);
  assert.match(line(free).wgsl,/output\.lineClip = array<f32, 4>/);
  assert.deepEqual(line(free,2).requires,["clip-distances"]);
  assert.deepEqual(line(vertex(15)).requires,[]);
  assert.deepEqual(line(free,1,false).requires,[]);
  assert.deepEqual(line(free,1,true,[1000267002]).requires,[]);
  assert.deepEqual(line(free,3).requires,[]);
  const existing=line(vertex());
  assert.match(existing.wgsl,/@builtin\(clip_distances\)/);
  assert.doesNotMatch(existing.wgsl,/lineClip/);
  const fields=[{bi:0,key:"b0",size:16,type:"vec4f"}];
  const generated=translate(new Uint8Array(free.buffer),{stage:"vertex",
    raster:{topology:1,last:true,fields},lineClipLimit:16});
  assert.deepEqual(generated.requires,["clip-distances"]);
  assert.match(generated.wgsl,/let xy = output\.pos\.xy/);
  assert.match(generated.wgsl,/corner=1u-corner/);
});

test("pre-raster shaders count each indexed invocation once and cut geometry strips",()=>{
  const opts={stage:"vertex",preRaster:{topology:3,attributes:[{binding:2,location:0,vtx:"float32x4"}]}};
  const vs=translate(new Uint8Array(countingVertex.buffer),opts);
  assert.deepEqual(vs.expansion.bindings,[2]);
  assert.match(vs.wgsl,/@compute @workgroup_size\(64\)/);
  assert.match(vs.wgsl,/atomicAdd/);
  const gs=translate(new Uint8Array(splitGeometry.buffer),{stage:"geometry",preRaster:{source:vs.expansion}});
  assert.equal(gs.expansion.maxVertices,6);
  assert.equal(gs.expansion.topology,4);
  assert.equal(gs.wgsl.match(/emitVertex\(\);/g).length,6);
  assert.equal(gs.wgsl.match(/stripLength=0u;/g).length,2);
  const raster=translate(new Uint8Array(splitGeometry.buffer),
    {stage:"vertex",raster:{...gs.expansion,last:true},flipY:true});
  assert.match(raster.wgsl,/if \(n<3u\)/);
  assert.match(raster.wgsl,/v\.b10\)!=params\.draw\.w/);
  assert.match(raster.wgsl,/@interpolate\(flat\)/);
  assert.deepEqual(Array.from({length:10},(_,i)=>primitiveCount(i,8)),[8,4,7,2,6,6,2,5,1,2]);
  assert.equal(primitiveCount(4,1),0);
});

test("Vulkan logic operations act on fixed-point target bits and share fragment inputs",()=>{
  const fragment=(format,op,samples=1)=>translate(new Uint8Array(solidFragment.buffer),
    {stage:"fragment",logic:{op,formats:[format],samples}});
  for (let op=0;op<16;op++) {
    const res=fragment("rgba8unorm",op);
    assert.equal(!!res.internal,![0,3,12,15].includes(op));
    assert.equal(res.wgsl.includes("logic0("),op!==3);
  }
  const ms=fragment("rgb10a2unorm",6,4);
  assert.match(ms.wgsl,/texture_multisampled_2d<f32>/);
  assert.match(ms.wgsl,/vec4u\(1023u, 1023u, 1023u, 3u\)/);
  assert.match(ms.wgsl,/let bits = src \^ dst/);
  assert.match(fragment("rgba8snorm",2).wgsl,/bitcast<vec4i>\(bits <</);
  for (const format of ["rgba8unorm-srgb","rgba16float"])
    assert.equal(fragment(format,6).wgsl,fragment(format,3).wgsl);
});

test("uniform vector loads respect dynamic strides, slot boundaries and row-major matrices",()=>{
  const types=[
    {kind:"float",bits:32},
    {kind:"vector",element:0,count:2},
    {kind:"vector",element:0,count:4},
    {kind:"matrix",element:2,count:4},
    {kind:"array",element:3,count:8},
    {kind:"array",element:1,count:8},
  ];
  const layout=new Layout({type:id=>types[id],dec:()=>undefined},{});
  const ptr=(type,offset=0)=>({buffer:{name:"data",uniform:true},offset,type});
  const load=p=>layout.load(p);
  assert.equal(load(ptr(1,8)),"bitcast<vec2<f32>>(data[0u].zw)");
  assert.equal(load(ptr(2)),"bitcast<vec4<f32>>(data[0u])");
  assert.match(load(ptr(1,12)),/data\[0u\]\[3u\].*data\[1u\]\[0u\]/);
  const matrix=layout.step({...ptr(4),stride:16},"idx");
  assert.equal(load(matrix).match(/data\[/g).length,4);
  assert.match(load(layout.step(layout.step(matrix,1),2)),/16u\]\[2u\]/);
  assert.equal(load({...matrix,row:true}).match(/data\[/g).length,16);
  const packed=layout.step(ptr(5),"idx");
  assert.equal(load(packed).match(/data\[/g).length,2);
});

test("uniform copies keep fields read through function arguments and preserve escaping loads",()=>{
  function shader({whole=false,volatile=false,readBoth=false}={}) {
    const code=moduleWords([
      [17,1], [14,0,1], [15,5,20,0x6e69616d,0], [16,20,17,1,1,1],
      [71,6,2], [72,6,0,35,0], [72,6,1,35,16], [71,8,34,0], [71,8,33,0],
      ...(volatile?[[72,6,1,21]]:[]),
      [19,1], [33,2,1], [21,3,32,0], [43,3,4,0], [43,3,5,1],
      [30,6,3,3], [32,7,2,6], [59,7,8,2],
      [30,9,3,3], [32,10,7,9], [32,11,7,3], [33,12,1,10],
      [54,1,13,0,12], [55,10,14], [248,15],
      [65,11,16,14,4], [61,3,17,16],
      ...(readBoth?[[65,11,18,14,5],[61,3,19,18]]:[]),
      ...(whole?[[61,9,30,14]]:[]),
      [253], [56],
      [54,1,20,0,2], [248,21], [59,10,22,7],
      [61,6,23,8], [81,3,24,23,0], [65,11,25,22,4], [62,25,24],
      [81,3,26,23,1], [65,11,27,22,5], [62,27,26],
      [57,1,28,13,22], [253], [56],
    ],31);
    return translate(new Uint8Array(code.buffer),{stage:"compute"}).wgsl;
  }
  const first=shader();
  assert.match(first,/let v24 = b0_0\[0u\]\[0u\]/);
  assert.match(first,/v22.m0 = v24/);
  assert.doesNotMatch(first,/b0_0\[1u\]|v22.m1/);
  for (const opts of [{whole:true},{volatile:true},{readBoth:true}]) {
    const both=shader(opts);
    assert.match(both,/b0_0\[1u\]/);
    assert.match(both,/v22.m1 = v26/);
  }
});

test("SPIR-V physical buffer references retain both words across pointer access chains",()=>{
  const res=translate(new Uint8Array(addressWords.buffer),{stage:"compute",pushGroup:1,
    internalSlot:{group:0,binding:2}});
  assert.deepEqual(res.bindings,[]);
  assert.deepEqual(res.internal,[{internal:"addresses",group:0,wgslBinding:2,kind:"storage"}]);
  assert.equal(res.pushConstantSize,16);
  assert.match(res.wgsl,/vec2u\(b1_0\[0u\]\[2u\], b1_0\[0u\]\[3u\]\)/);
  assert.match(res.wgsl,/deviceMemory\[addressWord\(v30, 0u\)\] = v29/);
});

test("SPIR-V unaligned packet, packed push range, shared atomics and barriers",()=>{
  const src=new Uint8Array(1+sumWords.byteLength);
  src.set(new Uint8Array(sumWords.buffer),1);
  const layouts=[0,1,2,3].map(i=>({bindings:new Map(i===1?[]:[[0,{count:1}]])}));
  const limits={maxBindGroups:4,maxBindingsPerBindGroup:1000};
  const slot=pushSlot(layouts,limits);
  assert.deepEqual(slot,{group:1,binding:0});
  assert.equal(pushSlot(layouts.slice(0,3),limits),undefined);
  const res=translate(src.subarray(1),{stage:"compute",pushSlot:slot});
  assert.deepEqual(res.bindings,[{binding:0,group:3,set:3,wgslBinding:0,kind:"storage"}]);
  assert.equal(res.pushConstantSize,32);
  assert.match(res.wgsl,/@group\(1\) @binding\(0\) var<uniform>/);
  assert.match(res.wgsl,/var<workgroup> \w+: atomic<u32>/);
  assert.match(res.wgsl,/atomicStore[\s\S]*workgroupBarrier[\s\S]*atomicAdd[\s\S]*workgroupBarrier[\s\S]*atomicLoad/);
  const entries=[];
  refineLayout(entries,[{stage:4,res}],1);
  assert.deepEqual(entries,[{binding:0,visibility:4,packedPush:true,buffer:{type:"uniform",hasDynamicOffset:true}}]);
});

test("SPIR-V specialization preserves input types, packed normals and Vulkan viewport orientation",()=>{
  const bytes=new Uint8Array(packedVertex.buffer);
  const plain=translate(bytes,{stage:"vertex"});
  const flipped=translate(bytes,{stage:"vertex",vertexFormats:{0:65},flipY:true});
  assert.match(plain.wgsl,/@location\(0\) in0: vec4<f32>/);
  assert.match(flipped.wgsl,/@location\(0\) in0: u32/);
  assert.match(flipped.wgsl,/extractBits\(bitcast<i32>\(in0\), 30u, 2u\)/);
  assert.match(flipped.wgsl,/-g8\.y/);
  assert.deepEqual(translate(bytes,{stage:"vertex"}),plain);
  assert.equal(tierOneFormat("r8unorm",1,32,4,8),33);
  assert.equal(tierOneFormat("depth32float",1,32,4,8),1);
});

test("Specialized branches select only reachable output code",()=>{
  const code=moduleWords([
    [17,1], [14,0,1], [15,4,10,0x6e69616d,0,7], [16,10,7],
    [71,5,1,2], [71,7,30,0],
    [19,1], [33,2,1], [20,3], [21,4,32,0], [49,3,5], [32,6,3,4], [59,6,7,3],
    [43,4,8,17], [43,4,9,31],
    [54,1,10,0,2], [248,11], [247,14,0], [250,5,12,13],
    [248,12], [249,14], [248,13], [249,14],
    [248,14], [245,4,15,8,12,9,13], [62,7,15], [253], [56],
  ],16);
  for(const selected of [false,true]) {
    const {wgsl}=translate(new Uint8Array(code.buffer),{stage:"fragment",spec:{2:selected}});
    assert.ok(wgsl.includes(selected?"17u":"31u"));
    assert.ok(!wgsl.includes(selected?"31u":"17u"));
  }
});

test("SPIR-V errors reject a bad module, length, instruction, stage or entry point",()=>{
  const run=bytes=>translate(bytes,{stage:"vertex"});
  const bytes=new Uint8Array(packedVertex.buffer);
  assert.throws(()=>run(new Uint8Array(20)),/header/);
  assert.throws(()=>run(bytes.slice(1)),/length/);
  const bad=packedVertex.slice();
  bad[5]=0;
  assert.throws(()=>run(new Uint8Array(bad.buffer)),/Malformed SPIR-V/);
  assert.throws(()=>translate(bytes,{stage:"compute"}),/entry point/);
  assert.throws(()=>translate(bytes,{stage:"vertex",entryPoint:"other"}),/entry point/);
});
