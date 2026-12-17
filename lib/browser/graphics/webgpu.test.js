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
