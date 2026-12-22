// A submit owns the frame bytes until the command encoder finishes.
// Recorded commands describe them by length and consume them in order.
// The upstream ICD's inline JSON arrays require no payload.
export function unpackCommandBytes(commands,bytes) {
  let offset=0;
  for (const cmd of commands) {
    const field=cmd.c==="vkCmdPushConstants" ? "values" :
      cmd.c==="vkCmdUpdateBuffer" ? "data" : undefined;
    if (!field || Array.isArray(cmd[field])) continue;
    const size=cmd[field];
    if (!Number.isSafeInteger(size) || size<0 || size>bytes.length-offset)
      throw Error("Invalid Vulkan command payload length");
    cmd[field]=bytes.subarray(offset,offset+size);
    offset+=size;
  }
  if (offset!==bytes.length) throw Error("Unexpected Vulkan command payload bytes");
  return commands;
}
