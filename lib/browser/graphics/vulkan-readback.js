// SPDX-License-Identifier: MIT
// The ICD sends whole GPU words. A partial final word is trimmed when
// merging the reply into the mapped Vulkan allocation.
export function readBuffers(c,ranges,usage,readMode) {
  if (!Array.isArray(ranges) || !ranges.length) throw Error("Missing Vulkan readback ranges");
  let size=0;
  const copies=ranges.map(([id,offset,length])=>{
    const b=c.get(id,"buffer");
    if (!Number.isSafeInteger(offset) || offset<0 || offset%4 ||
        !Number.isSafeInteger(length) || length<=0 || length%4 ||
        offset+length>Math.ceil(b.size/4)*4 || offset+length>b.buf.size)
      throw Error("Invalid Vulkan buffer readback range");
    const dst=size;
    size+=length;
    return {buffer:b.buf,offset,dst,length};
  });
  // Reserve two header words and a padded reply with a 32-bit request id.
  if (size>c.dev.limits.maxBufferSize || size>0xffffffff-24)
    throw Error("Vulkan buffer readback exceeds staging or frame size");
  const stage=c.dev.createBuffer({size,usage:usage.MAP_READ|usage.COPY_DST});
  try {
    const encoder=c.dev.createCommandEncoder();
    for (const {buffer,offset,dst,length} of copies)
      encoder.copyBufferToBuffer(buffer,offset,stage,dst,length);
    c.dev.queue.submit([encoder.finish()]);
    // Wait for prior validation too. Never return a stale shadow after
    // a rejected submission. The link frames the reply before unmapping.
    const defer=Promise.all([stage.mapAsync(readMode),c.checked]).then(()=>{
      const bin=new Uint8Array(stage.getMappedRange());
      c.stats.bytesRead+=bin.length;
      return {bin,after() { stage.unmap(); stage.destroy(); }};
    }).catch(error=>{ stage.destroy(); throw error; });
    return {defer};
  } catch (error) {
    stage.destroy();
    throw error;
  }
}
