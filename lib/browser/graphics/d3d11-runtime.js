// SPDX-License-Identifier: MIT
import {createGraphicsDevice} from './contract.js';
import {createWebGpuBackend} from './webgpu.js';
import {bindDxgiTestDevice} from './dxgi-test-device.js';
import {createDxgiSnapshotRegistry} from './dxgi-snapshot-registry.js';

// One explicit browser device per root process. All guest references go
// through the same generation-checked resource table and ordered queue.
export async function createD3D11Runtime() {
  const backend=await createWebGpuBackend({renderTargetClear:true});
  const graphics=createGraphicsDevice(backend);
  const device={
    ...graphics,device:graphics.deviceId,lost:backend.lost,
    textureClears:true,textureSnapshots:true,
    async snapshotTexture2D(...args) {
      return {...await graphics.snapshotTexture2D(...args),device:graphics.deviceId};
    },
  };
  const snapshots=createDxgiSnapshotRegistry(device);
  const transfer=bindDxgiTestDevice(device,{snapshots,readbackFixture:true,windowFixture:true});
  return {transfer,snapshots,dispose:()=>graphics.dispose()};
}
