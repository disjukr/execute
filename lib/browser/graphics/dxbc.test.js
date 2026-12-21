// SPDX-License-Identifier: MIT
import test from 'node:test';
import assert from 'node:assert/strict';
import {createShaderService} from './dxbc.js';
import {translateSm4} from './sm4.js';
import {checkTranslation} from './stage-contract.js';
import {program} from '../../tests/fixtures/dxbc-webgpu/modules.js';

const input={semantic:'POSITION',index:0,system:0,width:4,reg:0};

test('concurrent pipeline requests share compilation and retry failures',async()=>{
  let layouts=0,builds=0;
  const service=createShaderService({
    createPipelineLayout(){return ++layouts;},
    async createRenderPipelineAsync(){
      if (++builds===1) throw Error('compiler failed');
      return {builds};
    },
  });
  const vs={key:'vertex1',inputs:[input],outputs:[]};
  const pipeline=()=>service.pipeline(vs,{key:'pixel2',inputs:[]},{signature:JSON.stringify(vs.inputs)});
  await assert.rejects(Promise.all([pipeline(),pipeline()]),/compiler failed/);
  const [a,b]=await Promise.all([pipeline(),pipeline()]);
  assert.equal(a,b);
  assert.equal(await pipeline(),a);
  assert.equal(builds,2);
  assert.equal(layouts,1);
  service.dispose();
});

test('dual-source blend factors specialize pixel outputs without changing input locations or MRT',async()=>{
  const service=createShaderService({
    createPipelineLayout(){return {};},
    createShaderModule({code}){return code;},
    async createRenderPipelineAsync({fragment}){return fragment.module;},
  });
  const ps=translateSm4('pixel',program(false,[['COLOR',1,4]],
    [['SV_TARGET',1,4,0,3,0,1],['SV_TARGET',0,4]],[
      0x03001062,0x1010f2,1, 0x03000065,0x1020f2,0, 0x03000065,0x1020f2,1,
      0x05000036,0x1020f2,1,0x101e46,1, 0x05000036,0x1020f2,0,0x101e46,1, 0x0100003e,
    ]));
  const vs={key:'v',inputs:[],outputs:ps.inputs};
  const create=(factor,pixel=ps)=>service.pipeline(vs,{key:'p',module:ps.wgsl,...pixel},
    {signature:'[]'},{blend:{color:{srcFactor:'one',dstFactor:'zero'},alpha:{srcFactor:'one',dstFactor:factor}}});
  for (const factor of ['src1','one-minus-src1','src1-alpha','one-minus-src1-alpha']) {
    const source=await create(factor);
    assert.match(source,/^enable dual_source_blending;/);
    assert.match(source,/@location\(1\) r1: vec4f,/);
    assert.match(source,/@location\(0\) @blend_src\(1\) r1: vec4f,/);
    assert.match(source,/@location\(0\) @blend_src\(0\) r0: vec4f,/);
  }
  assert.equal(await create('src-alpha'),ps.wgsl);
  await assert.rejects(create('src1',{...ps,key:'one',outputs:ps.outputs.slice(1)}),/dual-source targets/);
  service.dispose();
});

test('pipeline cache separates strip restart formats from lists and non-indexed draws',async()=>{
  const service=createShaderService({
    createPipelineLayout(){return {};},
    async createRenderPipelineAsync({primitive}){return primitive;},
  });
  const vs={key:'v',inputs:[input],outputs:[]};
  const create=(topology,width)=>service.pipeline(vs,{key:'p',inputs:[]},{signature:JSON.stringify(vs.inputs)},
    {topology,indexed:width ? {index:{width}} : undefined});
  const list=await create('triangle-list');
  assert.equal(list,await create('triangle-list',2));
  assert.equal(list.stripIndexFormat,undefined);
  for (const topology of ['triangle-strip','line-strip']) {
    const plain=await create(topology);
    assert.equal(plain.topology,topology);
    assert.equal(plain.stripIndexFormat,undefined);
    for (const [width,format] of [[2,'uint16'],[4,'uint32']]) {
      const strip=await create(topology,width);
      assert.equal(strip.topology,topology);
      assert.equal(strip.stripIndexFormat,format);
      assert.equal(strip,await create(topology,width));
    }
  }
  service.dispose();
});

test('overlapping DXBC translations share identical work and keep responses ordered',async()=>{
  const previous=globalThis.Worker;
  let jobs=0;
  globalThis.Worker=class {
    postMessage({stage,bytes}){
      jobs++;
      const value={stage,profile:'sm4',inputs:[input],outputs:[{...input,semantic:'SV_POSITION',system:1}],
        uniformBytes:0,wgsl:String(bytes[0])};
      setTimeout(()=>this.onmessage({data:{value}}),5);
    }
    terminate(){}
  };
  const service=createShaderService({createShaderModule:({code})=>({code,getCompilationInfo:async()=>({messages:[]})})});
  try {
    const stage=n=>service.create({kind:'vertex',bytes:Uint8Array.of(n),persistent:true});
    const [a,b,c]=await Promise.all([stage(1),stage(2),stage(1)]);
    assert.equal(a,c);
    assert.equal(a.module.code,'1');
    assert.equal(b.module.code,'2');
    assert.equal(jobs,2);
  } finally {
    service.dispose();
    globalThis.Worker=previous;
  }
});

test('the DXBC worker rejects malformed bytecode and can immediately translate another job',async()=>{
  const replies=[];
  const before=globalThis.self;
  globalThis.self={postMessage:reply=>replies.push(reply)};
  try {
    await import("./dxbc-worker.js");
    const bytes=program(false,[],[["SV_TARGET",0,4]],[
      0x03000065,0x1020f2,0,0x05000036,0x1020f2,0,0x4001,0,0x0100003e,
    ]);
    for (const data of [{stage:"vertex",bytes},{stage:"pixel",bytes:null},{stage:"pixel",bytes}])
      await self.onmessage({data});
    assert.match(replies[0].error,/stage or version/);
    assert.match(replies[1].error,/invalid byte length/);
    checkTranslation("pixel",replies[2].value);
    assert.throws(()=>checkTranslation("pixel",{stage:"pixel",input:null,output:input,wgsl:"fake"}));
  } finally {
    if (before===undefined) delete globalThis.self;
    else globalThis.self=before;
  }
});
