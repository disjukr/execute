import assert from "node:assert/strict";
import {createVideoCodecs} from "../browser/video-codecs.js";

const probes=[],frames=[],closed=[];
const host={
  VideoFrame:class {
    constructor(data,meta) { this.data=data; Object.assign(this,meta); }
    close() { closed.push(this); }
  },
  EncodedVideoChunk:class {
    constructor(info) { Object.assign(this,info); this.byteLength=info.data.length; }
    copyTo(dst) { dst.set(this.data); }
  },
  VideoEncoder:class {
    static async isConfigSupported(c) { probes.push(c); return {supported:c.codec.startsWith("avc1.")}; }
    constructor({output}) { this.output=output; }
    configure(c) { this.config=c; }
    encode(f,{keyFrame}) {
      assert.equal(f.format,"NV12");
      this.output(new host.EncodedVideoChunk({data:f.data.subarray(0,3),type:keyFrame?"key":"delta"}));
    }
    async flush() {}
    close() { this.state="closed"; closed.push(this); }
  },
  VideoDecoder:class {
    static async isConfigSupported(c) { probes.push(c); return {supported:true}; }
    constructor({output}) { this.output=output; }
    configure(c) { this.config=c; }
    decode(chunk) { frames.push(()=>this.output(new host.VideoFrame(null,{timestamp:chunk.timestamp,
      format:"I420",copyTo(dst) { dst.set([1,2,3,4,5,6,7,8,9,10,11,12]); }}))); }
    close() { this.state="closed"; closed.push(this); }
  }
};
const video=createVideoCodecs(host),other=createVideoCodecs(host);
const base={codec:1,width:4,height:2,bitrate:1500000,rate:30000,scale:1001,flags:1};
const call=(command,handle,more)=>video.request({...base,command,handle,...more});
assert.equal(await createVideoCodecs({}).request({...base,command:0}),undefined);
assert.equal(await call(0,0,{width:3}),undefined);
assert.equal(await call(1,0,{codec:2}),undefined);
assert.deepEqual(await call(0),[1]);
const [encoder]=await call(1);
assert.equal(probes.length,2);
assert.equal(probes[1].hardwareAcceleration,"prefer-hardware");
assert.equal(probes[1].avc.format,"annexb");
const input={bytes:new Uint8Array(12).fill(65),timestamp:230};
assert.equal(await other.request({...input,handle:encoder,command:3}),undefined);
assert.equal(await call(3,encoder,{bytes:new Uint8Array(11)}),undefined);
assert.deepEqual(await call(3,encoder,input),[3,1]);
assert.equal(await call(3,encoder,input),undefined);
assert.equal(await call(4,encoder,{buffer:new SharedArrayBuffer(2)}),undefined);
const packet=new SharedArrayBuffer(3);
assert.deepEqual(await call(4,encoder,{buffer:packet}),[1]);
assert.deepEqual([...new Uint8Array(packet)],[65,65,65]);
assert.deepEqual(await call(3,encoder,{...input,flags:0}),[3,0]);
assert.deepEqual(await call(7,encoder),[1]);
const [decoder]=await call(2);
assert.equal(probes.at(-1).hardwareAcceleration,"prefer-hardware");
assert.equal(probes.at(-1).optimizeForLatency,true);
for (let i=0;i<4;i++) assert.deepEqual(await call(5,decoder,{...input,timestamp:i}),[1]);
const buffer=new SharedArrayBuffer(12);
const first=call(6,decoder,{timestamp:1,buffer});
assert.deepEqual(await call(8,decoder,{timestamp:0}),[1]);
frames[1]();
frames[0]();
assert.deepEqual(await first,[1]);
assert.deepEqual([...new Uint8Array(buffer)],[1,2,3,4,5,6,7,8,9,11,10,12]);
const y=video.plane(decoder,3,false),uv=video.plane(decoder,3,true);
frames[3]();
assert.deepEqual(await y,{width:4,height:2,bytesPerRow:4,bytes:Uint8Array.of(1,2,3,4,5,6,7,8)});
assert.deepEqual(await uv,{width:2,height:1,bytesPerRow:4,bytes:Uint8Array.of(9,11,10,12)});
(await y).bytes.fill(0);
assert.equal(await other.plane(decoder,3,false),undefined);
new Uint8Array(buffer).fill(0);
assert.deepEqual(await call(6,decoder,{timestamp:3,buffer}),[1]);
assert.deepEqual([...new Uint8Array(buffer)],[1,2,3,4,5,6,7,8,9,11,10,12]);
assert.equal(await video.plane(decoder,3,false),undefined);
const waiting=call(6,decoder,{timestamp:2,buffer});
video.close();
assert.equal(await waiting,undefined);
assert.equal(await call(1),undefined);
assert.equal(closed.length,7);
other.close();
