// SPDX-License-Identifier: MIT
import test from 'node:test';
import assert from 'node:assert/strict';
import {createShaderService} from './dxbc.js';
import {signatureKey} from './stage-contract.js';

test('concurrent pipeline requests share compilation and retry failures',async()=>{
  let layouts=0,builds=0;
  const service=createShaderService({
    createPipelineLayout(){return ++layouts;},
    async createRenderPipelineAsync(){
      if (++builds===1) throw Error('compiler failed');
      return {builds};
    },
  });
  const vs={key:'vertex1',input:{semantic:'POSITION'}};
  const pipeline=()=>service.pipeline(vs,{key:'pixel2'},{signature:signatureKey(vs.input)});
  await assert.rejects(Promise.all([pipeline(),pipeline()]),/compiler failed/);
  const [a,b]=await Promise.all([pipeline(),pipeline()]);
  assert.equal(a,b);
  assert.equal(await pipeline(),a);
  assert.equal(builds,2);
  assert.equal(layouts,1);
  service.dispose();
});

test('overlapping DXBC translations share identical work and keep responses ordered',async()=>{
  const previous=globalThis.Worker;
  let jobs=0;
  const input={semantic:'POSITION',index:0,system:'none',type:'float32',
    width:4,register:0,mask:15,readWriteMask:15};
  globalThis.Worker=class {
    postMessage({stage,bytes}){
      jobs++;
      const value={stage,input,output:{...input,semantic:'SV_POSITION',system:'position'},wgsl:String(bytes[0])};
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
