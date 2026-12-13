// SPDX-License-Identifier: MIT
import {createShaderService} from './dxbc.js';
import {createGraphicsDevice} from './contract.js';
import {createWebGpuBackend} from './webgpu.js';
import {bindDxgiTestDevice} from './dxgi-test-device.js';
import {createDxgiSnapshotRegistry} from './dxgi-snapshot-registry.js';

// One explicit browser device per root process. All guest references go
// through the same generation-checked resource table and ordered queue.
export async function createD3D11Runtime(base) {
  let gpu;
  const backend=await createWebGpuBackend({renderTargetClear:true,fixtureTriangle:true,
    browserDevice:device=>{gpu=device;}});
  const shaderService=createShaderService(gpu,new URL('d3d11/dxbc-worker.js',base));
  const graphics=createGraphicsDevice(backend);
  const device={
    ...graphics,device:graphics.deviceId,lost:backend.lost,
    textureClears:true,textureSnapshots:true,immutableVertexBuffers:true,
    async drawFixtureTriangles(target,buffer,offset,first,count,vs,ps,layout) {
      const pipeline=await shaderService.pipeline(vs,ps,layout);
      return graphics.drawFixtureTriangles(target,buffer,offset,first,count,pipeline);
    },
    async snapshotTexture2D(...args) {
      return {...await graphics.snapshotTexture2D(...args),device:graphics.deviceId};
    },
  };
  const snapshots=createDxgiSnapshotRegistry(device);
  const transfer=bindDxgiTestDevice(device,{snapshots,shaderService,didCreateVertexBuffer(){},readbackFixture:true,windowFixture:true});
  return {transfer,snapshots,dispose(){shaderService.dispose();graphics.dispose();}};
}
