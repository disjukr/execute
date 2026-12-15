// SPDX-License-Identifier: MIT
import {createPaintRenderer,decodePaint} from './d2d-renderer.js';
import {createShaderService} from './dxbc.js';
import {createGraphicsDevice} from './contract.js';
import {createWebGpuBackend} from './webgpu.js';
import {bindDxgiTestDevice} from './dxgi-test-device.js';
import {createDxgiSnapshotRegistry} from './dxgi-snapshot-registry.js';

// One explicit browser device per root process. All guest references go
// through the same generation-checked resource table and ordered queue.
export async function createD3D11Runtime(base) {
  let gpu,paint;
  const backend=await createWebGpuBackend({renderTargetClear:true,fixtureTriangle:true,
    browserDevice:device=>{gpu=device;},
    paint2D(target,bytes,bitmap,source) {
      const packet=decodePaint(bytes,bitmap,source);
      if (!packet) throw Object.assign(Error('Invalid 2D paint'),{code:'invalid-input'});
      paint??=createPaintRenderer(gpu);
      paint(target,packet);
    },
  });
  const shaderService=createShaderService(gpu,new URL('d3d11/dxbc-worker.js',base));
  const graphics=createGraphicsDevice(backend);
  const device={
    ...graphics,device:graphics.deviceId,lost:backend.lost,waitForSubmissions:()=>backend.waitForIdle(),
    textureClears:true,textureSnapshots:true,immutableVertexBuffers:true,
    async drawFixtureTriangles(target,buffer,offset,first,count,vs,ps,layout) {
      const pipeline=await shaderService.pipeline(vs,ps,layout);
      return graphics.drawFixtureTriangles(target,buffer,offset,first,count,pipeline);
    },
    async snapshotTexture2D(...args) {
      return {...await graphics.snapshotTexture2D(...args),device:graphics.deviceId};
    },
  };
  const snapshots=createDxgiSnapshotRegistry({
    ...device,
    async snapshotTexture2D(handle,serial,alphaMode) {
      // Snapshot the render target before the guest can write again. Retain
      // a transferable bitmap for Canvas-only subtrees and device loss.
      const snapshot=await device.snapshotTexture2D(handle,serial,alphaMode);
      try {
        const source=graphics.freezeCompositionTexture(handle);
        return {...snapshot,source:{...source,opaque:alphaMode==='opaque'}};
      } catch (error) {
        snapshot.bitmap.close();
        throw error;
      }
    },
  });
  const transfer=bindDxgiTestDevice(device,{snapshots,shaderService,didCreateVertexBuffer(){},readbackFixture:true,windowFixture:true});
  return {gpu,transfer,snapshots,dispose(){shaderService.dispose();graphics.dispose();}};
}
