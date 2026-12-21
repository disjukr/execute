import {test} from "node:test";
import assert from "node:assert/strict";
import {bindDxgiProcesses,bindDxgiTestDevice} from "./dxgi-test-device.js";

test("GPU query reissue, release and process exit detach pending timestamps",async()=>{
  const pending=[], lost=Promise.withResolvers();
  const group=bindDxgiProcesses({
    backend:"webgpu",device:1,lost:lost.promise,
    textureFormats:["bgra8unorm"],presentTextureFormat:"bgra8unorm",
    measureGpu(){ const token=Promise.withResolvers(); pending.push(token); return token.promise; },
  },{});
  const send=(height,pid=32)=>group.transfer({pid,command:36,resource:7,width:2,height});
  for (const pid of [32,64]) assert.equal(await group.transfer({pid,command:1}),0);
  assert.equal(await send(1),0);
  assert.equal(await send(2),1);
  assert.equal(await send(1),0);
  pending[0].resolve(10n);
  assert.equal(await send(2),1);
  pending[1].resolve(0x12345678abcdef01n);
  assert.deepEqual(await send(2),new Uint32Array([0xabcdef01,0x12345678]));
  assert.equal(await send(2,64),0xc000000d);
  assert.equal(await send(3),0);
  assert.equal(await send(2),0xc000000d);
  assert.equal(await send(1),0);
  await group.releaseProcess(32);
  pending[2].resolve(100n);
  assert.equal(await send(2),0xc0000008);
  await group.dispose();
});

test("D3D11 processes have independent handles, snapshots and lifetimes on one GPU",async()=>{
  const lost=Promise.withResolvers(),freed=[],dropped=[];
  const snapshots={
    freeze:async texture=>texture.width+200,
    accepts:()=>true,
    drop(id){dropped.push(id); return true;},
  };
  const group=bindDxgiProcesses({
    backend:"webgpu",device:1,lost:lost.promise,textureSnapshots:true,textureClears:true,
    textureFormats:["bgra8unorm"],createTexture2D:desc=>desc,
    clearTexture2D:()=>1,destroyTexture:t=>freed.push(t.width),
  },{snapshots});
  const parent=new Uint32Array(new SharedArrayBuffer(4)),child=new Uint32Array(new SharedArrayBuffer(4));
  const send=(pid,command,data={})=>group.transfer({pid,command,...data});
  const removed=0xc0000008;
  assert.equal(await send(32,1,{d3d11Status:parent}),0);
  const rt=await send(32,9,{width:12,height:8});
  assert.equal(await send(64,4,{resource:rt}),removed);
  assert.equal(await send(64,1,{d3d11Status:child}),0);
  assert.equal(await send(64,4,{resource:rt}),removed);
  const resource=await send(64,9,{width:20,height:8});
  assert.equal(resource,rt);
  assert.equal(await send(64,10,{resource,bytes:new Uint8Array(16)}),0);
  const id=await send(64,7,{resource,width:1,height:0});
  assert.equal(id,220);
  assert.equal(group.accepts(64,new Set([id])),true);
  assert.equal(group.accepts(32,new Set([id])),false);
  assert.equal(await send(32,8,{resource:id}),removed);
  await group.releaseProcess(64);
  assert.deepEqual(freed,[20]);
  assert.deepEqual(dropped,[id]);
  assert.equal(child[0],removed);
  assert.equal(parent[0],0);
  assert.equal(await send(32,4,{resource:rt}),0);
  assert.deepEqual(freed,[20,12]);
  assert.equal(await send(64,1,{d3d11Status:child}),0);
  assert.equal(await send(64,4,{resource}),removed);
  lost.resolve();
  await lost.promise;
  assert.equal(parent[0],removed);
  assert.equal(child[0],removed);
  assert.equal(await send(128,1),removed);
  await group.dispose();
});

test("D3D11 uploads each mip and array slice against its own extent",async()=>{
  const uploads=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,
    textureFormats:["bgra8unorm","rgba8unorm"],createTexture2D:desc=>desc,
    uploadTexture2D(texture,rect,source){uploads.push({texture,rect,source});return uploads.length;},
  },{windowFixture:true,sampledTextures:true});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const desc={command:2,width:7,height:4,mipLevelCount:3,arrayLayerCount:2,format:"rgba8unorm"};
  for (const props of [{mipLevelCount:4},{arrayLayerCount:0},{arrayLayerCount:257},
      {command:9}])
    assert.equal(await transfer({...desc,...props}),invalid);
  const resource=await transfer(desc);
  const upload=(subresource,width,height,pitch=width*4)=>transfer({
    command:3,resource,subresource,width,height,bytesPerRow:pitch,bytes:new Uint8Array((height-1)*pitch+width*4),
  });
  assert.equal(await upload(4,3,2,16),0);
  assert.equal(uploads[0].texture.mipLevelCount,3);
  assert.equal(uploads[0].texture.arrayLayerCount,2);
  assert.equal(uploads[0].source.data.length,28);
  assert.deepEqual(uploads[0].rect,{x:0,y:0,width:3,height:2,mipLevel:1,arrayLayer:1});
  assert.equal(await upload(5,1,1),0);
  assert.equal(await upload(6,7,4),invalid);
  assert.equal(await upload(1,7,4),invalid);
  const region=x=>transfer({command:25,resource,
    bytes:new Uint8Array(Uint32Array.of((4<<16)|x,1,1,1,0xff).buffer)});
  assert.equal(await region(2),0);
  assert.deepEqual(uploads[2].rect,{x:2,y:1,width:1,height:1,mipLevel:1,arrayLayer:1});
  assert.equal(await region(3),invalid);
  assert.equal(uploads.length,3);
});

test("RGBA8 render targets present to their HWND without opening the staging path",async()=>{
  let closed=0,published=0;
  const device={
    backend:"webgpu",device:42,textureSnapshots:true,textureClears:true,maxTextureDimension2D:2048,
    textureFormats:["bgra8unorm","rgba8unorm"],renderTargetFormats:["bgra8unorm","rgba8unorm"],
    lost:new Promise(()=>{}),
    createTexture2D:desc=>desc,
    clearTexture2D:()=>1,
    snapshotTexture2D(target,throughSerial) {
      return {device:42,throughSerial,bitmap:{...target,close(){closed++;}}};
    },
  };
  const transfer=bindDxgiTestDevice(device,{windowFixture:true});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const desc={command:9,width:640,height:480,format:"rgba8unorm"};
  assert.equal(await transfer({...desc,width:2049}),invalid);
  const resource=await transfer(desc);
  assert.equal(resource,1);
  const present={command:5,resource,publishDxgiWindow(bitmap) {
    assert.equal(bitmap.width,640);
    assert.equal(bitmap.height,480);
    published++;
    return true;
  }};
  assert.equal(await transfer(present),invalid);
  assert.equal(await transfer({command:10,resource,bytes:new Uint8Array(16)}),0);
  assert.equal(await transfer({command:5,resource}),invalid);
  assert.equal(await transfer(present),0);
  assert.equal(published,1);
  assert.equal(closed,1);
  assert.equal(await transfer({...present,publishDxgiWindow:()=>false}),0xc0000008);
  assert.equal(closed,2);
});

test("Runtime staging textures accept full sampled frames only after a same-size copy",async()=>{
  const invalid=0xc000000d,width=257,height=133,length=width*height*4;
  const data=new Uint8Array(length);
  let copies=0,reads=0;
  const device={
    backend:"webgpu",textureFormats:["bgra8unorm","rgba8unorm"],textureSnapshots:true,maxTextureDimension2D:2048,
    lost:new Promise(()=>{}),createTexture2D:desc=>desc,
    uploadTexture2D:()=>1,copyTexture2D:()=>1+(++copies),
    readTexture2D(){ ++reads; return data; },
  };
  const stage={command:19,width,height,format:"rgba8unorm"};
  const fixture=bindDxgiTestDevice(device,{readbackFixture:true,windowFixture:true});
  assert.equal(await fixture({command:1}),0);
  assert.equal(await fixture(stage),invalid);
  const transfer=bindDxgiTestDevice(device,{readbackFixture:true,windowFixture:true,sampledTextures:true});
  assert.equal(await transfer({command:1}),0);
  assert.equal(await transfer({...stage,width:2049}),invalid);
  const resource=await transfer(stage);
  const short=await transfer({...stage,height:height-1});
  const src=await transfer({...stage,command:2});
  const copy={command:17,resource,width:src,height:0};
  assert.equal(await transfer(copy),invalid);
  assert.equal(await transfer({command:3,resource:src,width,height,bytes:data,bytesPerRow:width*4}),0);
  assert.equal(await transfer({...copy,resource:short}),invalid);
  assert.equal(await transfer(copy),0);
  assert.equal(copies,1);
  assert.equal(await transfer({command:20,resource:src,length}),invalid);
  assert.equal(await transfer({command:20,resource,length:length-4}),invalid);
  assert.equal(await transfer({command:20,resource,length}),data);
  assert.equal(reads,1);
});

test("D3D11 preserves compressed BC blocks or decodes through Wine when the GPU lacks support",async()=>{
  for (const bc of [1,2,3]) for (const suffix of ["","-srgb"]) {
    const format="bc"+bc+"-rgba-unorm"+suffix;
    for (const native of [true,false]) {
      const uploads=[],decodes=[];
      const device={
        backend:"webgpu",textureFormats:["rgba8unorm","bgra8unorm","rgba8unorm-srgb",...(native ? [format] : [])],
        textureSnapshots:true,lost:new Promise(()=>{}),createTexture2D:desc=>desc,
        uploadTexture2D(...args) {uploads.push(args);return uploads.length;},
      };
      const transfer=bindDxgiTestDevice(device,{sampledTextures:true,windowFixture:true,
        async decodeBlocks(type,level) {
          decodes.push({type,...level});
          return new Uint8Array(level.width*level.height*4);
        },
      });
      assert.equal(await transfer({command:1}),0);
      const desc={command:2,width:12,height:8,format,mipLevelCount:4,arrayLayerCount:2};
      assert.equal(await transfer({...desc,width:11}),0xc000000d);
      const resource=await transfer(desc);
      assert.equal(resource,1);
      const size=bc===1 ? 8 : 16;
      const bytesPerRow=size*3+1,bytes=new Uint8Array(size*6+1);
      const upload={command:3,width:12,height:8,resource,bytes,bytesPerRow};
      assert.equal(await transfer({...upload,bytes:bytes.subarray(1)}),0xc000000d);
      assert.equal(await transfer({...upload,bytesPerRow:size*3-1}),0xc000000d);
      assert.equal(await transfer(upload),0);
      const tiny={...upload,subresource:7,width:1,height:1,bytes:new Uint8Array(size),bytesPerRow:size};
      assert.equal(await transfer({...tiny,subresource:8}),0xc000000d);
      assert.equal(await transfer(tiny),0);
      const patch=new Uint32Array(4+size/4);
      patch.set([(1<<16)|4,0,2,4]); // last block of a 6x4 mip
      const update=()=>transfer({command:25,resource,bytes:new Uint8Array(patch.buffer)});
      assert.equal(await update(),0);
      patch[0]=1<<16;
      assert.equal(await update(),0xc000000d);
      assert.equal(uploads.length,3);
      assert.equal(uploads[0][0].format,native ? format : "rgba8unorm"+suffix);
      assert.equal(uploads[0][2].bytesPerRow,native ? bytesPerRow : 48);
      assert.equal(uploads[1][2].data.length,native ? size : 4);
      assert.deepEqual(uploads[2][1],{x:4,y:0,width:2,height:4,mipLevel:1,arrayLayer:0});
      if (native) assert.equal(uploads[0][2].data,bytes);
      else assert.deepEqual(decodes[0],{type:bc,width:12,height:8,bytes,bytesPerRow});
      assert.equal(decodes.length,native ? 0 : 3);
    }
  }
});

test("D3D11 uses negotiated texture limits for color, depth, readback and array slices",async()=>{
  const allocations=[],uploads=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",textureSnapshots:true,textureClears:true,lost:new Promise(()=>{}),
    textureFormats:["bgra8unorm"],maxTextureDimension2D:16384,maxTextureArrayLayers:1024,
    createTexture2D(desc){allocations.push(desc);return desc;},
    createDepth(width,height){allocations.push({width,height});return {};},
    uploadTexture2D(texture,rect){uploads.push(rect);return 1;},
  },{windowFixture:true,sampledTextures:true,readbackFixture:true});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  for (const command of [2,9,19,27]) {
    assert.equal(await transfer({command,width:16385,height:1}),invalid);
    assert.equal(await transfer({command,width:3840,height:2160}),allocations.length);
  }
  assert.equal(allocations.length,4);
  const array={command:2,width:2048,height:2048,arrayLayerCount:5,mipLevelCount:12};
  assert.equal(await transfer(array),5);
  assert.equal(await transfer({...array,arrayLayerCount:1025}),invalid);
  const resource=await transfer({command:2,width:16384,height:1,arrayLayerCount:1024,mipLevelCount:15});
  assert.equal(resource,6);
  assert.equal(await transfer({command:3,resource,width:1,height:1,subresource:1024*15-1,
    bytesPerRow:4,bytes:new Uint8Array(4)}),0);
  assert.deepEqual(uploads[0],{x:0,y:0,width:1,height:1,mipLevel:14,arrayLayer:1023});
  const bytes=new Uint8Array(16+65536);
  new Uint32Array(bytes.buffer,0,4).set([0,0,16384,1]);
  assert.equal(await transfer({command:25,resource,bytes}),0);
  assert.equal(uploads[1].width,16384);
});

test("D3D11 uploads a full shader resource with a checked source pitch in one write",async()=>{
  const uploads=[];
  const device={
    backend:"webgpu",textureFormats:["bgra8unorm","rgba8unorm"],textureSnapshots:true,maxTextureDimension2D:2048,
    lost:new Promise(()=>{}),createTexture2D:desc=>desc,
    uploadTexture2D(...args) {uploads.push(args);return uploads.length;},
  };
  const transfer=bindDxgiTestDevice(device,{windowFixture:true,sampledTextures:true});
  assert.equal(await transfer({command:1}),0);
  const desc={command:2,width:1024,height:1024,format:"rgba8unorm"};
  assert.equal(await transfer({...desc,height:2049}),0xc000000d);
  const resource=await transfer(desc);
  assert.equal(resource,1);
  const bytesPerRow=4100,bytes=new Uint8Array(1023*bytesPerRow+4096);
  const upload={command:3,width:1024,height:1024,resource,bytes,bytesPerRow};
  assert.equal(await transfer({...upload,bytes:bytes.subarray(1)}),0xc000000d);
  assert.equal(await transfer({...upload,bytesPerRow:4095}),0xc000000d);
  assert.equal(await transfer(upload),0);
  assert.equal(uploads.length,1);
  assert.equal(uploads[0][0].format,"rgba8unorm");
  assert.equal(uploads[0][2].data,bytes);
  const region=new Uint32Array([1022,800,2,1,0x80000000,0xff000000]);
  const patch=()=>transfer({command:25,resource,bytes:new Uint8Array(region.buffer)});
  assert.equal(await patch(),0);
  assert.deepEqual(uploads[1][1],{x:1022,y:800,width:2,height:1});
  assert.equal(uploads[1][2].data[3],128);
  region[0]++;
  assert.equal(await patch(),0xc000000d);
  const legacy=bindDxgiTestDevice(device,{windowFixture:true});
  assert.equal(await legacy({command:1}),0);
  assert.equal(await legacy(desc),0xc000000d);
});

test("shader and input layout transfers preserve bytecode beyond 64 KiB",async()=>{
  const received=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:9,textureSnapshots:true,textureClears:true,
    textureFormats:["bgra8unorm"],renderTargetFormats:["bgra8unorm"],lost:new Promise(()=>{}),
  },{windowFixture:true,sampledTextures:true,shaderService:{create:request=>received.push(request)}});
  assert.equal(await transfer({command:1}),0);
  const bytes=new Uint8Array(65536+32);
  for (const [command,width] of [[13,1],[13,2],[14,1]])
    assert.equal(await transfer({command,width,height:0,bytes}),0);
  assert.deepEqual(received.map(r=>r.kind),["vertex","pixel","layout"]);
  for (const r of received) assert.equal(r.bytes.byteLength,bytes.length);
});

test("aliased dynamic vertex slots travel as one aligned draw payload",async()=>{
  const calls=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:9,textureSnapshots:true,textureClears:true,
    textureFormats:["bgra8unorm"],renderTargetFormats:["bgra8unorm"],lost:new Promise(()=>{}),
    createTexture2D:desc=>desc,
    drawGeometry(...args){calls.push(args);return calls.length;},
  },{windowFixture:true,sampledTextures:true,shaderService:{create:({kind})=>({kind})}});
  assert.equal(await transfer({command:1}),0);
  const resource=await transfer({command:9,width:64,height:64});
  const shader=(command,width)=>transfer({command,width,height:1,bytes:new Uint8Array(64)});
  const vs=await shader(13,1),ps=await shader(13,2),layout=await shader(14,2);
  const packet=Uint32Array.of(vs,ps,layout,64,0,1,3,8,0,32|1<<8|1<<28,16,0,
    0,32,8,0, 1,2,3,4, ...Array.from({length:16},(_,i)=>i+5));
  const draw=()=>transfer({command:29,resource,bytes:new Uint8Array(packet.buffer)});
  assert.equal(await draw(),0);
  const args=calls[0],options=args.at(-3);
  assert.equal(options.inlineVertices,true);
  assert.equal(args[1],options.streams[0].handle);
  assert.equal(options.streams[0].offset,32);
  assert.deepEqual(new Uint32Array(args[1].buffer,args[1].byteOffset,16),packet.slice(20));
  assert.equal(args[3],1);
  for (const [i,value] of [[3,0],[3,66],[3,80],[4,64],[9,32|1<<28|1<<29],[12,resource],[13,64],[14,0]]) {
    const before=packet[i];packet[i]=value;
    assert.equal(await draw(),0xc000000d);
    packet[i]=before;
  }
  assert.equal(calls.length,1);
});

test("procedural MSAA draws validate system inputs, sample masks and matching depth",async()=>{
  const seen=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:9,textureSnapshots:true,textureClears:true,
    textureFormats:["bgra8unorm"],renderTargetFormats:["bgra8unorm"],lost:new Promise(()=>{}),
    createTexture2D:desc=>desc,
    createDepth:(width,height,format,sampleCount)=>({width,height,format,sampleCount}),
    drawGeometry(...args){seen.push(args);return seen.length;},
  },{windowFixture:true,shaderService:{
    create:({kind,bytes})=>({kind,inputs:[{system:bytes[0]}],uniformBytes:0}),
  }});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const allocate=(command,sampleCount)=>transfer({command,width:32,height:16,sampleCount});
  const color=await allocate(9,4),depth=await allocate(27,4),single=await allocate(27,1);
  assert.equal(await allocate(9,2),invalid);
  assert.equal(await allocate(2,4),invalid);
  const shader=(width,system)=>transfer({command:13,width,height:1,bytes:new Uint8Array(64).fill(system)});
  const vs=await shader(1,6),ps=await shader(2,0);
  const draw=(vertex,mask,z)=>transfer({command:29,resource:color,bytes:new Uint8Array(
    Uint32Array.of(vertex,ps,0,0,0,0,3,0,z,(mask<<23)|0x32,0,0).buffer)});
  assert.equal(await draw(vs,0,depth),invalid);
  assert.equal(await draw(vs,16,depth),invalid);
  assert.equal(await draw(vs,15,single),invalid);
  assert.equal(await draw(await shader(1,0),15,depth),invalid);
  assert.equal(await draw(vs,5,depth),0);
  assert.equal(seen[0][0].sampleCount,4);
  assert.equal(seen[0][1],null);
  assert.equal(seen[0].at(-2).sampleCount,4);
  assert.deepEqual(seen[0].at(-3).multisample,{count:4,mask:5});
});

test("D3D11 draws consume live matching depth surfaces, constant data and a single owned vertex stream",async()=>{
  const seen=[],clears=[];
  let retired=0;
  const device={
    backend:"webgpu",device:9,textureSnapshots:true,textureClears:true,immutableVertexBuffers:true,
    textureFormats:["bgra8unorm","rgba8unorm"],renderTargetFormats:["rgba8unorm"],lost:new Promise(()=>{}),
    createTexture2D:desc=>desc,
    createDepth:(width,height)=>({width,height,destroy(){retired++;}}),
    clearDepth(...args) {clears.push(args);},
    createImmutableVertexBuffer:bytes=>bytes.slice(),
    drawGeometry(...args) {seen.push(args);return seen.length;},
  };
  const transfer=bindDxgiTestDevice(device,{windowFixture:true,didCreateVertexBuffer(){},
    shaderService:{create:({kind})=>({kind,uniformBytes:kind==="vertex" ? 64 : 0})}});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const target=await transfer({command:9,width:800,height:600,format:"rgba8unorm"});
  const depth=await transfer({command:27,width:800,height:600});
  const smaller=await transfer({command:27,width:400,height:600});
  assert.equal(await transfer({command:28,resource:target,width:1,height:0}),invalid);
  assert.equal(await transfer({command:28,resource:depth,width:4,height:0}),invalid);
  assert.equal(await transfer({command:28,resource:depth,width:0x1903,height:0xffffff}),0);
  assert.deepEqual(clears[0].slice(1),[3,1,25]);
  const shader=(command,width)=>transfer({command,width,height:1,bytes:new Uint8Array(64)});
  const vs=await shader(13,1), ps=await shader(13,2), layout=await shader(14,2);
  const vb=await transfer({command:12,bytes:new Uint8Array(864)});
  const packet=new Uint32Array(12+16);
  packet.set([vs,ps,layout,vb,0,0,36,24,depth,0x32,64,0,0x3f800000]);
  const draw=(index,value)=>{
    const bytes=packet.slice();
    if (index!==undefined) bytes[index]=value;
    return transfer({command:29,resource:target,bytes:new Uint8Array(bytes.buffer)});
  };
  for (const [i,v] of [[0,ps],[3,depth],[7,3],[8,smaller],[8,target],[9,0],[10,48],[11,16]]) {
    assert.equal(await draw(i,v),invalid);
  }
  assert.equal(await draw(),0);
  assert.equal(seen.length,1);
  const [opts,attachment,uniforms]=seen[0].slice(-3);
  assert.equal(attachment,clears[0][0]);
  assert.equal(opts.cullMode,"none");
  assert.deepEqual(opts.depthStencil,{format:"depth24plus-stencil8",depthCompare:"less",depthWriteEnabled:true});
  assert.deepEqual([...uniforms[0].slice(0,4)],[0,0,128,63]);
  const fp=await transfer({command:27,width:800,height:600,format:"depth32float"});
  const clearFp=(width,height,format="depth32float")=>transfer({command:28,resource:fp,width,height,format});
  assert.equal(await clearFp(2,0),invalid);
  assert.equal(await clearFp(1,0x3f800001),invalid);
  assert.equal(await clearFp(1,0,"bgra8unorm"),invalid);
  assert.equal(await clearFp(1,0x3e000001),0);
  assert.equal(clears[1][2],new Float32Array(Uint32Array.of(0x3e000001).buffer)[0]);
  assert.equal(await draw(8,fp),0);
  assert.equal(seen[1].at(-3).depthStencil.format,"depth32float");
  const wide="depth32float-stencil8";
  const packed=await transfer({command:27,width:800,height:600,format:wide});
  const clear={command:28,resource:packed,width:0x4503,height:0x3f000000,format:wide};
  assert.equal(await transfer({...clear,format:"depth32float"}),invalid);
  assert.equal(await transfer({...clear,height:0x3f800001}),invalid);
  assert.equal(await transfer(clear),0);
  assert.deepEqual(clears[2].slice(1),[3,0.5,0x45]);
  assert.equal(await draw(8,packed),0);
  assert.equal(seen[2].at(-3).depthStencil.format,wide);
  const stencil=Uint32Array.of(...packet.subarray(0,12),
    0x08040101,0x03080602,0x07ff,3,...packet.subarray(12));
  stencil[9]|=1<<17;
  const submitStencil=()=>transfer({command:29,resource:target,bytes:new Uint8Array(stencil.buffer)});
  assert.equal(await submitStencil(),0);
  const {depthStencil,stencilReference}=seen[3].at(-3);
  assert.equal(stencilReference,3);
  assert.equal(depthStencil.stencilReadMask,255);
  assert.equal(depthStencil.stencilWriteMask,7);
  assert.deepEqual(depthStencil.stencilFront,{compare:'always',failOp:'keep',depthFailOp:'keep',passOp:'increment-clamp'});
  assert.deepEqual(depthStencil.stencilBack,{compare:'equal',failOp:'zero',depthFailOp:'invert',passOp:'decrement-wrap'});
  assert.deepEqual([...seen[3].at(-1)[0].slice(0,4)],[0,0,128,63]);
  for (const [i,value] of [[8,fp],[9,0x40032],[12,0],[13,0x09010101],[14,65536],[15,256]]) {
    const prior=stencil[i]; stencil[i]=value;
    assert.equal(await submitStencil(),invalid);
    stencil[i]=prior;
  }
  // The viewport follows optional stencil state and precedes the constant buffers.
  const vp=Uint32Array.of(...stencil.subarray(0,16),0,0,0,0,0,0,0,0,...stencil.subarray(16));
  vp[9]|=1<<18;
  const fields=new Float32Array(vp.buffer,64,6);
  fields.set([-0.5,24,680,420,0.25,0.75]);
  const submitViewport=(bytes=new Uint8Array(vp.buffer))=>transfer({command:29,resource:target,bytes});
  assert.equal(await submitViewport(),0);
  assert.deepEqual(seen[4].at(-3).viewport,[...fields]);
  assert.equal(seen[4].at(-3).stencilReference,3);
  assert.deepEqual(seen[4].at(-1)[0],uniforms[0]);
  for (const [i,value] of [[0,NaN],[1,Infinity],[2,0],[3,-1],[4,1],[5,1.5]]) {
    const old=fields[i]; fields[i]=value;
    assert.equal(await submitViewport(),invalid);
    fields[i]=old;
  }
  for (const [i,value] of [[9,vp[9]|5<<19],[9,vp[9]|1<<31],[22,1],[23,1]]) {
    const old=vp[i]; vp[i]=value;
    assert.equal(await submitViewport(),invalid);
    vp[i]=old;
  }
  assert.equal(await submitViewport(new Uint8Array(vp.buffer,0,92)),invalid);
  assert.equal(seen.length,5);
  for (const [code,name,count] of [[1,"triangle-strip",4],[2,"line-list",2],[3,"line-strip",5],[4,"point-list",1]]) {
    vp[9]=stencil[9]|1<<18|code<<19;
    vp[6]=count;
    assert.equal(await submitViewport(),0);
    assert.equal(seen.at(-1).at(-3).topology,name);
    assert.deepEqual(seen.at(-1).at(-3).viewport,[...fields]);
    vp[6]=code===2 ? 3 : 0;
    assert.equal(await submitViewport(),invalid);
  }
  // Non-indexed Draw can carry a scissor and separate alpha blending before
  // the optional stencil, viewport and constants.
  vp[5]=12;
  vp[6]=4;
  vp[9]=stencil[9]|1<<18|1<<19|1<<22;
  const blended=Uint32Array.of(...vp.subarray(0,12),2,3,400,300,0x0b010605,0x010602,0,0,...vp.subarray(12));
  const submitBlend=()=>submitViewport(new Uint8Array(blended.buffer));
  assert.equal(await submitBlend(),0);
  const out=seen.at(-1).at(-3);
  assert.equal(out.indexed,undefined);
  assert.deepEqual(out.scissor,{left:2,top:3,right:400,bottom:300});
  assert.equal(out.blend.color.srcFactor,"src-alpha");
  assert.equal(out.blend.alpha.srcFactor,"one");
  assert.equal(out.writeMask,11);
  assert.deepEqual(out.viewport,[...fields]);
  assert.equal(out.stencilReference,3);
  assert.deepEqual(seen.at(-1).at(-1)[0],uniforms[0]);
  blended[16]=0x0f011110;
  blended[17]=0x011312;
  assert.equal(await submitBlend(),0);
  assert.deepEqual(seen.at(-1).at(-3).blend,{
    color:{operation:"add",srcFactor:"src1",dstFactor:"one-minus-src1"},
    alpha:{operation:"add",srcFactor:"src1-alpha",dstFactor:"one-minus-src1-alpha"},
  });
  for (const [i,value] of [[9,blended[9]|1<<23],[12,400],[14,801],[15,601],[16,0x10000000],[17,0],[18,1],[19,1]]) {
    const prior=blended[i]; blended[i]=value;
    assert.equal(await submitBlend(),invalid);
    blended[i]=prior;
  }
  assert.equal(await submitViewport(),invalid);
  assert.equal(await transfer({command:4,resource:depth}),0);
  assert.equal(retired,1);
  assert.equal(await draw(),invalid);
});

test("the per-device status word follows open, close and irreversible loss",async()=>{
  const lost=Promise.withResolvers();
  const statusWord=new Uint32Array(new SharedArrayBuffer(4));
  const transfer=bindDxgiTestDevice({backend:"webgpu",lost:lost.promise,
    textureFormats:["bgra8unorm"],textureSnapshots:true},{windowFixture:true,statusWord});
  const checkStatus=async value=>{
    assert.equal(Atomics.load(statusWord,0),value);
    assert.equal(await transfer({command:11}),value);
  };
  await checkStatus(0xc0000008);
  assert.equal(await transfer({command:1}),0);
  await checkStatus(0);
  assert.equal(await transfer({command:6}),0);
  await checkStatus(0xc0000008);
  assert.equal(await transfer({command:1}),0);
  lost.resolve();
  await lost.promise;
  await checkStatus(0xc0000008);
  assert.equal(await transfer({command:6}),0);
  assert.equal(await transfer({command:1}),0xc0000008);
  await checkStatus(0xc0000008);
});

test("D3D11 indexed draws resolve live buffers, scissors, separate alpha blending and sampled images",async()=>{
  const draws=[],indices=[];
  const reflection={kind:"pixel",samplesTexture:true};
  const device={backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,textureClears:true,
    textureFormats:["bgra8unorm"],createTexture2D:desc=>desc,clearTexture2D:()=>1,
    createTexture3D:desc=>desc,uploadTexture3D:()=>1,
    createGeometryBuffer:(bytes,index)=>({bytes,index}),destroyIndexBuffer:v=>indices.push(v),
    drawGeometry(...args) {draws.push(args);return 1+draws.length;},
  };
  const transfer=bindDxgiTestDevice(device,{windowFixture:true,sampledTextures:true,
    shaderService:{create:({kind})=>kind==="pixel" ? reflection : {kind}}});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const target=await transfer({command:9,width:90,height:60});
  const texture=await transfer({command:9,width:60,height:35});
  const shader=(command,width)=>transfer({command,width,height:1,bytes:new Uint8Array(64)});
  const vs=await shader(13,1), ps=await shader(13,2), layout=await shader(14,2);
  const vb=await transfer({command:12,width:1,bytes:new Uint8Array(197800)});
  const ib=await transfer({command:12,width:2,bytes:new Uint8Array(47342)});
  const packet=Uint32Array.of(vs,ps,layout,vb,0,0,3,20,0,32,0,0,ib,0,2,-1,texture,1,1,2,75,60,0x0f010605,0x010602);
  const draw=(index,value)=>{
    const bytes=packet.slice();
    if (index!==undefined) bytes[index]=value;
    return transfer({command:30,resource:target,bytes:new Uint8Array(bytes.buffer)});
  };
  assert.equal(await draw(),invalid);
  assert.equal(await transfer({command:10,resource:texture,bytes:new Uint8Array(16)}),0);
  for (const [i,v] of [[3,ib],[12,vb],[13,3],[14,1],[16,0],[16,target],[17,2],[20,91],[21,2],[22,0x1f010605],[23,0x010600]])
    assert.equal(await draw(i,v),invalid);
  assert.equal(await draw(),0);
  const options=draws[0].at(-3);
  assert.equal(options.writeMask,15);
  assert.equal(options.blend.color.srcFactor,"src-alpha");
  assert.equal(options.blend.alpha.srcFactor,"one");
  assert.equal(options.indexed.filter,"linear");
  assert.equal(options.indexed.index.base,-1);
  assert.equal(options.indexed.sampled.height,35);
  assert.deepEqual(options.scissor,{left:1,top:2,right:75,bottom:60});
  const multi=Uint32Array.of(...packet,vb,8,12,0,vb,4,0,0);
  multi[9]|=2<<8;
  const submit=()=>transfer({command:30,resource:target,bytes:new Uint8Array(multi.buffer)});
  assert.equal(await submit(),0);
  assert.deepEqual(draws[1].at(-3).streams.map(s=>[s.offset,s.stride]),[[8,12],[4,0]]);
  const perInstance=Uint32Array.of(...multi,3,7,0,0);
  perInstance[9]|=1<<27;
  const submitInstances=()=>transfer({command:30,resource:target,bytes:new Uint8Array(perInstance.buffer)});
  assert.equal(await submitInstances(),0);
  assert.deepEqual(draws.at(-1).at(-3).instances,{count:3,first:7});
  for (const [index,value] of [[32,0],[34,1],[35,1],[9,1<<28]]) {
    const original=perInstance[index];
    perInstance[index]=value;
    assert.equal(await submitInstances(),invalid);
    perInstance[index]=original;
  }
  for (const [index,v] of [[9,0x320],[24,ib],[25,2],[26,2049],[27,1]]) {
    const before=multi[index];
    multi[index]=v;
    assert.equal(await submit(),invalid);
    multi[index]=before;
  }
  reflection.textureSlots=[9,1];
  reflection.samplerSlots=[6];
  const paired=Uint32Array.of(...multi,9,texture,6,0x3215,1,0,0xffffffff,0);
  paired[16]=0;
  paired[9]|=2<<12;
  const submitPair=()=>transfer({command:30,resource:target,bytes:new Uint8Array(paired.buffer)});
  assert.equal(await submitPair(),0);
  const bindings=draws.at(-1).at(-3);
  assert.deepEqual(bindings.images,[options.indexed.sampled,null]);
  assert.deepEqual(bindings.samplers,[0x3215]);
  for (const [i,value] of [[32,0],[32,0x10009],[36,0x10001],[33,target],[34,1],[35,0x3415],[35,0x3302],[37,vb],[39,1]]) {
    const prior=paired[i];paired[i]=value;
    assert.equal(await submitPair(),invalid);
    paired[i]=prior;
  }
  const volume={format:"bgra8unorm",depth:4,mipLevelCount:3};
  const id=await transfer({command:32,width:2,height:2,volume});
  assert.equal(await transfer({command:33,resource:id,bytes:new Uint8Array(4),width:1,height:1,bytesPerRow:4,
    volume:{format:volume.format,x:0,y:0,z:0,depth:1,mipLevel:2,bytesPerSlice:4}}),0);
  paired[33]=id;
  assert.equal(await submitPair(),invalid); // Still a Texture2D shader.
  reflection.textureDimensions=["3d","2d"];
  // Reject empty, overlong and out-of-bounds views and reserved high bits.
  for (const bits of [0x100,0x30100,0x10300,0x1010000]) {
    paired[32]=bits|9;
    assert.equal(await submitPair(),invalid);
  }
  paired[32]=0x10209;
  assert.equal(await submitPair(),0);
  assert.deepEqual(draws.at(-1).at(-3).mipRanges,[{baseMipLevel:2,mipLevelCount:1}]);
  paired[32]=9;
  paired[33]=texture;
  delete reflection.textureDimensions;
  assert.equal(await transfer({command:4,resource:ib}),0);
  assert.equal(indices[0],options.indexed.index.handle);
  assert.equal(await draw(),invalid);
  assert.equal(draws.length,5);

  // Keep the constant blocks separate from an inline vertex/index tail,
  // including the alignment padding for an odd number of 16-bit indices.
  const stream=Uint32Array.of(...packet,...paired.subarray(32),...new Uint32Array(8+20));
  stream[9]|=2<<12;stream[16]=0;
  stream[3]=60; stream[12]=6;
  stream[10]=stream[11]=16;
  const inline=()=>transfer({command:31,resource:target,bytes:new Uint8Array(stream.buffer)});
  assert.equal(await inline(),0);
  assert.equal(draws.at(-1)[1].byteLength,80);
  assert.deepEqual(draws.at(-1).at(-1).map(v=>v.length),[16,16]);
  assert.deepEqual(draws.at(-1).at(-3).indexed.index,{inline:true,width:2,offset:60,base:-1});
  for (const [i,value] of [[3,0],[3,62],[3,44],[3,65536],[4,4],[5,1],[12,8],[13,2],[14,4]]) {
    const prior=stream[i];stream[i]=value;
    assert.equal(await inline(),invalid);
    stream[i]=prior;
  }
  assert.equal(draws.length,6);
});

test("BC volume fallback preserves original blocks across sliced updates, copies and readbacks",async()=>{
  const uploads=[],decodes=[];
  let serial=0;
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,
    textureFormats:["bgra8unorm","rgba8unorm","bc1-rgba-unorm"],createTexture3D:desc=>desc,
    uploadTexture3D(...args){uploads.push(args);return ++serial;},
    copyTexture3D(){return ++serial;},readTexture3D(){assert.fail("BC data cannot be recovered from RGBA bytes");},
    destroyTexture(){},
  },{windowFixture:true,sampledTextures:true,readbackFixture:true,
    async decodeBlocks(bc,{width,height,bytes,bytesPerRow}) {
      decodes.push([bc,width,height,bytes.length,bytesPerRow]);
      return new Uint8Array(width*height*4).fill(bytes[0]);
    }});
  assert.equal(await transfer({command:1}),0);
  const invalid=0xc000000d,format="bc1-rgba-unorm",volume={format,depth:4,mipLevelCount:4};
  const desc={command:32,width:8,height:8,volume};
  assert.equal(await transfer({...desc,height:7}),invalid);
  const source=await transfer(desc),dest=await transfer(desc);
  const box={x:4,y:0,z:1,depth:2,mipLevel:0,format,bytesPerSlice:20};
  const bytes=Uint8Array.from({length:37},(_,i)=>i+1);
  const req={command:33,resource:source,width:4,height:8,bytesPerRow:9,bytes,volume:box};
  for (const diff of [{x:2},{bytesPerSlice:16}])
    assert.equal(await transfer({...req,volume:{...box,...diff}}),invalid);
  assert.equal(await transfer({...req,height:6}),invalid);
  assert.equal(await transfer(req),0);
  assert.deepEqual(decodes,[[1,4,8,17,9],[1,4,8,17,9]]);
  assert.equal(uploads[0][0].format,"rgba8unorm");
  assert.deepEqual(uploads[0][2],{bytesPerRow:16,bytesPerSlice:128,data:new Uint8Array(256).fill(1).fill(21,128)});
  const copy={command:34,resource:dest,width:source,height:0};
  const encode=x=>new Uint8Array(new Uint32Array([0,4,0,1,4,8,2,0,x,0,0]).buffer);
  assert.equal(await transfer({...copy,bytes:encode(2)}),invalid);
  assert.equal(await transfer({...copy,bytes:encode(0)}),0);
  const read={command:20,resource:dest,length:128,volume:{mipLevel:0}};
  const expected=new Uint8Array(128);
  for (const [i,n] of [0,9,20,29].entries()) expected.set(bytes.subarray(n,n+8),i*16);
  const result=await transfer(read);
  assert.deepEqual(result,expected);
  result.fill(0);
  assert.deepEqual(await transfer(read),expected);
  assert.equal(await transfer({...read,length:127}),invalid);
  const tail={x:0,y:0,z:0,depth:1,mipLevel:3,format,bytesPerSlice:0};
  assert.equal(await transfer({...req,width:1,height:1,volume:tail,bytes:bytes.subarray(0,8)}),0);
  assert.deepEqual(await transfer({command:20,resource:source,length:8,volume:{mipLevel:3}}),bytes.subarray(0,8));
});

test("Volume mip generation requires an opted-in target and an in-bounds SRV range",async()=>{
  const runs=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,
    textureFormats:["bgra8unorm"],volumeTextureFormats:["rgba8unorm"],createTexture3D:desc=>desc,
    uploadTexture3D:()=>1,clearTexture3D:()=>1,destroyTexture(){},
    generateVolumeMips(texture,view){runs.push({texture,view});return runs.length;}
  },{windowFixture:true,sampledTextures:true});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const allocate=flags=>transfer({command:32,width:8,height:4,volume:{
    format:"rgba8unorm",depth:8,mipLevelCount:4,...flags
  }});
  assert.equal(await allocate({autoMips:true}),invalid);
  assert.equal(await allocate({renderTarget:true,autoMips:1}),invalid);
  const target=await allocate({renderTarget:true,autoMips:true});
  const view={baseMipLevel:1,mipLevelCount:3};
  const cmd={command:35,resource:target,volume:view};
  for (const resource of [await allocate({}),await allocate({renderTarget:true})])
    assert.equal(await transfer({...cmd,resource}),invalid);
  for (const args of [undefined,null,{}, {baseMipLevel:-1},{baseMipLevel:2},{baseMipLevel:1.5},
    {mipLevelCount:1},{mipLevelCount:4},{mipLevelCount:NaN},{mipLevelCount:2.5}]) {
    const volume=args && Object.keys(args).length ? {...view,...args} : args;
    assert.equal(await transfer({...cmd,volume}),invalid);
  }
  assert.equal(await transfer({...cmd,bytes:new Uint8Array(4)}),invalid);
  assert.equal(runs.length,0);
  assert.equal(await transfer(cmd),0);
  assert.deepEqual(runs[0].view,view);
  assert.equal(await transfer({command:4,resource:target}),0);
  assert.equal(await transfer(cmd),0xc0000008);
});

test("D3D11 volume targets validate each view and clip against its mip before drawing",async()=>{
  const clears=[],draws=[];
  const device={backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,textureClears:true,
    textureFormats:["bgra8unorm"],volumeTextureFormats:["rgba8unorm","bc1-rgba-unorm","a8unorm"],
    createTexture2D:desc=>desc,createTexture3D:desc=>desc,uploadTexture3D:()=>1,
    createGeometryBuffer:bytes=>({bytes}),destroyTexture(){},
    clearTexture3D(...args){clears.push(args);return clears.length;},
    drawGeometry(...args){draws.push(args);return clears.length+draws.length;}
  };
  const transfer=bindDxgiTestDevice(device,{windowFixture:true,sampledTextures:true,
    shaderService:{create:({kind})=>({kind})}});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const create=volume=>transfer({command:32,width:8,height:4,volume});
  const desc={format:"rgba8unorm",depth:8,mipLevelCount:4};
  const sampled=await create(desc),target=await create({...desc,renderTarget:true});
  for (const change of [{format:"a8unorm"},{format:"bc1-rgba-unorm"},{renderTarget:1},{format:"r8unorm"}])
    assert.equal(await create({...desc,renderTarget:true,...change}),invalid);
  const view={mipLevel:1,firstSlice:1,sliceCount:3};
  const clear={command:10,resource:target,volume:view,bytes:new Uint8Array(16)};
  for (const volume of [undefined,null,{}, {...view,mipLevel:2},{...view,firstSlice:-1},
    {...view,firstSlice:2},{...view,sliceCount:0},{...view,mipLevel:33}])
    assert.equal(await transfer({...clear,volume}),invalid);
  assert.equal(await transfer({...clear,resource:sampled}),invalid);
  assert.equal(await transfer(clear),0);
  assert.equal(clears.length,1);
  assert.deepEqual(clears[0][2],view);
  const shader=(command,width)=>transfer({command,width,height:1,bytes:new Uint8Array(64)});
  const vs=await shader(13,1),ps=await shader(13,2),layout=await shader(14,2);
  const vb=await transfer({command:12,width:1,bytes:new Uint8Array(48)});
  const packet=Uint32Array.of(vs,ps,layout,vb,0,0,3,16,0,32|(1<<22),0,0,0,0,4,2,0x0f000000,0,0,0);
  const draw={command:29,resource:target,volume:view,bytes:new Uint8Array(packet.buffer)};
  assert.equal(await transfer(draw),0);
  assert.deepEqual(draws[0].at(-3).volumeTarget,view);
  packet[14]=5;
  assert.equal(await transfer(draw),invalid);
  packet[14]=4;
  packet[15]=3;
  assert.equal(await transfer(draw),invalid);
  assert.equal(draws.length,1);
  assert.equal(await transfer({command:4,resource:target}),0);
  assert.equal(await transfer(clear),0xc0000008);
});

test("D3D11 volume uploads validate the mip box, byte span and channel mapping",async()=>{
  const uploads=[],destroyed=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,
    textureFormats:["bgra8unorm","rgba8unorm"],createTexture3D:desc=>desc,
    uploadTexture3D(texture,box,source){uploads.push({texture,box,source});return uploads.length;},
    destroyTexture(texture){destroyed.push(texture);},
  },{windowFixture:true,sampledTextures:true});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  for (const format of ["a8unorm","r8unorm"]) {
    const volume={format,depth:16,mipLevelCount:5},desc={command:32,width:4,height:4,volume};
    for (const change of [{mipLevelCount:6},{depth:0},{depth:2049},{format:"bc1-rgba-unorm"}])
      assert.equal(await transfer({...desc,volume:{...volume,...change}}),invalid);
    const resource=await transfer(desc);
    const box={x:1,y:0,z:6,depth:2,format,mipLevel:1,bytesPerSlice:5};
    const req={command:33,resource,width:1,height:2,volume:box,bytesPerRow:2,
      bytes:Uint8Array.of(1,0,2,0,0,3,0,4)};
    for (const diff of [{z:7},{mipLevel:2},{bytesPerSlice:2},{x:2},{format:"rgba8unorm"}])
      assert.equal(await transfer({...req,volume:{...box,...diff}}),invalid);
    assert.equal(await transfer({...req,bytes:req.bytes.slice(1)}),invalid);
    assert.equal(await transfer({...req,command:3}),invalid);
    assert.equal(await transfer(req),0);
    const {texture,source}=uploads.at(-1);
    assert.deepEqual(texture,{format:"rgba8unorm",width:4,height:4,depth:16,mipLevelCount:5});
    assert.deepEqual(source,{data:Uint8Array.from([1,2,3,4].flatMap(a=>
      format==="a8unorm" ? [0,0,0,a] : [a,0,0,255])),bytesPerRow:4,bytesPerSlice:8});
    assert.equal(await transfer({command:4,resource}),0);
    assert.equal(destroyed.at(-1),texture);
  }
  assert.equal(uploads.length,2);
  assert.equal(await transfer({command:6}),0);
});

test("Volume copies check both mip extents and compact one-channel staging reads",async()=>{
  let serial=0,reads=0;
  const calls=[];
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,
    textureFormats:["bgra8unorm","rgba8unorm"],createTexture3D:desc=>desc,
    uploadTexture3D(){return ++serial;},
    copyTexture3D(...args){calls.push(args);return ++serial;},
    async readTexture3D(texture,region) {
      reads++;
      assert.deepEqual(region,{mipLevel:1,x:0,y:0,z:0,width:1,height:1,depth:3});
      return Uint8Array.of(7,0,0,10,8,0,0,11,9,0,0,12);
    },
    destroyTexture(){},
  },{windowFixture:true,sampledTextures:true,readbackFixture:true});
  const invalid=0xc000000d;
  assert.equal(await transfer({command:1}),0);
  const allocate=format=>transfer({command:32,width:2,height:2,volume:{format,depth:6,mipLevelCount:3}});
  const source=await allocate("a8unorm"),dest=await allocate("a8unorm"),red=await allocate("r8unorm");
  const request={command:34,resource:dest,width:source,height:0};
  const words=[0,1,1,2,1,1,2,1,0,0,1];
  const encode=a=>new Uint8Array(new Uint32Array(a).buffer);
  const bytes=encode(words);
  for (const [i,v] of [[0,3],[3,5],[4,0],[6,3],[7,4],[8,1],[10,2]]) {
    const invalidWords=[...words];
    invalidWords[i]=v;
    assert.equal(await transfer({...request,bytes:encode(invalidWords)}),invalid);
  }
  assert.equal(await transfer({...request,bytes:bytes.slice(0,40)}),invalid);
  assert.equal(await transfer({...request,resource:red,bytes}),invalid);
  assert.equal(await transfer({...request,resource:source,bytes:encode(words.slice(0,7).concat([0,0,0,0]))}),invalid);
  assert.equal(await transfer({...request,bytes}),0);
  assert.equal(calls.length,1);
  assert.deepEqual(calls[0].slice(2),[
    {mipLevel:0,x:1,y:1,z:2,width:1,height:1,depth:2},
    {mipLevel:1,x:0,y:0,z:1,width:1,height:1,depth:2}]);
  const read={command:20,resource:dest,length:3,volume:{mipLevel:1}};
  assert.equal(await transfer({...read,length:4}),invalid);
  assert.equal(await transfer({...read,volume:{mipLevel:3}}),invalid);
  assert.equal(await transfer({...read,volume:undefined}),invalid);
  assert.deepEqual(await transfer(read),Uint8Array.of(10,11,12));
  assert.deepEqual(await transfer({...read,resource:red}),Uint8Array.of(7,8,9));
  assert.equal(reads,2);
  for (const resource of [source,dest,red]) assert.equal(await transfer({command:4,resource}),0);
  assert.equal(await transfer({command:6}),0);
});

test("D3D11 forwards native R8 and swizzled A8 volume bytes without conversion",async()=>{
  const pixels=Uint8Array.of(1,2,3,4);
  const transfer=bindDxgiTestDevice({
    backend:"webgpu",device:1,lost:new Promise(()=>{}),textureSnapshots:true,
    textureFormats:["bgra8unorm","rgba8unorm"],volumeTextureFormats:["a8unorm","r8unorm"],
    createTexture3D:desc=>desc,
    uploadTexture3D(texture,box,source){
      assert.ok(["a8unorm","r8unorm"].includes(texture.format));
      assert.equal(source.data,pixels);
      assert.equal(source.bytesPerRow,1);
      assert.equal(source.bytesPerSlice,2);
      return 1;
    },
    readTexture3D:()=>pixels,destroyTexture(){},
  },{windowFixture:true,sampledTextures:true,readbackFixture:true});
  assert.equal(await transfer({command:1}),0);
  for (const format of ["a8unorm","r8unorm"]) {
    const volume={format,depth:2,mipLevelCount:1};
    const resource=await transfer({command:32,width:1,height:2,volume});
    assert.equal(await transfer({command:33,resource,width:1,height:2,bytesPerRow:1,bytes:pixels,
      volume:{x:0,y:0,z:0,depth:2,format,mipLevel:0,bytesPerSlice:2}}),0);
    assert.equal(await transfer({command:20,resource,length:4,volume:{mipLevel:0}}),pixels);
  }
});
