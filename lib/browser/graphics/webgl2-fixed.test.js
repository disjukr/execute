import assert from "node:assert/strict";
import test from "node:test";
import {dxtLevels,fixedGeometry,fixedPixels,nativeDxt} from "./webgl2-fixed.js";

const invalid={name:"GraphicsError",code:"invalid-input"};
test("D3D9 DXT mip chains use whole blocks right down to 1x1",()=>{
  const dxt1=0x31545844, ext={extension:{}};
  for (let i=0;i<5;i++) {
    const stride=i===0 ? 8 : 16;
    const chain=dxtLevels(dxt1+(i<<24),8,4,new Uint8Array(5*stride));
    assert.deepEqual(chain.map(m=>[m.width,m.height,m.bytes.byteOffset,m.bytes.length]),
      [[8,4,0,2*stride],[4,2,2*stride,stride],[2,1,3*stride,stride],[1,1,4*stride,stride]]);
  }
  assert.equal(dxtLevels(dxt1,12,8,new Uint8Array(48)).length,1);
  for (const size of [0,7,15,17,39,41,48])
    assert.throws(()=>dxtLevels(dxt1,8,4,new Uint8Array(size)),invalid);
  assert.throws(()=>dxtLevels(21,4,4,new Uint8Array(8)),invalid);
  assert.equal(nativeDxt(ext,8|(4<<16)),true);
  assert.equal(nativeDxt({},8|(4<<16)),false);
  assert.equal(nativeDxt(ext,12|(8<<16)),false);
  assert.equal(nativeDxt(ext,4|(2<<16)),false);
});

test("D3D9 fixed texture conversion preserves channels, row padding and explicit alpha",()=>{
  for (const [format,input,output] of [
    [21,[1,2,3,4],[3,2,1,4]], [22,[1,2,3,4],[3,2,1,255]],
    [23,[0xe0,0x07,0,0],[0,255,0,255]], [25,[31,0,0,0],[0,0,255,0]],
    [25,[0,0xfc,0,0],[255,0,0,255]], [26,[0x24,0x68,0,0],[136,34,68,102]],
    [28,[128,1,2,3],[255,255,255,128]], [50,[100,1,2,3],[100,100,100,255]],
  ]) {
    assert.deepEqual([...fixedPixels(format,1,2,Uint8Array.from([...input,...input]))],[...output,...output]);
  }
  for (const [kind,width,height,bytes] of [[21,2,1,7],[21,2,1,9],[26,1,1,2],[0,1,1,0],[50,4097,1,4100]])
    assert.throws(()=>fixedPixels(kind,width,height,new Uint8Array(bytes)),invalid);
});

test("D3D9 fixed mesh span validates declared range, stride, index type and primitive restart",()=>{
  const w=Uint32Array.from([1,2,0x112,32,8,4,1,3,1,3]);
  for (const Type of [Uint16Array,Uint32Array]) {
    const indices=Type.from([999,1,3,2]);
    const ok=fixedGeometry(w,136,indices);
    assert.equal(ok.stride,32);
    assert.deepEqual(ok.coords,[2]);
    assert.throws(()=>fixedGeometry(w,135,indices),invalid);
    for (const [index,value] of [[2,0x512],[2,0x114],[2,0x113],[3,28],[3,35],[4,4e9],[5,7],
        [6,2],[7,2],[8,0],[9,2]]) {
      const bad=w.slice();
      bad[index]=value;
      assert.throws(()=>fixedGeometry(bad,136,indices),invalid);
    }
    indices[1]=0;
    assert.throws(()=>fixedGeometry(w,136,indices),invalid);
  }
  assert.throws(()=>fixedGeometry([1,2,0x112,32,0,4,0,3,0,65536],65536*32,
    Uint16Array.of(0,1,65535)),invalid);
  assert.deepEqual(fixedGeometry([1,0,0xc0202,24,0,4,0,3,0,3],72).coords,[2,1]);
  const lit=[1,0,0x1e2,32,0,4,0,3,0,3];
  assert.deepEqual(fixedGeometry(lit,96).coords,[2]);
  assert.throws(()=>fixedGeometry(lit,95),invalid);
  const ordinary=[1,0,0x142,24,0,4,2,6,2,6];
  assert.equal(fixedGeometry(ordinary,192).elements,6);
  assert.throws(()=>fixedGeometry(ordinary,191),invalid);
});
