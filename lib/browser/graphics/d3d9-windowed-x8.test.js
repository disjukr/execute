import assert from "node:assert/strict";
import {test} from "node:test";
import {checkD3D9WindowedX8Type,describeD3D9WindowedX8,resolveD3D9WindowedX8Create} from "./d3d9-windowed-x8.js";

function observations() {
  return {
    backend:"webgl2",generation:4,
    displayMode:{width:1920,height:1080,format:22,refreshRate:60},
    limits:{maxWidth:4096,maxHeight:2048,maxBytes:16*1024*1024},
    probe:{generation:4,width:32,height:32,backBufferFormat:22,storageFormat:"rgba8unorm",
      clear:"verified",present:"verified"},
  };
}
const query={adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:22,windowed:true};
const params={...query,backBufferWidth:0,backBufferHeight:0,backBufferCount:0,behaviorFlags:0x820,
  swapEffect:1,presentationInterval:0,multiSampleType:0,multiSampleQuality:0,enableAutoDepthStencil:false,
  autoDepthStencilFormat:0,flags:0,fullScreenRefreshRate:0};
const client={width:640,height:480};
const unsupported={status:"not-available"};

test("only observed clear and present on the live X8 renderer produce a descriptor",()=>{
  assert.equal(describeD3D9WindowedX8(),null);
  const input=observations(),output=describeD3D9WindowedX8(input);
  assert.equal(output.generation,4);
  assert.deepEqual(output.displayMode,input.displayMode);
  assert.equal(output.storageFormat,"rgba8unorm");
  assert.equal(output.backBufferFormat,22);
  assert.ok(Object.isFrozen(output) && Object.isFrozen(output.displayMode) && Object.isFrozen(output.limits));
  input.displayMode.width=1;
  input.limits.maxBytes=4;
  assert.equal(output.displayMode.width,1920);
  assert.equal(output.limits.maxBytes,16*1024*1024);

  for (const change of [{backend:"webgpu"},{generation:5},{generation:0},{probe:null},
    {limits:{...input.limits,maxWidth:31}},{displayMode:{...input.displayMode,format:21}}])
    assert.equal(describeD3D9WindowedX8({...observations(),...change}),null);
  for (const change of [{clear:undefined},{present:"failed"},{present:true},{generation:3},
    {width:0},{height:8192},{storageFormat:"bgra8unorm"},{backBufferFormat:21}]) {
    const a=observations();
    assert.equal(describeD3D9WindowedX8({...a,probe:{...a.probe,...change}}),null);
  }
});

test("one format resolver accepts windowed UNKNOWN/X8 only from a current descriptor",()=>{
  const output=describeD3D9WindowedX8(observations());
  for (const format of [0,22]) assert.deepEqual(
    checkD3D9WindowedX8Type(output,4,{...query,backBufferFormat:format}),
    {status:"admitted",backBufferFormat:22});
  for (const change of [{windowed:false},{deviceType:2},{adapterFormat:21},{backBufferFormat:21}])
    assert.deepEqual(checkD3D9WindowedX8Type(output,4,{...query,...change}),unsupported);
  for (const [descriptor,current] of [[null,4],[output,5],[output,undefined]])
    assert.deepEqual(checkD3D9WindowedX8Type(descriptor,current,query),unsupported);
  for (const change of [{adapter:1},{adapter:-1},{windowed:1},{deviceType:"1"},{backBufferFormat:NaN}])
    assert.deepEqual(checkD3D9WindowedX8Type(output,4,{...query,...change}),{status:"invalid-call"});
});

test("creation resolves HWND size and count, does not mutate inputs or issue a resource",()=>{
  const output=describeD3D9WindowedX8(observations());
  const request=Object.freeze({...params,backBufferFormat:0});
  const admitted=resolveD3D9WindowedX8Create(output,4,request,client);
  assert.deepEqual(admitted,{status:"admitted",generation:4,adapter:0,backBufferWidth:640,backBufferHeight:480,
    backBufferCount:1,backBufferFormat:22,storageFormat:"rgba8unorm",targetBytes:1_228_800});
  assert.equal(request.backBufferFormat,0);
  const mixed=resolveD3D9WindowedX8Create(output,4,{...params,backBufferWidth:800}, {height:480});
  assert.equal(mixed.backBufferWidth,800);
  assert.equal(mixed.backBufferHeight,480);
  assert.deepEqual(resolveD3D9WindowedX8Create(output,4,params,{width:0,height:0}),{status:"invalid-call"});
  assert.equal(resolveD3D9WindowedX8Create(output,4,{...params,backBufferWidth:320,backBufferHeight:240}).status,"admitted");
});

test("over-limit and unproven profiles are not admitted; malformed scalar shapes stay invalid",()=>{
  const output=describeD3D9WindowedX8(observations());
  for (const change of [{backBufferWidth:4097},{backBufferHeight:2049},{backBufferWidth:4096,backBufferHeight:2048},
    {behaviorFlags:0x40},{backBufferCount:2},{swapEffect:2},{presentationInterval:0x80000000},{multiSampleType:2},
    {multiSampleQuality:1},{enableAutoDepthStencil:true},{autoDepthStencilFormat:75},{flags:1},{fullScreenRefreshRate:60}])
    assert.deepEqual(resolveD3D9WindowedX8Create(output,4,{...params,...change},client),unsupported);
  for (const change of [{backBufferWidth:-1},{backBufferHeight:2**32},{presentationInterval:"0"},
    {multiSampleQuality:undefined},{enableAutoDepthStencil:0}])
    assert.deepEqual(resolveD3D9WindowedX8Create(output,4,{...params,...change},client),{status:"invalid-call"});
  const edge=resolveD3D9WindowedX8Create(output,4,{...params,backBufferWidth:4096,backBufferHeight:1024},client);
  assert.equal(edge.status,"admitted");
  assert.equal(edge.targetBytes,16*1024*1024);
  assert.deepEqual(resolveD3D9WindowedX8Create(output,5,params,client),unsupported);
});

test("large DWORD sizes cannot wrap around the measured byte budget",()=>{
  const observed=observations();
  const giant={maxWidth:0xffffffff,maxHeight:0xffffffff,maxBytes:Number.MAX_SAFE_INTEGER};
  const descriptor=describeD3D9WindowedX8({...observed,limits:giant});
  assert.ok(descriptor);
  const width=0xffffffff,height=0xffffffff;
  assert.deepEqual(resolveD3D9WindowedX8Create(descriptor,4,{...params,
    backBufferWidth:width,backBufferHeight:height},client),unsupported);
  assert.equal(describeD3D9WindowedX8({...observed,limits:giant,probe:{...observed.probe,width,height}}),null);
});
