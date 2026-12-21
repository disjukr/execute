import {test} from "node:test";
import assert from "node:assert/strict";
import {translateSm4,linkVertexOutputs} from "./sm4.js";
import {checkTranslation,sm4Layout} from "./stage-contract.js";
import {createShaderService} from "./dxbc.js";
import {vertexBindings} from "./d3d11-runtime.js";

import {signature,program,relativeProgram,sampleProgram} from "../../tests/fixtures/dxbc-webgpu/modules.js";
import {integerPrograms} from "../../tests/fixtures/dxbc-webgpu/integer.js";

test("integer arithmetic and paired destinations produce typed render targets",()=>{
  for (const {name,bytes,expected} of integerPrograms()) {
    const ps=translateSm4("pixel",bytes);
    checkTranslation("pixel",ps);
    assert.equal(ps.outputs.length,expected.length,name);
    expected.forEach((_,i)=>{
      assert.equal(ps.outputs[i].type,"u32",name);
      assert.ok(ps.wgsl.includes("@location("+i+") r"+i+": vec4u"),name);
    });
  }
});

test("pixel sample index, face, depth and coverage are separate rasterizer values",()=>{
  const ps=translateSm4("pixel",sampleProgram(0.25,5));
  checkTranslation("pixel",ps);
  assert.match(ps.wgsl,/@builtin\(front_facing\) r0: bool/);
  assert.match(ps.wgsl,/@builtin\(sample_index\) r1: u32/);
  assert.match(ps.wgsl,/@builtin\(sample_mask\) rMask: u32/);
  assert.match(ps.wgsl,/@builtin\(frag_depth\) rDepth: f32/);
  const bad=new Uint32Array(sampleProgram(0.25,5).buffer);
  bad[bad.indexOf(0xc001)]=0xf000;
  assert.throws(()=>translateSm4("pixel",new Uint8Array(bad.buffer)),/scalar output declaration/);
});

test("integer instance attributes and packed nointerpolation lanes keep their bits",()=>{
  const vs=translateSm4("vertex",program(true,[["ID",0,2,0,1],["SV_InstanceID",1,1,8,1]],
    [["SV_Position",0,4,1],["UV",1,1],["LAYER",1,1,0,1,1]],[
      0x0300005f,0x101032,0,0x04000060,0x101012,1,8,
      0x04000067,0x1020f2,0,1,0x03000065,0x102012,1,0x03000065,0x102022,1,
      0x05000056,0x1020f2,0,0x101446,0,
      0x05000036,0x102012,1,0x10100a,0,0x05000036,0x102022,1,0x10100a,1,0x0100003e,
    ]));
  checkTranslation("vertex",vs);
  const input={semantic:"ID",index:0,slot:0,format:50,offset:0,classification:1,stepRate:1};
  const layout=sm4Layout(input,vs.inputs);
  assert.equal(layout.arrayStride,4);
  assert.equal(layout.attributes[0].format,"uint8x2");
  assert.match(vs.wgsl,/@location\(1\) @interpolate\(flat\) r1: vec2u/);
  assert.throws(()=>sm4Layout({...input,format:52},vs.inputs));
});

test("IMUL may discard the high word and requires at least one destination",()=>{
  const compile=dest=>translateSm4("pixel",program(false,[],[["SV_TARGET",0,4,0,2]],[
    0x03000065,0x1020f2,0,
    (6+dest.length)<<24|38,0xd000,...dest,0x4001,0xffffffff,0x4001,2,
    0x0100003e,
  ]));
  const ps=compile([0x1020f2,0]);
  assert.match(ps.wgsl,/let a1 = vec4u\(4294967295u\)/);
  assert.match(ps.wgsl,/output.r0 = bitcast<vec4i>/);
  assert.doesNotMatch(ps.wgsl,/mulHigh/);
  assert.throws(()=>compile([0xd000]),/missing destinations/);
});

const vertex=program(true,[["POSITION",0,4],["COLOR",1,3]],[["SV_POSITION",0,4,1],["COLOR",1,3]],[
  0x04000059,0x208e46,0,1, 0x0300005f,0x1010f2,0, 0x0300005f,0x101072,1,
  0x04000067,0x1020f2,0,1, 0x03000065,0x102072,1,
  0x08000038,0x1020f2,0,0x101e46,0,0x208e46,0,0,
  0x05000036,0x102072,1,0x101246,1, 0x0100003e,
]);
test("ITOF negates the integer lanes before converting them to floats",()=>{
  const vs=translateSm4("vertex",program(true,[["POSITION",0,4]],[["SV_POSITION",0,4,1]],[
    0x0300005f,0x1010f2,0, 0x04000067,0x1020f2,0,1,
    0x0600002b,0x1020f2,0,0x80101e46,0x41,0, 0x0100003e,
  ]));
  checkTranslation("vertex",vs);
  assert.ok(vs.wgsl.includes("vec4f(bitcast<vec4i>((vec4u(0u) - bitcast<vec4u>(v0.xyzw)))"));
});

test("MOVC selects per lane using raw bits, even for negative zero and an all-ones mask",()=>{
  const compile=condition=>translateSm4("vertex",program(true,[["POSITION",0,4]],[["SV_POSITION",0,4,1]],[
    0x0300005f,0x1010f2,0, 0x04000067,0x1020f2,0,1,
    ((7+condition.length)<<24)|55,0x1020f2,0,...condition,0x101e46,0,0x101006,0, 0x0100003e,
  ]));
  const vs=compile([0x4002,0,0x80000000,0xffffffff,1]);
  checkTranslation("vertex",vs);
  assert.match(vs.wgsl,/select\(v0\.xxxx, v0\.xyzw, vec4u\(0u, 2147483648u, 4294967295u, 1u\) != vec4u\(0u\)\)/);
  assert.match(compile([0x101e46,0]).wgsl,/bitcast<vec4u>\(v0\.xyzw\) != vec4u\(0u\)/);
});
test("relative constants are indexed in rows within their own binding",()=>{
  const ps=translateSm4("pixel",relativeProgram());
  checkTranslation("pixel",ps);
  assert.equal(ps.uniformBytes,64);
  assert.match(ps.wgsl,/if \(row >= 2u\)/);
  assert.match(ps.wgsl,/return cb\[1u \+ row\]/);
  assert.equal(ps.wgsl.match(/fn readCb2\(/g)?.length,1);
  for (const address of [0x100e46,0x10200a,0x8010000a,0x410000a])
    assert.throws(()=>translateSm4("pixel",relativeProgram(address)),/relative register/);
});

test("non-contiguous SM4 constant slots pack in declaration order",()=>{
  const shader=(slot,row=1)=>program(true,[["POSITION",0,4]],[["SV_POSITION",0,4,1]],[
    0x04000059,0x208e46,6,4, 0x04000059,0x208e46,slot,2,
    0x0300005f,0x1010f2,0, 0x04000067,0x1020f2,0,1,
    0x08000038,0x1020f2,0,0x101e46,0,0x208e46,slot,row, 0x0100003e,
  ]);
  const vs=translateSm4("vertex",shader(2));
  assert.equal(vs.uniformBytes,96);
  assert.match(vs.wgsl,/cb\[5\]/);
  assert.throws(()=>translateSm4("vertex",shader(2,2)),/unbound constants/);
  assert.throws(()=>translateSm4("vertex",shader(6)),/constant buffer declaration/);
  assert.throws(()=>translateSm4("vertex",shader(14)),/constant buffer declaration/);
});

const pixel=program(false,[["COLOR",1,3]],[["SV_TARGET",0,4]],[
  0x03001062,0x101072,1, 0x03000065,0x1020f2,0,
  0x05000036,0x1020f2,0,0x101246,1, 0x0100003e,
]);
const element=(semantic,format,offset)=>({semantic,index:0,slot:0,classification:0,stepRate:0,format,offset});
test("packed interstage lanes share one location and a consistent interpolation mode",()=>{
  const pair=[["UV",1,2],["GRADIENT",1,2,0,3,2]];
  const compile=(inputs=pair,decl=0x03002062,mask=0x1010c2)=>translateSm4("pixel",
    program(false,inputs,[["SV_TARGET",0,4]],[
      0x03002062,0x101032,1, decl,mask,1,
      0x03000065,0x1020f2,0, 0x02000068,1,
      0x0500007a,0x100032,0,0x101e46,1, 0x0500007d,0x1000c2,0,0x101e46,1,
      0x05000036,0x1020f2,0,0x100e46,0, 0x0100003e,
    ],true));
  const vs=translateSm4("vertex",program(true,[["POSITION",0,4]],[["SV_POSITION",0,4,1],...pair],[
    0x0300005f,0x1010f2,0, 0x04000067,0x1020f2,0,1, 0x03000065,0x102032,1, 0x03000065,0x1020c2,1,
    0x05000036,0x1020f2,0,0x101e46,0,
    0x0700003c,0x102032,1,0x101e46,0,0x101e46,0,
    0x0800001e,0x1020c2,1,0x80101e46,0x41,0,0x101e46,0, 0x0100003e,
  ],true));
  const ps=compile();
  checkTranslation("vertex",vs);
  checkTranslation("pixel",ps);
  assert.equal(ps.inputs.length,1);
  assert.equal(ps.inputs[0].width,4);
  assert.match(ps.wgsl,/dpdxCoarse\(/);
  assert.match(ps.wgsl,/dpdyFine\(/);
  assert.match(vs.wgsl,/vec4u\(0u\) - bitcast<vec4u>/);
  assert.match(linkVertexOutputs(vs,ps),/@location\(1\) @interpolate\(linear\) r1: vec4f/);
  assert.throws(()=>compile([pair[0],pair[0]]),/signature element/);
  assert.throws(()=>compile(pair,0x03001062),/conflicting packed/);
  assert.throws(()=>compile(pair,0x03002062,0x101062),/register declaration/);
});
test("SM4 pixel interpolation also specializes the matching vertex output",()=>{
  const vs=translateSm4("vertex",vertex);
  const compile=mode=>translateSm4("pixel",program(false,[["COLOR",1,3]],[["SV_TARGET",0,4]],[
    0x03000062 | mode<<11,0x101072,1, 0x03000065,0x1020f2,0,
    0x05000036,0x1020f2,0,0x101246,1, 0x0100003e,
  ]));
  for (const [mode,attribute] of [[1,"flat"],[3,"perspective, centroid"],[4,"linear"],
      [5,"linear, centroid"],[6,"perspective, sample"],[7,"linear, sample"]]) {
    const ps=compile(mode);
    checkTranslation("pixel",structuredClone(ps));
    const linked=linkVertexOutputs(vs,ps);
    const varying="@location(1) @interpolate("+attribute+") r1: vec3f";
    assert.ok(ps.wgsl.includes(varying) && linked.includes(varying));
    assert.equal(linked.split("struct Out {")[0],vs.wgsl.split("struct Out {")[0]);
  }
  assert.equal(linkVertexOutputs(vs,compile(2)),undefined);
  for (const bad of [0,8,15]) assert.throws(()=>compile(bad),/pixel interpolation/);
  assert.throws(()=>checkTranslation("pixel",{...compile(4),interpolation:[4]}));
  assert.throws(()=>checkTranslation("pixel",{...compile(4),interpolation:[,8]}));
});
test("SM4 compiles constant math and float attributes with compiled varying locations",()=>{
  const vs=translateSm4("vertex",vertex), ps=translateSm4("pixel",pixel);
  checkTranslation("vertex",vs);
  checkTranslation("pixel",ps);
  assert.equal(vs.uniformBytes,16);
  assert.equal(ps.uniformBytes,0);
  assert.match(vs.wgsl,/@builtin\(position\)/);
  assert.match(vs.wgsl,/v0.xyzw \* cb\[0\].xyzw/);
  assert.match(ps.wgsl,/@location\(1\) r1: vec3f/);
  const desc=[element("position",2,0),element("COLOR",6,0xffffffff)];
  const layout=sm4Layout(desc,vs.inputs);
  assert.equal(layout.arrayStride,28);
  assert.deepEqual(layout.attributes[1],{shaderLocation:1,offset:16,format:"float32x3"});
  for (const bad of [element("COLOR",6,17),element("COLOR",3,16),element("POS",6,16),desc[0]]) {
    assert.throws(()=>sm4Layout([desc[0],bad],vs.inputs));
  }
});
test("stripped input signatures bind padded vertices and skip unused attributes",async()=>{
  const isgn=signature([["POSITION",0,4],["COLOR",1,3]]);
  const words=[0x43425844,0,0,0,0,1,0,1,36,0x4e475349,isgn.length*4,...isgn];
  words[6]=words.length*4;
  const bytes=new Uint8Array(new Uint32Array(words).buffer);
  assert.throws(()=>translateSm4("vertex",bytes));
  const layout=[element("POSITION",6,0),element("NORMAL",6,0xffffffff),
    element("color",28,0xffffffff),element("TEXCOORD",16,28)];
  const service=createShaderService({});
  const create=layout=>service.create({kind:"layout",persistent:true,bytes,layout});
  const result=await create(layout);
  assert.equal(result.signature,JSON.stringify(translateSm4("vertex",vertex).inputs));
  assert.deepEqual(result.buffer.attributes,[
    {shaderLocation:0,offset:0,format:"float32x3"},
    {shaderLocation:1,offset:24,format:"unorm8x4"},
  ]);
  await assert.rejects(create(layout.slice(1)),/Missing vertex/);
  await assert.rejects(create([...layout,layout[3]]),/Unsupported/);
  bytes[40]++;
  await assert.rejects(create(layout),/chunk bounds/);
});
test("SM5 SHEX shares the supported arithmetic and validates version, stage and the single code stream",()=>{
  for (const [stage,bytes] of [["vertex",vertex],["pixel",pixel]]) {
    const words=new Uint32Array(bytes.slice().buffer), head=words[10]/4;
    words[head]=0x58454853;
    const shader=new Uint8Array(words.buffer);
    assert.throws(()=>translateSm4(stage,shader),/stage or version/);
    words[head+2]+=0x10;
    assert.deepEqual(translateSm4(stage,shader),translateSm4(stage,bytes));
    words[head+2]++;
    assert.throws(()=>translateSm4(stage,shader),/stage or version/);
    const both=new Uint32Array(words.length+1+words.length-head);
    both.set(words.subarray(0,11));
    both[6]=both.byteLength;
    both[7]=4;
    for (let i=8;i<11;++i) both[i]+=4;
    both[11]=4*(words.length+1);
    both.set(words.subarray(11),12);
    both.set(new Uint32Array(bytes.buffer).subarray(head),words.length+1);
    assert.throws(()=>translateSm4(stage,new Uint8Array(both.buffer)),/multiple shader streams/);
  }
});
test("Packed normalized attributes retain their byte stride and link by semantic",()=>{
  const inputs=[["POSITION",2],["COLOR",4],["TEXCOORD",2]].map(([semantic,width],reg)=>
    ({semantic,width,index:0,system:0,reg}));
  const elements=[element("Position",16,0),element("TEXCOORD",16,0xffffffff),element("Color",28,0xffffffff)];
  const layout=sm4Layout(elements,inputs);
  assert.equal(layout.arrayStride,20);
  assert.deepEqual(layout.attributes,[
    {shaderLocation:0,offset:0,format:"float32x2"},
    {shaderLocation:2,offset:8,format:"float32x2"},
    {shaderLocation:1,offset:16,format:"unorm8x4"},
  ]);
  assert.equal(sm4Layout([elements[0],elements[2],elements[1]],inputs).attributes[2].offset,12);
  assert.throws(()=>sm4Layout([element("position",99,0),...elements.slice(1)],inputs));
  assert.throws(()=>sm4Layout([...elements.slice(0,2),element("color",28,2048)],inputs));
});

test("D3D11 interleaved instance attributes share a vertex buffer binding",()=>{
  const vs={inputs:["POSITION","COLOR","NORMAL"].map((semantic,reg)=>({semantic,reg,system:0,index:0,width:4}))};
  const desc=[element("POSITION",2,0),
    {...element("COLOR",28,0),slot:3,classification:1,stepRate:1},
    {...element("NORMAL",6,0),slot:7,classification:1,stepRate:1}];
  const layout={buffer:sm4Layout(desc,vs.inputs)};
  assert.throws(()=>sm4Layout([desc[0],{...desc[1],stepRate:0}],vs.inputs));
  assert.throws(()=>sm4Layout([desc[0],{...desc[1],slot:0}],vs.inputs));
  assert.throws(()=>sm4Layout([{...desc[0],stepRate:1},desc[1]],vs.inputs));
  const handle={};
  const options={stride:16,streams:[{handle,offset:16,stride:16},{handle,offset:20,stride:16}]};
  const draw=vertexBindings(layout,handle,0,options);
  assert.equal(draw.options.streams.length,1);
  assert.equal(draw.options.streams[0].instance,true);
  assert.equal(draw.layout.buffer.stepMode,"vertex");
  assert.equal(draw.layout.buffer.additional[0].stepMode,"instance");
  assert.deepEqual(draw.layout.buffer.additional[0].attributes.map(a=>a.offset),[0,4]);
  assert.equal(layout.buffer.additional.length,2);
  options.streams[1].handle={};
  assert.equal(vertexBindings(layout,handle,0,options).options.streams.length,2);
});

test("sparse input slots have independent aligned offsets, strides and pipeline keys",async()=>{
  const vs={...translateSm4("vertex",vertex),key:"vs"}, ps={...translateSm4("pixel",pixel),key:"ps"};
  const buffer=sm4Layout([
    {...element("COLOR",28,0xffffffff),slot:7},element("NORMAL",6,0),element("POSITION",6,0xffffffff),
  ],vs.inputs);
  const layout={buffer,signature:JSON.stringify(vs.inputs)};
  const service=createShaderService({createBindGroupLayout:x=>x,createPipelineLayout:x=>x,
    createRenderPipelineAsync:async x=>x});
  const pipeline=stride=>service.pipeline(vs,ps,layout,{streams:[{stride}]});
  const a=await pipeline(4);
  assert.deepEqual(a.vertex.buffers.map(b=>[b.arrayStride,b.attributes[0].offset]),[[24,12],[4,0]]);
  assert.equal(a,await pipeline(4));
  assert.notEqual(a,await pipeline(8));
  assert.equal((await pipeline(0)).vertex.buffers[1].arrayStride,0);
  await assert.rejects(pipeline(2));
  await assert.rejects(service.pipeline(vs,ps,layout));
});

test("SM4 samples a declared 2D texture, swizzles the result and modulates by vertex color",()=>{
  const code=[
    0x0300005a,0x106000,0, 0x04001858,0x107000,0,0x5555,
    0x03001062,0x1010f2,1, 0x03001062,0x101032,2, 0x03000065,0x1020f2,0, 0x02000068,1,
    0x09000045,0x1000f2,0,0x101046,2,0x107c66,0,0x106000,0,
    0x07000038,0x1020f2,0,0x100e46,0,0x101e46,1, 0x0100003e,
  ];
  const compile=words=>translateSm4("pixel",program(false,[["COLOR",1,4],["TEXCOORD",2,2]],[["SV_TARGET",0,4]],words));
  const ps=compile(code);
  checkTranslation("pixel",ps);
  assert.equal(ps.samplesTexture,true);
  assert.match(ps.wgsl,/@binding\(2\) var image0: texture_2d<f32>/);
  assert.match(ps.wgsl,/textureSample\(image0, sampler0, v2.xyxx.xy\).zyxw/);
  for(const [index,value] of [[0,0x0300085a],[2,1],[3,0x04002058],[6,0x4444],[23,0x107000],[24,1],[26,1]]) {
    const bad=code.slice();bad[index]=value;
    assert.throws(()=>compile(bad));
  }
  assert.throws(()=>compile(code.slice(3)));
});

test("SM4 reflects independent texture and sampler slots, compares alpha and discards",()=>{
  const code=[
    0x0300005a,0x106000,5, 0x04001858,0x107000,0,0x5555,
    0x04001858,0x107000,17,0x5555,
    0x03001062,0x101032,1, 0x03000065,0x1020f2,0, 0x02000068,1,
    0x09000045,0x1000f2,0,0x101046,1,0x107e46,17,0x106000,5,
    0x09000045,0x1020f2,0,0x101046,1,0x107e46,0,0x106000,5,
    0x07000031,0x100012,0,0x10003a,0,0x4001,0x3f000000,
    0x0304000d,0x10000a,0, 0x0100003e,
  ];
  const compile=words=>translateSm4("pixel",program(false,[["TEXCOORD",1,2]],[["SV_TARGET",0,4]],words));
  const ps=compile(code);
  checkTranslation("pixel",ps);
  assert.deepEqual(ps.textureSlots,[17,0]);
  assert.deepEqual(ps.samplerSlots,[5]);
  assert.match(ps.wgsl,/@binding\(2\) var image17/);
  assert.match(ps.wgsl,/@binding\(4\) var image0/);
  assert.match(ps.wgsl,/textureSample\(image17, sampler5,/);
  assert.match(ps.wgsl,/bitcast<vec4f>\(select\(.*r0\.wwww </);
  assert.match(ps.wgsl,/if \(bitcast<u32>\(r0.xxxx.x\) != 0u\) \{ discard; \}/);
  assert.throws(()=>checkTranslation("pixel",{...ps,textureSlots:[0,0]}));
  assert.throws(()=>checkTranslation("pixel",{...ps,samplerSlots:[16]}));
  for (const [index,value] of [[2,16],[9,128],[9,0],[code.length-4,0x0308000d]]) {
    const bad=code.slice(); bad[index]=value;
    assert.throws(()=>compile(bad));
  }
});

test("SM4 rejects malformed chunks, wrong stages and unsupported bytecode",()=>{
  assert.throws(()=>translateSm4("pixel",vertex));
  assert.throws(()=>translateSm4("vertex",vertex.subarray(0,vertex.length-1)));
  const words=new Uint32Array(vertex.slice().buffer);
  const start=words[10]/4+4;
  for (const [offset,value] of [[8,words[9]],[8,0xffffffff],[start,0],[start,0x05000059],
    [start+3,4097],[start+16,0x080000ff],[words.length-1,0x01000000]]) {
    const bad=words.slice();
    bad[offset]=value;
    assert.throws(()=>translateSm4("vertex",new Uint8Array(bad.buffer)));
  }
});

test("DXBC and emitted WGSL can exceed a constant buffer's size",()=>{
  const code=[0x03000065,0x1020f2,0,0x02000068,4096];
  for (let i=0;i<3600;i++) code.push(0x05000036,0x1000f2,4095,0x4001,i);
  code.push(0x05000036,0x1020f2,0,0x100e46,4095,0x0100003e);
  const bytes=program(false,[],[["SV_TARGET",0,4]],code,true);
  assert.ok(bytes.length>65536);
  const ps=translateSm4("pixel",bytes);
  assert.ok(ps.wgsl.length>131072);
  assert.match(ps.wgsl,/o0 = r4095.xyzw;/);
  checkTranslation("pixel",ps);
  code[4]++;
  assert.throws(()=>translateSm4("pixel",program(false,[],[["SV_TARGET",0,4]],code,true)),/temporary count/);
});

test("unsorted DXBC directories allow metadata and still reject overlap",()=>{
  const src=new Uint32Array(vertex.buffer);
  const words=new Uint32Array(src.length+3*40);
  words.set(src.subarray(0,8));
  words[6]=words.byteLength;
  words[7]+=40;
  for (let i=0;i<3;i++) words[8+i]=src[10-i]+160;
  words.set(src.subarray(11),51);
  for (let i=0;i<40;i++) words[11+i]=(src.length+40+2*i)*4;
  const bytes=new Uint8Array(words.buffer);
  assert.deepEqual(translateSm4("vertex",bytes),translateSm4("vertex",vertex));
  words[11]=words[10]+4;
  assert.throws(()=>translateSm4("vertex",bytes),/chunk offset/);
});
test("SM4 WebGPU pipelines distinguish strides, formats, depth state and varying widths",async()=>{
  const calls=[];
  const device={createPipelineLayout:x=>x,createBindGroupLayout:x=>x,
    async createRenderPipelineAsync(desc){calls.push(desc);return desc;}};
  const service=createShaderService(device);
  const vs={...translateSm4("vertex",vertex),key:"test-vs"};
  const ps={...translateSm4("pixel",pixel),key:"test-ps"};
  const buffer=sm4Layout([element("position",2,0),element("color",6,16)],vs.inputs);
  const layout={signature:JSON.stringify(vs.inputs),buffer};
  const make=state=>service.pipeline(vs,ps,layout,state);
  const a=await make({format:"rgba8unorm"});
  assert.equal(a,await make({format:"rgba8unorm"}));
  assert.deepEqual(a.layout.bindGroupLayouts[0].entries[0],{binding:0,visibility:1,buffer:{type:"uniform",minBindingSize:16}});
  for (const state of [{},{format:"rgba8unorm",stride:32},{format:"rgba8unorm",depthStencil:{depthCompare:"less"}}])
    assert.notEqual(await make(state),a);
  await assert.rejects(make({stride:16}));
  await assert.rejects(service.pipeline(vs,{...ps,inputs:[{...ps.inputs[0],width:4}]},layout));
  assert.equal(calls.length,4);
  service.dispose();
});

test("SM4 volume samples keep the third coordinate and explicit mip",()=>{
  const prefix=[
    0x0300005a,0x106000,3,0x04002858,0x107000,7,0x5555,
    0x03001062,0x101072,1,0x03000065,0x1020f2,0,
  ];
  for (const lod of [false,true]) {
    const code=[...prefix,lod ? 0x0b000048 : 0x09000045,0x1020f2,0,0x101e46,1,0x107e46,7,0x106000,3,
      ...(lod ? [0x4001,0x3f800000] : []),0x0100003e];
    const ps=translateSm4("pixel",program(false,[["TEXCOORD",1,3]],[["SV_TARGET",0,4]],code));
    checkTranslation("pixel",ps);
    assert.deepEqual(ps.textureDimensions,["3d"]);
    assert.match(ps.wgsl,/@binding\(2\) var image7: texture_3d<f32>/);
    assert.match(ps.wgsl,lod ? /textureSampleLevel\(image7, sampler3, v1.xyzw.xyz, / :
      /textureSample\(image7, sampler3, v1.xyzw.xyz\)/);
    assert.throws(()=>checkTranslation("pixel",{...ps,textureDimensions:[]}));
    assert.throws(()=>checkTranslation("pixel",{...ps,textureDimensions:["cube"]}));
  }
});

test("SM5 system IDs supply integer vertex inputs without an input buffer",()=>{
  const compile=(semantic,system,type)=>translateSm4("vertex",
    program(true,[[semantic,0,1,system,type]],[["SV_POSITION",0,4,1]],[
      0x04000060,0x101012,0,system,0x04000067,0x1020f2,0,1,0x02000068,1,
      0x0700001e,0x1000f2,0,0x10100a,0,0x4001,2,
      0x07000020,0x1020f2,0,0x100e46,0,0x4001,3,
      0x0100003e,
    ],true));
  const vs=compile("SV_VertexID",6,1);
  checkTranslation("vertex",vs);
  assert.match(vs.wgsl,/@builtin\(vertex_index\) r0: u32/);
  assert.match(vs.wgsl,/bitcast<vec4u>\(v0.xxxx\) \+ vec4u\(2u\)/);
  assert.match(vs.wgsl,/== vec4u\(3u\)/);
  assert.match(compile("SV_InstanceID",8,1).wgsl,/@builtin\(instance_index\)/);
  assert.throws(()=>compile("SV_VertexID",8,1));
  assert.throws(()=>compile("SV_VertexID",6,3));
});

test("SM5 conditional writes and SINCOS preserve both results when registers alias",()=>{
  const compile=body=>translateSm4("pixel",program(false,[["COLOR",1,3]],[["SV_TARGET",0,4]],[
    0x03001062,0x101072,1,0x03000065,0x1020f2,0,0x02000068,2,...body,0x0100003e,
  ],true));
  const conditional=[0x0304001f,0x10100a,1],otherwise=0x01000012,end=0x01000015;
  const color=[0x05000036,0x1020f2,0,0x101006,1];
  const ps=compile([...conditional,
    0x0700004d,0x100012,0,0x100012,1,0x10000a,0,
    0x0600004d,0xd000,0x100022,1,0x10000a,0,
    0x05000036,0x1020f2,0,0x100006,1,otherwise,...color,end]);
  assert.match(ps.wgsl,/let angle2 = r0.xxxx;[\s\S]*sin\(angle2\)[\s\S]*cos\(angle2\)/);
  assert.match(ps.wgsl,/\} else \{/);
  assert.throws(()=>compile([...conditional,...color,end]),/incomplete shader/);
  assert.throws(()=>compile([...conditional,...color]),/nonterminal/);
  assert.throws(()=>compile([otherwise,...color]),/unmatched/);
  assert.throws(()=>compile([...conditional,otherwise,otherwise,end,...color]),/duplicate else/);
});

test("SM5 loop exits use integer comparisons and require definite output writes",()=>{
  const compile=loop=>translateSm4("pixel",program(false,[["COLOR",1,3]],[["SV_TARGET",0,4]],[
    0x03001062,0x101072,1,0x03000065,0x1020f2,0,0x02000068,1,
    0x05000036,0x1000f2,0,0x4001,0,...loop,0x0100003e,
  ],true));
  const start=0x01000030,end=0x01000016;
  const condition=[0x07000021,0x100082,0,0x10000a,0,0x4001,2,0x03040003,0x10003a,0];
  const write=[0x0500002b,0x1020f2,0,0x10000a,0];
  const ps=compile([start,...write,...condition,0x0700001e,0x100012,0,0x10000a,0,0x4001,1,end]);
  assert.match(ps.wgsl,/loop \{[\s\S]*bitcast<vec4i>[\s\S]*>= bitcast<vec4i>[\s\S]*break;/);
  assert.throws(()=>compile([start,...condition,...write,end]),/incomplete shader/);
  assert.throws(()=>compile([start,...write,end]),/non-exiting loop/);
  assert.throws(()=>compile([0x01000002,...write]),/break outside loop/);
});

test("SM5 validates chained texture dimensions, return types and offsets",()=>{
  function sample(...fields) {
    const op=0x8000004a | ((11+fields.length)<<24);
    const extra=fields.map((x,i)=>i===fields.length-1 ? x : x|0x80000000);
    return translateSm4("pixel",program(false,[["TEXCOORD",2,2]],[["SV_TARGET",0,4]],[
      0x0300005a,0x106000,0,0x04001858,0x107000,0,0x5555,
      0x03002062,0x101032,2,0x03000065,0x1020f2,0,
      op,...extra,0x1020f2,0,0x101046,2,0x107e46,0,0x106000,0,0x4001,0x3f000000,0x0100003e,
    ],true));
  }
  const dim=2 | 3<<6, type=3 | 0x5555<<6;
  assert.match(sample(dim,type).wgsl,/textureSampleBias/);
  assert.match(sample(1 | 15<<9,dim,type).wgsl,/vec2i\(-1, 0\)/);
  assert.throws(()=>sample(dim,dim),/texture dimension/);
  assert.throws(()=>sample(2 | 5<<6,type),/texture dimension/);
  assert.throws(()=>sample(dim,3 | 0x4444<<6),/texture return type/);
  assert.throws(()=>sample(type,type),/texture return type/);
});

test("SM4 samples with explicit gradients, bias and signed texel offsets", () => {
  for (const volume of [false, true]) {
    function shader(op, controls, tail, addr=[0x101e46,1]) {
      const body=[0x1020f2,0,...addr,0x107c66,7,...(op===45 ? [] : [0x106000,3]),...tail];
      const extra=controls===undefined ? [] : [controls];
      const token=(extra.length<<31)|((1+extra.length+body.length)<<24)|op;
      const ps=translateSm4("pixel",program(false,[["TEXCOORD",1,3]],[["SV_TARGET",0,4]],[
        0x0300005a,0x106000,3,volume ? 0x04002858 : 0x04001858,0x107000,7,0x5555,
        0x03001062,0x101072,1,0x03000065,0x1020f2,0,token,...extra,...body,0x0100003e]));
      checkTranslation("pixel",ps);
      return ps;
    }
    const controls=1|(8<<9)|(7<<13)|(volume ? 15<<17 : 0);
    const offset=volume ? "vec3i(-8, 7, -1)" : "vec2i(-8, 7)";
    const lanes=volume ? ".xyz" : ".xy";
    const args="image7, sampler3, v1.xyzw"+lanes;
    const gradient=shader(73,controls,[0x101006,1,0x101556,1]);
    assert.deepEqual(gradient.samplerSlots,[3]);
    assert.deepEqual(gradient.textureSlots,[7]);
    assert.ok(gradient.wgsl.includes("textureSampleGrad("+args+", v1.xxxx"+lanes+", v1.yyyy"+lanes+", "+offset+").zyxw"));
    const scalar=[0x10102a,1];
    assert.ok(shader(74,undefined,scalar).wgsl.includes("textureSampleBias("+args+", v1.zzzz.x).zyxw"));
    assert.ok(shader(72,controls,scalar).wgsl.includes("textureSampleLevel("+args+", v1.zzzz.x, "+offset+").zyxw"));
    assert.ok(shader(69,controls,[]).wgsl.includes("textureSample("+args+", "+offset+").zyxw"));
    const ld=shader(45,controls,[],[0x4002,0,0,0,0]);
    assert.deepEqual(ld.samplerSlots,[]);
    assert.ok(ld.wgsl.includes(" + "+offset+");"));
    assert.match(ld.wgsl,/all\(q1p < q1d\)/);
    if (!volume) assert.throws(()=>shader(69,1|(1<<17),[]),/offset dimension/);
    for (const bad of [0,2,0x80000001,0x200001,0x41])
      assert.throws(()=>shader(69,bad,[]),/texel offset modifier/);
    assert.throws(()=>shader(61,controls,[]),/extended instruction/);
    assert.throws(()=>shader(73,undefined,scalar),/truncated operand/);
    assert.throws(()=>shader(74,controls,[]),/truncated operand/);
  }
});

test("SM4 LD and RESINFO reflect views independently of samplers",()=>{
  function shader(volume, ...args) {
    return translateSm4("pixel",program(false,[],[["SV_TARGET",0,4]],[
      volume ? 0x04002858 : 0x04001858,0x107000,17,0x5555,
      0x03000065,0x1020f2,0,
      ...args,0x0100003e,
    ]));
  }
  for (const volume of [false,true]) {
    const ld=[0x0a00002d,0x1020f2,0,0x4002,0,1,2,3,0x107c66,17];
    const ps=shader(volume,...ld);
    checkTranslation("pixel",ps);
    assert.deepEqual(ps.textureDimensions,[volume ? "3d" : "2d"]);
    assert.deepEqual(ps.textureSlots,[17]);
    assert.deepEqual(ps.samplerSlots,[]);
    assert.doesNotMatch(ps.wgsl,/sampler/);
    const invalid=shader(volume,...ld.with(7,0xffffffff));
    assert.match(invalid.wgsl,/vec4u\(0u, 1u, 2u, 4294967295u\)/);
    assert.match(ps.wgsl,/textureNumLevels\(image17\)/);
    assert.match(ps.wgsl,volume ? /textureLoad\(image17, vec3i/ : /textureLoad\(image17, vec2i/);
    assert.match(ps.wgsl,/\.zyxw;/);
    assert.throws(()=>shader(volume,...ld.slice(0,-1),19),/texture operand/);
    const info=mode=>shader(volume,0x0700003d | mode<<11,0x1020f2,0,0x4001,1,0x107e46,17);
    for (const mode of [0,1,2]) {
      const query=info(mode);
      checkTranslation("pixel",query);
      assert.equal(query.queriesTexture,true);
      assert.match(query.wgsl,/textureDimensions\(image17,/);
      assert.match(query.wgsl,/boundViews & 1u/);
      if (mode===1) assert.match(query.wgsl,volume ? /vec3f\(1\.\) \// : /vec2f\(1\.\) \//);
      if (mode===2) assert.match(query.wgsl,/bitcast<vec4f>\(vec4u\(/);
    }
    assert.throws(()=>info(3),/resinfo return type/);
  }
});
