// SPDX-License-Identifier: MIT
// Shared D3D9/D3D11 fallback for adapters without S3TC/BC sampling.
// The decoder returns a borrowed view valid until the next level.
export function wineDxtDecoder(instance) {
  const {memory,decode,__heap_base}=instance.exports;
  const input=__heap_base.value;
  return (bc,{width,height,bytes,bytesPerRow})=>{
    const pitch=Math.ceil(width/4)*(bc===1 ? 8 : 16),rows=Math.ceil(height/4);
    const output=input+pitch*rows;
    const size=width*height*4;
    const extra=output+size-memory.buffer.byteLength;
    if (extra>0) memory.grow(Math.ceil(extra/65536));
    const packed=new Uint8Array(memory.buffer,input,pitch*rows);
    if (bytesPerRow===undefined || bytesPerRow===pitch) packed.set(bytes);
    else for (let y=0;y<rows;y++)
      packed.set(bytes.subarray(y*bytesPerRow,y*bytesPerRow+pitch),y*pitch);
    decode(input,output,width,height,bc);
    return new Uint8Array(memory.buffer,output,size);
  };
}
