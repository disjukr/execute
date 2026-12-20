import assert from "node:assert/strict";

// Emulate the broker's answer. Request decoding, the exchange buffer and
// delivery to the caller all go through the unmodified runtime.
export function replyToPicker(q, pick) {
  if (!pick) return {status:0x80004001};
  if (q.query) return {status:0};
  assert.ok(q.output instanceof SharedArrayBuffer);
  const multiple=!!(q.picker.options&0x200);
  assert.equal(q.output.byteLength,multiple?0:520);
  const {status,path,flags=0}=pick(q.picker);
  if (status) return {status};
  assert.ok(path && !(flags&~3));
  if (multiple) {
    assert.ok(path.endsWith("\0"));
    if (path.length+1>q.output.maxByteLength/2)
      return {status:0x8007007a,values:[path.length+1]};
    q.output.grow(2*(path.length+1));
  } else assert.ok(path.length<260 && !path.includes("\0"));
  const result=new Uint16Array(q.output);
  for (let i=0;i<path.length;i++) result[i]=path.charCodeAt(i);
  result[path.length]=0;
  return {status:0,values:[path.length,flags]};
}
