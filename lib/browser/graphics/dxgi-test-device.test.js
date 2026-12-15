import {test} from "node:test";
import assert from "node:assert/strict";
import {bindDxgiTestDevice} from "./dxgi-test-device.js";

test("RGBA8 render targets present to their HWND without opening the staging path",async()=>{
  let closed=0,published=0;
  const device={
    backend:"webgpu",device:42,textureSnapshots:true,textureClears:true,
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
