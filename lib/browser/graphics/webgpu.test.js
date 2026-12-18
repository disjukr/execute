import {test} from "node:test";
import assert from "node:assert/strict";
import {createWebGpuBackend} from "./webgpu.js";
import {createGraphicsDevice} from "./contract.js";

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
