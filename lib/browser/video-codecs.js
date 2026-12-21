// The server Worker owns the WebCodecs objects. Each Windows process gets its
// own table, shared by its threads. No VideoFrame or host handle enters a PE.
export function createVideoCodecs(host=globalThis) {
  const sessions=new Map(), capabilities=new Map();
  let nextId=0,closed=false;
  const hardwareAcceleration="prefer-hardware";
  const hex=n=>n.toString(16).padStart(2,"0");
  function config(q,encode) {
    const {width,height,profile,level}=q;
    if (!Number.isInteger(width) || !Number.isInteger(height) ||
        width<=0 || height<=0 || width%2 || height%2 ||
        width*height*3/2>0xffffffff) return;
    let codec;
    switch (q.codec) {
      case 1: {
        const idc=profile || 66;
        if (![66,77,100].includes(idc) || level>255) return;
        const pixels=width*height;
        const l=level || (pixels<=1280*720 ? 31 : pixels<=1920*1088 ? 42 : 52);
        codec="avc1."+hex(idc)+"00"+hex(l);
        break;
      }
      case 2: codec="vp09.00.51.08"; break;
      case 3: codec="av01.0.13M.08"; break;
      case 4: codec="hvc1.1.6.L153.B0"; break;
      default: return;
    }
    if (!encode) return {codec,codedWidth:width,codedHeight:height,hardwareAcceleration,optimizeForLatency:true};
    if (!q.rate || !q.scale || !q.bitrate) return;
    return {codec,width,height,hardwareAcceleration,framerate:q.rate/q.scale,bitrate:q.bitrate,
      bitrateMode:q.flags&2 ? "constant" : "variable",latencyMode:"realtime",
      ...(q.codec===1 ? {avc:{format:"annexb"}} : q.codec===4 ? {hevc:{format:"annexb"}} : {})};
  }
  async function supported(q,encode) {
    const type=encode ? host.VideoEncoder : host.VideoDecoder;
    const c=config(q,encode);
    if (!c || !type || !host.VideoFrame || (!encode && !host.EncodedVideoChunk)) return false;
    const key=JSON.stringify(c);
    if (!capabilities.has(key)) capabilities.set(key,type.isConfigSupported(c)
      .then(result=>!!result.supported,()=>false));
    return capabilities.get(key);
  }
  function finish(s) {
    sessions.delete(s.id);
    if (s.device.state!=="closed") s.device.close();
    for (const entry of s.frames.values()) {
      entry.frame?.close();
      entry.resolve();
    }
    s.frames.clear();
    s.chunk=null;
  }
  function open(q,encode) {
    const s={id:++nextId,width:q.width,height:q.height,codec:q.codec,encode,frames:new Map()};
    const error=()=>finish(s);
    if (encode) {
      s.device=new host.VideoEncoder({error,output(chunk) { s.chunk=chunk; }});
    } else {
      s.device=new host.VideoDecoder({error,output(frame) {
        const entry=s.frames.get(frame.timestamp);
        if (!entry || entry.frame) return frame.close();
        entry.frame=frame;
        entry.resolve(frame);
      }});
    }
    try { s.device.configure(config(q,encode)); }
    catch (e) { finish(s); throw e; }
    sessions.set(s.id,s);
    return s.id;
  }
  async function encodeFrame(s,q) {
    if (!s.encode || s.busy || s.chunk || q.bytes?.length!==s.width*s.height*3/2) return;
    const frame=new host.VideoFrame(q.bytes,{format:"NV12",timestamp:q.timestamp,
      codedWidth:s.width,codedHeight:s.height,
      colorSpace:{primaries:"bt709",transfer:"bt709",matrix:"bt709",fullRange:false}});
    s.busy=true;
    try {
      try { s.device.encode(frame,{keyFrame:!!(q.flags&1)}); }
      finally { frame.close(); }
      // A synchronous MFT submission gets its packet before reporting
      // HaveOutput. Flushing an encoder preserves inter-frame references.
      await s.device.flush();
      if (s.chunk) return [s.chunk.byteLength,s.chunk.type==="key" ? 1 : 0];
    } finally { s.busy=false; }
  }
  // DXVA submits one VP9 Profile 0 picture per surface. WebCodecs normally
  // consumes hidden reference pictures without returning a VideoFrame.
  // Ask for the refreshed slot via show_existing_frame while it is live.
  // The guest still controls if and when this surface reaches the screen.
  function vp9Reference(bytes) {
    const first=bytes[0];
    // frame_marker=2, profile=0, show_existing_frame=0, show_frame=0
    if ((first&0xfa)!==0x80) return;
    if (!(first&4)) return 0; // A key frame refreshes all slots.
    // After intra_only, skip reset_frame_context unless error-resilient.
    // An intra-only picture has a 24-bit sync code before refresh_frame_flags.
    const offset=9+(first&1 ? 0 : 2)+(bytes[1]&128 ? 24 : 0);
    const i=offset>>3;
    if (i+1>=bytes.length) return -1;
    const flags=((bytes[i]<<8 | bytes[i+1]) >>> (8-(offset&7))) & 255;
    return 31-Math.clz32(flags&-flags);
  }
  function decodeFrame(s,q) {
    if (s.encode || !q.bytes?.length || s.frames.has(q.timestamp)) return;
    const chunk=new host.EncodedVideoChunk({type:q.flags&1 ? "key" : "delta",
      timestamp:q.timestamp,data:q.bytes});
    const entry=Promise.withResolvers();
    s.frames.set(q.timestamp,entry);
    try {
      s.device.decode(chunk);
      if (s.codec===2) {
        const slot=vp9Reference(q.bytes);
        if (slot===-1) entry.resolve(); // No display or reference output.
        else if (slot!==undefined)
          s.device.decode(new host.EncodedVideoChunk({type:"delta",timestamp:q.timestamp,
            data:Uint8Array.of(0x88|slot)}));
      }
    }
    catch (e) { s.frames.delete(q.timestamp); throw e; }
    return [1];
  }
  // A decoder can reorder pictures. Wait only when the corresponding
  // output surface is read, never flush the decoder between delta frames.
  async function copyFrame(s,entry,dst) {
    const frame=await entry.promise;
    if (!frame) return;
    entry.frame=null;
    try {
      const {width,height}=s, n=width*height;
      dst??=new Uint8Array(n*3/2);
      const rect={x:0,y:0,width,height};
      if (frame.format==="NV12") {
        await frame.copyTo(dst,{rect,layout:[{offset:0,stride:width},{offset:n,stride:width}]});
      } else if (frame.format==="I420") {
        const tmp=new Uint8Array(n*3/2);
        await frame.copyTo(tmp,{rect,layout:[{offset:0,stride:width},
          {offset:n,stride:width/2},{offset:n+n/4,stride:width/2}]});
        dst.set(tmp.subarray(0,n));
        for (let i=0;i<n/4;i++) {
          dst[n+i*2]=tmp[n+i];
          dst[n+i*2+1]=tmp[n+n/4+i];
        }
      } else return;
      return dst;
    } finally { frame.close(); }
  }
  async function readFrame(s,q) {
    const entry=s.frames.get(q.timestamp);
    if (s.encode || !entry || entry.reading || !(q.buffer instanceof SharedArrayBuffer) ||
        q.buffer.byteLength!==s.width*s.height*3/2) return;
    entry.reading=true;
    const dst=new Uint8Array(q.buffer);
    try {
      const pixels=await (entry.pixels??=copyFrame(s,entry,dst));
      if (!pixels || s.frames.get(q.timestamp)!==entry) return;
      if (dst!==pixels) dst.set(pixels);
      return [1];
    } finally { s.frames.delete(q.timestamp); }
  }
  return {
    // The decoder owns its surface until DXVA releases it. Transfer a
    // separate frame reference to the render queue. Retag NV12 bytes when
    // the requested video processor matrix differs from the stream's.
    async blit(q) {
      const {width,height,profile,level,bytes,handle}=q;
      if (closed || !Number.isInteger(width) || !Number.isInteger(height) || width<=0 || height<=0 ||
          width>16384 || height>16384 || (width|height)&1 || !Number.isInteger(profile) ||
          profile<5 || profile>9 || level!==0 || !(bytes instanceof Uint8Array) || bytes.byteOffset%4 ||
          bytes.length!==64+(handle ? 0 : width*height*3/2)) return;
      const rects=Array.from(new Int32Array(bytes.buffer,bytes.byteOffset,12));
      const [x,y,r,b,dx,dy,dr,db]=rects;
      if (x<0 || y<0 || r<=x || b<=y || r>width || b>height || dr<=dx || db<=dy) return;
      let background=Array.from(new Float32Array(bytes.buffer,bytes.byteOffset+48,4));
      if (!background.every(Number.isFinite)) return;
      if (q.flags) {
        const [y,u,v,a]=background;
        background=[y+1.5748*(v-.5),y-.1873*(u-.5)-.4681*(v-.5),y+1.8556*(u-.5),a];
      }
      const matrix=profile>=8 ? "bt709" : "smpte170m",fullRange=!!(profile&1);
      let data;
      if (handle) {
        const s=sessions.get(handle),entry=s?.frames.get(q.timestamp);
        if (!entry || entry.reading || s.width!==width || s.height!==height) return;
        const src=await entry.promise;
        if (!src || entry.reading || s.frames.get(q.timestamp)!==entry) return;
        if (!entry.pixels && src.displayWidth===width && src.displayHeight===height &&
            src.colorSpace.matrix===matrix && src.colorSpace.fullRange===fullRange)
          return {rects,background,frame:src.clone()};
        data=await (entry.pixels??=copyFrame(s,entry));
        if (!data || s.frames.get(q.timestamp)!==entry) return;
      } else data=bytes.subarray(64);
      const frame=new host.VideoFrame(data,{format:"NV12",codedWidth:width,codedHeight:height,timestamp:q.timestamp,
        colorSpace:{primaries:"bt709",transfer:"bt709",matrix,fullRange}});
      return {rects,background,frame};
    },
    // Texture sampling stays in the host. Cache a single NV12 read for
    // both plane views and for any subsequent guest staging readback.
    async plane(handle,timestamp,uv) {
      const s=sessions.get(handle),entry=s?.frames.get(timestamp);
      if (!entry || entry.reading || closed) return;
      const pixels=await (entry.pixels??=copyFrame(s,entry));
      if (!pixels || s.frames.get(timestamp)!==entry) return;
      const {width,height}=s,n=width*height;
      return {width:uv ? width/2 : width,height:uv ? height/2 : height,bytesPerRow:width,
        bytes:uv ? pixels.slice(n) : pixels.slice(0,n)};
    },
    async request(q) {
      if (closed) return;
      const s=sessions.get(q.handle);
      try {
        switch (q.command) {
          case 0: case 1: case 2: {
            const encode=q.command===0 ? !!(q.flags&1) : q.command===1;
            if (!await supported(q,encode) || closed) return;
            return [q.command===0 ? 1 : open(q,encode)];
          }
          case 3: if (s) return await encodeFrame(s,q); break;
          case 4:
            if (!s?.encode || !s.chunk || s.busy || !(q.buffer instanceof SharedArrayBuffer) ||
                q.buffer.byteLength!==s.chunk.byteLength) return;
            s.chunk.copyTo(new Uint8Array(q.buffer));
            s.chunk=null;
            return [1];
          case 5: if (s) return decodeFrame(s,q); break;
          case 6: if (s) return await readFrame(s,q); break;
          case 7: if (s) { finish(s); return [1]; } break;
          case 8: {
            const entry=s?.frames.get(q.timestamp);
            if (entry && !entry.reading) {
              entry.frame?.close();
              entry.resolve();
              s.frames.delete(q.timestamp);
              return [1];
            }
            break;
          }
        }
      } catch { /* Translate WebCodecs failures into a failed guest operation. */ }
    },
    close() {
      closed=true;
      for (const s of sessions.values()) finish(s);
      capabilities.clear();
    },
  };
}
