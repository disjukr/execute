import {test} from "node:test";
import assert from "node:assert/strict";
import {createWebGpuBackend} from "./webgpu.js";
import {createGraphicsDevice} from "./contract.js";

test("D3D11 snapshots transfer in queue order without a per-frame host fence",async()=>{
  const usage=globalThis.GPUTextureUsage,canvas=globalThis.OffscreenCanvas;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  const seen=[],copy={},src={width:64,height:32,format:"bgra8unorm",gpuTexture:{}};
  const context={configure(){},getCurrentTexture(){return copy;}};
  globalThis.OffscreenCanvas=class {
    getContext(){return context;}
    transferToImageBitmap(){seen.push("transfer");return {width:64,height:32};}
  };
  try {
    const device={features:new Set(),limits:{},addEventListener(){},lost:new Promise(()=>{}),
      createCommandEncoder(){return {
        copyTextureToTexture(a,b,extent){
          assert.equal(a.texture,src.gpuTexture);
          assert.equal(b.texture,copy);
          assert.deepEqual(extent,[64,32,1]);
          seen.push("copy");
        },finish(){return {};},
      };},
      queue:{submit(){seen.push("submit");},async onSubmittedWorkDone(){seen.push("fence");}},
    };
    const gpu={requestAdapter:async()=>({requestDevice:async()=>device})};
    for (const browserDevice of [()=>{},undefined]) {
      const renderer=await createWebGpuBackend({browserDevice,gpu});
      assert.equal((await renderer.snapshotTexture2D(src)).width,64);
      assert.deepEqual(seen.splice(0),["copy","submit","transfer",...(browserDevice ? [] : ["fence"])]);
    }
  } finally {
    if (usage===undefined) delete globalThis.GPUTextureUsage; else globalThis.GPUTextureUsage=usage;
    if (canvas===undefined) delete globalThis.OffscreenCanvas; else globalThis.OffscreenCanvas=canvas;
  }
});

test("D3D11 requests adapter texture limits up to feature level 11.0",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    const limits={maxTextureDimension2D:16384,maxTextureArrayLayers:1024};
    const adapter={
      features:new Set(),limits:{...limits,maxTextureDimension2D:32768},
      async requestDevice(descriptor){
        assert.deepEqual(descriptor.requiredLimits,limits);
        return {features:new Set(),queue:{},limits,lost:new Promise(()=>{}),
          addEventListener(){},destroy(){},createTexture(desc){return desc;}};
      },
    };
    const backend=await createWebGpuBackend({gpu:{requestAdapter:async()=>adapter},browserDevice(){}});
    const device=createGraphicsDevice(backend);
    assert.equal(device.maxTextureDimension2D,16384);
    assert.equal(device.maxTextureArrayLayers,1024);
    for(const desc of [{width:8192,height:2160,mipLevelCount:2},{width:1,height:1,arrayLayerCount:1024}])
      device.createTexture2D({format:"bgra8unorm",...desc});
    for(const desc of [{width:16385,height:1},{width:2,height:1,arrayLayerCount:1025}])
      assert.throws(()=>device.createTexture2D({format:"bgra8unorm",...desc}),{code:"invalid-input"});
  } finally { globalThis.GPUTextureUsage=before; }
});

test("WebGPU uses BC block pitches and physical mip extents for sampled textures",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    for (const supported of [true,false]) {
      const writes=[],allocations=[];
      const feature="texture-compression-bc",format="bc1-rgba-unorm";
      const adapter={
        features:new Set(supported ? [feature] : []),
        async requestDevice(desc) {
          assert.deepEqual(desc?.requiredFeatures,supported ? [feature] : undefined);
          return {
            features:new Set(desc?.requiredFeatures),
            queue:{writeTexture(...args) {writes.push(args);}},
            limits:{maxTextureDimension2D:2048},
            lost:new Promise(()=>{}),addEventListener(){},destroy(){},
            createTexture(desc) {allocations.push(desc);return desc;},
          };
        },
      };
      const gpu={requestAdapter:async()=>adapter};
      const backend=await createWebGpuBackend({gpu,browserDevice(){},compressedTextures:true});
      const device=createGraphicsDevice(backend);
      assert.equal(device.textureFormats.includes(format),supported);
      assert.equal(device.volumeTextureFormats.includes(format),false);
      assert.equal(device.renderTargetFormats.includes(format),false);
      if (supported) {
        const tex=device.createTexture2D({width:12,height:8,format,mipLevelCount:4,arrayLayerCount:2});
        assert.deepEqual(allocations,[{size:[12,8,2],format,mipLevelCount:4,usage:7}]);
        const src=Uint8Array.from({length:49},(_,i)=>i);
        device.uploadTexture2D(tex,{x:0,y:0,width:12,height:8},{data:src,bytesPerRow:25});
        assert.deepEqual(writes[0].slice(1),[
          Uint8Array.from([...src.subarray(0,24),...src.subarray(25)]),{bytesPerRow:24},[12,8,1],
        ]);
        const small={x:4,y:0,width:2,height:4,mipLevel:1,arrayLayer:1};
        device.uploadTexture2D(tex,small,{data:src,bytesPerRow:8});
        assert.deepEqual(writes[1],[{texture:allocations[0],origin:[4,0,1],mipLevel:1},
          src.subarray(0,8),{},[4,4,1]]);
        device.uploadTexture2D(tex,{x:0,y:0,width:1,height:1,mipLevel:3},{data:src,bytesPerRow:8});
        assert.deepEqual(writes[2].slice(1),[src.subarray(0,8),{},[4,4,1]]);
      }
      device.dispose();
    }
  } finally {
    if (before===undefined) delete globalThis.GPUTextureUsage;
    else globalThis.GPUTextureUsage=before;
  }
});

test("Sliced BC handles physical mip blocks, independent pitches and packed readback",async()=>{
  const {GPUTextureUsage,GPUBufferUsage,GPUMapMode}=globalThis;
  Object.assign(globalThis,{GPUTextureUsage:{COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4},
    GPUBufferUsage:{COPY_DST:2,MAP_READ:1},GPUMapMode:{READ:1}});
  try {
    const writes=[],reads=[],copies=[];
    const features=new Set(["texture-compression-bc","texture-compression-bc-sliced-3d"]);
    const gpu={requestAdapter:async()=>({features,async requestDevice({requiredFeatures}) {
      assert.deepEqual(requiredFeatures,[...features]);
      return {
        features,limits:{maxTextureDimension2D:2048,maxTextureDimension3D:128,maxBufferSize:4096},
        queue:{writeTexture(...args){writes.push(args);},submit(){}},lost:new Promise(()=>{}),
        addEventListener(){},destroy(){},createTexture(desc){return {...desc,destroy(){}};},
        createCommandEncoder(){return {
          copyTextureToTexture(...args){copies.push(args);},
          copyTextureToBuffer(...args){reads.push(args);},finish(){},
        };},
        createBuffer({size}) {
          const bytes=Uint8Array.from({length:size},(_,i)=>1+(i>>8));
          return {async mapAsync(){},getMappedRange:()=>bytes.buffer,destroy(){}};
        },
      };
    }})};
    const device=createGraphicsDevice(await createWebGpuBackend({gpu,compressedTextures:true}));
    for (const bc of [1,2,3]) {
      const format="bc"+bc+"-rgba-unorm",block=bc===1 ? 8 : 16;
      const desc={format,width:12,height:8,depth:5,mipLevelCount:4};
      const src=device.createTexture3D(desc),dst=device.createTexture3D(desc);
      assert.throws(()=>device.createTexture3D({...desc,width:6}));
      const first={x:0,y:0,z:1,width:4,height:8,depth:2};
      const input={data:Uint8Array.from({length:4*block+5},(_,i)=>i),bytesPerRow:block+1,bytesPerSlice:2*block+4};
      device.uploadTexture3D(src,first,input);
      const packed=new Uint8Array(4*block);
      for (const [i,p] of [0,block+1,2*block+4,3*block+5].entries()) packed.set(input.data.subarray(p,p+block),block*i);
      assert.deepEqual(writes.at(-1).slice(1),[packed,{bytesPerRow:block,rowsPerImage:2},[4,8,2]]);
      const tail={mipLevel:1,x:4,y:0,z:0,width:2,height:4,depth:2};
      device.uploadTexture3D(src,tail,{data:packed,bytesPerRow:block,bytesPerSlice:block});
      assert.deepEqual(writes.at(-1).slice(2),[{bytesPerRow:block,rowsPerImage:1},[4,4,2]]);
      assert.throws(()=>device.uploadTexture3D(src,{...tail,x:0},input));
      assert.throws(()=>device.copyTexture3D(src,dst,tail,{...tail,x:1}));
      device.copyTexture3D(src,dst,tail,tail);
      assert.deepEqual(copies.at(-1)[2],[4,4,2]);
      const bytes=await device.readTexture3D(dst,tail);
      assert.deepEqual(bytes,new Uint8Array(2*block).fill(1).fill(2,block));
      assert.deepEqual(reads.at(-1)[2],[4,4,2]);
      assert.equal(reads.at(-1)[1].rowsPerImage,1);
    }
    device.dispose();
  } finally {
    for (const [key,value] of Object.entries({GPUTextureUsage,GPUBufferUsage,GPUMapMode})) {
      if (value===undefined) delete globalThis[key];
      else globalThis[key]=value;
    }
  }
});

test("WebGPU uses one pass per view slice and a single submission for a volume clear",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    const allocations=[],submissions=[],views=[],passes=[];
    const gpu={requestAdapter:async()=>({requestDevice:async()=>({
      limits:{maxTextureDimension2D:2048,maxTextureDimension3D:128},
      queue:{submit(commands){submissions.push(commands);}},lost:new Promise(()=>{}),
      addEventListener(){},destroy(){},
      createTexture(desc) {
        allocations.push(desc);
        return {createView(d){views.push(d);return d;},destroy(){}};
      },
      createCommandEncoder(){return {
        beginRenderPass({colorAttachments}){return {end(){passes.push(...colorAttachments);}};},
        finish(){return "clear";}
      };}
    })})};
    const device=createGraphicsDevice(await createWebGpuBackend({gpu,renderTargetClear:true}));
    const desc={width:4,height:2,depth:8,mipLevelCount:3,format:"rgba16float",renderTarget:true};
    const texture=device.createTexture3D(desc);
    const sampled=device.createTexture3D({...desc,renderTarget:false});
    assert.deepEqual(allocations.map(a=>a.usage),[23,7]);
    const view={mipLevel:1,firstSlice:1,sliceCount:3},color=[2,-1,0.5,1];
    for (const change of [{firstSlice:0.5},{firstSlice:-1},{sliceCount:4},{sliceCount:0},
        {mipLevel:-1},{mipLevel:2},{mipLevel:3},{mipLevel:32},{mipLevel:0,sliceCount:Infinity}])
      assert.throws(()=>device.clearTexture3D(texture,color,{...view,...change}));
    assert.throws(()=>device.clearTexture3D(sampled,color,view));
    assert.throws(()=>device.clearTexture2D(texture,color));
    assert.throws(()=>device.clearTexture3D(texture,[NaN,1,1,1],view));
    assert.throws(()=>device.createTexture3D({...desc,format:"rgba8unorm-srgb"}));
    assert.deepEqual(passes,[]);
    assert.equal(device.clearTexture3D(texture,color,view),1);
    assert.deepEqual(views,[{dimension:"3d",baseMipLevel:1,mipLevelCount:1}]);
    assert.deepEqual(passes,[1,2,3].map(depthSlice=>({
      view:views[0],depthSlice,loadOp:"clear",storeOp:"store",clearValue:color
    })));
    assert.deepEqual(submissions,[["clear"]]);
    device.destroyTexture(texture);
    device.destroyTexture(sampled);
    device.dispose();
  } finally {globalThis.GPUTextureUsage=before;}
});

test("WebGPU volume mips use pitched slices and reject 2D views of 3D resources",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    let destroyed=0;
    const writes=[],allocations=[];
    const gpu={requestAdapter:async()=>({requestDevice:async()=>({
      limits:{maxTextureDimension2D:2048,maxTextureDimension3D:128},
      queue:{writeTexture(...args){writes.push(args);}},lost:new Promise(()=>{}),
      addEventListener(){},destroy(){},
      createTexture(desc){allocations.push(desc);return {destroy(){++destroyed;}};},
    })})};
    const device=createGraphicsDevice(await createWebGpuBackend({gpu}));
    const desc={width:4,height:4,depth:16,mipLevelCount:5,format:"rgba8unorm"};
    const texture=device.createTexture3D(desc);
    assert.deepEqual(allocations,[{dimension:"3d",size:[4,4,16],format:desc.format,mipLevelCount:5,usage:7}]);
    for (const invalid of [{depth:0},{depth:129},{mipLevelCount:6},{arrayLayerCount:1},{renderTarget:true}])
      assert.throws(()=>device.createTexture3D({...desc,...invalid}));
    const data=Uint8Array.from({length:64},(_,i)=>i);
    const box={x:0,y:0,z:6,width:2,height:2,depth:2,mipLevel:1};
    const input={data,bytesPerRow:12,bytesPerSlice:36};
    device.uploadTexture3D(texture,box,input);
    assert.deepEqual(writes[0][0].origin,[0,0,6]);
    assert.equal(writes[0][0].mipLevel,1);
    assert.deepEqual(writes[0].slice(1),[data.subarray(0,56),{bytesPerRow:12,rowsPerImage:3},[2,2,2]]);
    device.uploadTexture3D(texture,box,{...input,bytesPerSlice:23});
    assert.deepEqual(writes[1].slice(1),[
      Uint8Array.from([0,12,23,35].flatMap(i=>[...data.slice(i,i+8)])),
      {bytesPerRow:8,rowsPerImage:2},[2,2,2]]);
    device.uploadTexture3D(texture,{x:0,y:0,z:0,width:1,height:1,depth:1,mipLevel:4},
      {data,bytesPerRow:4,bytesPerSlice:0});
    assert.deepEqual(writes[2].slice(1),[data.slice(0,4),{},[1,1,1]]);
    assert.throws(()=>device.uploadTexture3D(texture,{...box,z:7},input));
    assert.throws(()=>device.uploadTexture3D(texture,box,{...input,bytesPerSlice:19}));
    assert.throws(()=>device.uploadTexture3D(texture,box,{...input,data:data.slice(0,55)}));
    assert.throws(()=>device.uploadTexture2D(texture,box,input));
    device.destroyTexture(texture);
    assert.throws(()=>device.uploadTexture3D(texture,box,input));
    assert.equal(destroyed,1);
    assert.equal(writes.length,3);
    device.dispose();
  } finally {
    if (before===undefined) delete globalThis.GPUTextureUsage;
    else globalThis.GPUTextureUsage=before;
  }
});

test("Native video planes and sRGB textures preserve their formats and stay sample-only",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    const allocations=[],writes=[];
    const gpu={requestAdapter:async()=>({requestDevice:async()=>({
      limits:{maxTextureDimension2D:2048,maxTextureDimension3D:2048},
      queue:{writeTexture(...args){writes.push(args);}},lost:new Promise(()=>{}),
      addEventListener(){},destroy(){},
      createTexture(desc){allocations.push(desc);return {destroy(){}};},
    })})};
    const device=createGraphicsDevice(await createWebGpuBackend({gpu,browserDevice(){},renderTargetClear:true}));
    for (const [format,channels] of [["r8unorm",1],["rg8unorm",2]]) {
      const desc={format,width:4,height:2};
      const texture=device.createTexture2D(desc);
      assert.equal(allocations.at(-1).format,format);
      assert.throws(()=>device.createTexture2D({...desc,renderTarget:true}));
      const data=Uint8Array.from({length:8*channels},(_,i)=>i);
      const rect={x:0,y:0,width:4,height:2};
      device.uploadTexture2D(texture,rect,{data,bytesPerRow:4*channels});
      assert.deepEqual(writes.at(-1).slice(1),[data,{bytesPerRow:4*channels},[4,2,1]]);
      assert.throws(()=>device.uploadTexture2D(texture,rect,{data:data.subarray(1),bytesPerRow:4*channels}));
      device.destroyTexture(texture);
    }
    for (const format of ["rgba8unorm-srgb","bgra8unorm-srgb"]) {
      const d={format,width:1,height:1},box={x:0,y:0,width:1,height:1};
      const data=Uint8Array.of(128,64,32,128);
      assert.equal(device.renderTargetFormats.includes(format),false);
      assert.throws(()=>device.createTexture2D({...d,renderTarget:true}));
      const texture=device.createTexture2D(d);
      const volume=device.createTexture3D({...d,depth:1});
      device.uploadTexture2D(texture,box,{data,bytesPerRow:4});
      device.uploadTexture3D(volume,{...box,z:0,depth:1,mipLevel:0},{data,bytesPerRow:4,bytesPerSlice:4});
      assert.deepEqual(allocations.slice(-2).map(t=>t.format),[format,format]);
      assert.deepEqual(writes.slice(-2).map(w=>[...w[1]]),[[128,64,32,128],[128,64,32,128]]);
      device.destroyTexture(texture);
      device.destroyTexture(volume);
    }
  } finally {
    if (before===undefined) delete globalThis.GPUTextureUsage;
    else globalThis.GPUTextureUsage=before;
  }
});

test("RG8 and half-float volumes preserve native texels across padded rows and honor the staging limit",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    const formats=[],writes=[];
    const gpu={requestAdapter:async()=>({requestDevice:async()=>({
      limits:{maxTextureDimension2D:2048,maxTextureDimension3D:2048},
      queue:{writeTexture(...args){writes.push(args);}},lost:new Promise(()=>{}),
      addEventListener(){},destroy(){},
      createTexture(desc){formats.push(desc.format);return {destroy(){}};},
    })})};
    const device=createGraphicsDevice(await createWebGpuBackend({gpu}));
    for (const [format,size] of [["rg8unorm",2],["r16float",2],["rg16float",4],["rgba16float",8]]) {
      const desc={width:2,height:2,depth:2,format};
      const box={x:0,y:0,z:0,width:2,height:2,depth:2,mipLevel:0};
      const texture=device.createTexture3D(desc);
      assert.equal(formats.at(-1),format);
      assert.throws(()=>device.createTexture2D({format,width:2,height:2}));
      const pitch=2*size+1,data=Uint8Array.from({length:4*pitch-1},(_,i)=>i);
      const input={data,bytesPerRow:pitch,bytesPerSlice:2*pitch};
      assert.throws(()=>device.uploadTexture3D(texture,box,{...input,data:data.subarray(1)}));
      assert.throws(()=>device.uploadTexture3D(texture,box,{...input,bytesPerRow:2*size-1}));
      device.uploadTexture3D(texture,box,input);
      const packed=data.filter((_,i)=>i%pitch!==pitch-1);
      assert.deepEqual(writes.at(-1).slice(1),[packed,{bytesPerRow:2*size,rowsPerImage:2},[2,2,2]]);
      device.destroyTexture(texture);
    }
    assert.throws(()=>device.createTexture3D({format:"rgba16float",width:256,height:256,depth:129}));
    assert.throws(()=>device.createTexture3D({format:"rgba32float",width:1,height:1,depth:1}));
    const edge=device.createTexture3D({format:"rgba16float",width:256,height:256,depth:128});
    device.destroyTexture(edge);
    device.dispose();
  } finally {
    if (before===undefined) delete globalThis.GPUTextureUsage;
    else globalThis.GPUTextureUsage=before;
  }
});

test("WebGPU keeps single-channel volumes compact when the view can represent their channels",async()=>{
  const before=globalThis.GPUTextureUsage;
  globalThis.GPUTextureUsage={COPY_SRC:1,COPY_DST:2,TEXTURE_BINDING:4,RENDER_ATTACHMENT:16};
  try {
    for (const swizzle of [false,true]) {
      const feature="texture-component-swizzle",writes=[],allocations=[];
      const adapter={
        features:new Set(swizzle ? [feature] : []),
        async requestDevice(desc) {
          assert.deepEqual(desc?.requiredFeatures,swizzle ? [feature] : undefined);
          return {
            features:new Set(desc?.requiredFeatures),queue:{writeTexture(...args){writes.push(args);}},
            limits:{maxTextureDimension2D:2048,maxTextureDimension3D:128},
            lost:new Promise(()=>{}),addEventListener(){},destroy(){},
            createTexture(desc){allocations.push(desc);return {destroy(){}};},
          };
        },
      };
      const gpu={requestAdapter:async()=>adapter};
      const device=createGraphicsDevice(await createWebGpuBackend({gpu,fixtureTriangle:true}));
      const box={x:0,y:0,z:0,width:2,height:2,depth:2};
      for (const format of ["r8unorm","a8unorm"]) {
        const create=()=>device.createTexture3D({width:2,height:2,depth:2,format});
        assert.equal(device.textureFormats.includes(format),false);
        if (format==="a8unorm" && !swizzle) {
          assert.throws(create);
          continue;
        }
        const texture=create();
        assert.equal(allocations.at(-1).format,"r8unorm");
        const data=Uint8Array.of(1,2,0,3,4,5,6,0,7,8);
        const input={data,bytesPerRow:3,bytesPerSlice:5};
        device.uploadTexture3D(texture,box,input);
        assert.deepEqual(writes.at(-1).slice(1),[
          Uint8Array.of(1,2,3,4,5,6,7,8),{bytesPerRow:2,rowsPerImage:2},[2,2,2]]);
        assert.throws(()=>device.uploadTexture3D(texture,box,{...input,data:data.subarray(1)}));
        device.destroyTexture(texture);
      }
      device.dispose();
    }
  } finally {
    if (before===undefined) delete globalThis.GPUTextureUsage;
    else globalThis.GPUTextureUsage=before;
  }
});
