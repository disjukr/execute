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
    decode(chunk) { frames.push(frame=>this.output(frame??new host.VideoFrame(null,{timestamp:chunk.timestamp,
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

// A hidden VP9 reference still owns a DXVA texture. The next host packet
// must show that exact slot before a later picture can replace it.
{
  const packets=[];
  const vp9=createVideoCodecs({...host,VideoDecoder:class extends host.VideoDecoder {
    decode(chunk) {
      packets.push(chunk);
      if ((chunk.data[0]&0xfa)!==0x80) super.decode(chunk);
    }
  }});
  const [handle]=await vp9.request({...base,codec:2,command:2});
  for (const [bytes,expected] of [
    [[0x84,0,0x80],0x8a],               // slot 2
    [[0x85,0x40,0],0x8f],               // error resilient, slot 7
    [[0x84,0x80,0,0,1,0],0x8b],         // intra only, slot 3
    [[0x80],0x88],                       // hidden key frame
    [[0x86],undefined],                  // visible inter frame
    [[0x8c],undefined],                  // already a show_existing_frame
    [[0x84,0,0],null],                   // no slot refreshed
    [[0x84],null],                       // truncated header
  ]) {
    const timestamp=packets.length;
    assert.deepEqual(await vp9.request({command:5,handle,timestamp,bytes:Uint8Array.from(bytes),
      flags:bytes[0]===0x80 ? 1 : 0}),[1]);
    assert.equal(packets.length,timestamp+(expected==null ? 1 : 2));
    if (expected!=null) {
      const show=packets.at(-1);
      assert.equal(show.type,"delta");
      assert.equal(show.timestamp,timestamp);
      assert.deepEqual([...show.data],[expected]);
    }
    const read=vp9.request({command:6,handle,timestamp,buffer});
    if (expected!==null) frames.at(-1)();
    assert.deepEqual(await read,expected===null ? undefined : [1]);
  }
  vp9.close();
}

// A processor read can precede a staging read. Transfer just the clone when
// the output dimensions and YUV matrix match the requested DXGI format.
const blitter=createVideoCodecs(host);
const [stream]=await blitter.request({...base,command:2});
const header=new Uint8Array(64);
new Int32Array(header.buffer,0,12).set([0,0,4,2, 2,1,10,5, 0,0,12,6]);
new Float32Array(header.buffer,48).set([1,0,0,1]);
const blt={handle:stream,width:4,height:2,profile:8,level:0,timestamp:11,flags:0,bytes:header};
assert.deepEqual(await blitter.request({...blt,command:5,bytes:input.bytes}),[1]);
const snapshot=blitter.blit(blt);
const original=new host.VideoFrame(null,{format:"NV12",timestamp:11,displayWidth:4,displayHeight:2,
  colorSpace:{matrix:"bt709",fullRange:false},clone() {return new host.VideoFrame(null,this)},
  copyTo(dst) {dst.fill(33)}});
frames.at(-1)(original);
const drawn=await snapshot;
assert.notEqual(drawn.frame,original);
assert.equal(drawn.frame.format,"NV12");
assert.equal(drawn.frame.data,null);
assert.deepEqual(drawn.background,[1,0,0,1]);
drawn.frame.close();
assert.ok(!closed.includes(original));
assert.equal(await blitter.blit({...blt,width:6}),undefined);
assert.equal(await blitter.blit({...blt,profile:10}),undefined);
assert.equal(await blitter.blit({...blt,handle:0}),undefined);
assert.equal(await blitter.blit({...blt,bytes:header.subarray(0,60)}),undefined);
const converted=await blitter.blit({...blt,profile:7});
assert.deepEqual(converted.frame.data,new Uint8Array(12).fill(33));
assert.equal(converted.frame.colorSpace.matrix,"smpte170m");
assert.equal(converted.frame.colorSpace.fullRange,true);
converted.frame.close();
assert.ok(closed.includes(original));
assert.deepEqual(await blitter.request({...blt,command:6,buffer}),[1]);
assert.deepEqual(new Uint8Array(buffer),new Uint8Array(12).fill(33));
assert.equal(await blitter.blit(blt),undefined);
const cpu=new Uint8Array(76);
cpu.set(header);
cpu.fill(123,64);
const memory=await blitter.blit({...blt,handle:0,bytes:cpu});
assert.deepEqual(memory.frame.data,cpu.subarray(64));
memory.frame.close();
blitter.close();
