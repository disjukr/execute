import assert from "node:assert/strict";

// Emulate the broker's answer. Request decoding, the exchange buffer and
// delivery to the caller all go through the unmodified runtime.
export function replyToPicker(q, pick) {
  if (!pick) return {status:0x80004001};
  if (q.query) return {status:0};
  assert.ok(q.output instanceof SharedArrayBuffer);
  assert.equal(q.output.byteLength,520);
  const {status,path,flags=0}=pick(q.picker);
  if (status) return {status};
  assert.ok(path && path.length<260 && !path.includes("\0") && !(flags&~3));
  const result=new Uint16Array(q.output);
  for (let i=0;i<path.length;i++) result[i]=path.charCodeAt(i);
  result[path.length]=0;
  return {status:0,values:[path.length,flags]};
}
