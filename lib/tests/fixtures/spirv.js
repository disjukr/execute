// SPDX-License-Identifier: MIT
// Small SPIR-V inputs shared by Node and the Win64 Vulkan readback test.
// Encode instruction sizes here to keep the fixtures reviewable without an SDK.
export function moduleWords(instructions,bound) {
  return Uint32Array.from([0x07230203,0x00010300,0,bound,0,
    ...instructions.flatMap(([op,...args])=>[((args.length+1)<<16)|op,...args])]);
}

// Eight lanes contribute (local ID + a push constant) to a shared sum.
// Each invocation writes the total to its own storage buffer element.
export const sumWords=moduleWords([
  [17,1], [14,0,1], [15,5,20,0x6e69616d,0,8], [16,20,17,8,1,1],
  [71,8,11,29], // LocalInvocationIndex
  [71,9,6,4], [71,10,2], [72,10,0,35,0], [71,12,34,3], [71,12,33,0],
  [71,13,2], [72,13,0,35,16], // The scalar starts at byte 16 of the push block.
  [19,1], [33,2,1], [21,3,32,0], [20,4],
  [43,3,5,0], [43,3,6,2],
  [32,7,1,3], [59,7,8,1],
  [29,9,3], [30,10,9], [32,11,12,10], [59,11,12,12],
  [30,13,3], [32,14,9,13], [59,14,15,9],
  [32,16,9,3], [32,17,12,3], [32,18,4,3], [59,18,19,4],
  [43,3,21,264], // AcquireRelease | WorkgroupMemory
  [54,1,20,0,2], [248,22],
  [61,3,23,8], [170,4,24,23,5], [247,26,0], [250,24,25,26],
  [248,25], [62,19,5], [249,26],
  [248,26], [224,6,6,21],
  [65,16,27,15,5], [61,3,28,27], [128,3,29,23,28],
  [234,3,30,19,6,5,29], [224,6,6,21], [61,3,31,19],
  [65,17,32,12,5,23], [62,32,31], [253], [56],
],33);

export const packedVertex=moduleWords([
  [17,1], [14,0,1], [15,0,10,0x6e69616d,0,6,8],
  [71,6,30,0], [71,8,11,0],
  [19,1], [33,2,1], [22,3,32], [23,4,3,4],
  [32,5,1,4], [59,5,6,1], [32,7,3,4], [59,7,8,3],
  [54,1,10,0,2], [248,11], [61,4,12,6], [62,8,12], [253], [56],
],13);

function stringWords(value) {
  const bytes=new TextEncoder().encode(value+"\0");
  const words=new Uint32Array(Math.ceil(bytes.length/4));
  new Uint8Array(words.buffer).set(bytes);
  return [...words];
}

// Four lanes dereference two buffer references supplied in push constants.
// dst[localID] = src[localID] + localID. No VkDescriptorSet is bound.
export const addressWords=moduleWords([
  [17,1], [17,5347], [10,...stringWords("SPV_KHR_physical_storage_buffer")],
  [14,5348,1], [15,5,20,0x6e69616d,0,8], [16,20,17,4,1,1],
  [71,8,11,29], [71,9,6,4], [71,10,2], [72,10,0,35,0],
  [71,13,2], [72,13,0,35,0], [72,13,1,35,8],
  [19,1], [33,2,1], [21,3,32,0], [43,3,5,0], [43,3,6,1],
  [32,7,1,3], [59,7,8,1],
  [29,9,3], [30,10,9], [32,11,5349,10], [32,12,5349,3],
  [30,13,11,11], [32,14,9,13], [59,14,15,9], [32,16,9,11],
  [54,1,20,0,2], [248,21],
  [61,3,22,8],
  [65,16,23,15,5], [61,11,24,23],
  [65,16,25,15,6], [61,11,26,25],
  [65,12,27,24,5,22], [61,3,28,27,2,4], [128,3,29,28,22],
  [65,12,30,26,5,22], [62,30,29,2,4], [253], [56],
],31);

// Write magenta, with alpha one, to attachment zero.
export const solidFragment=moduleWords([
  [17,1], [14,0,1], [15,4,10,0x6e69616d,0,8], [16,10,7],
  [71,8,30,0],
  [19,1], [33,2,1], [22,3,32], [23,4,3,4],
  [43,3,5,0x3f800000], [43,3,6,0], [32,7,3,4], [59,7,8,3],
  [44,4,9,5,6,5,5],
  [54,1,10,0,2], [248,11], [62,8,9], [253], [56],
],12);

export function graphicsSource() {
  return Object.entries({packedVertex,solidFragment}).map(([name,words])=>
    "static const uint32_t "+name+"[]={"+words.join(",")+"};").join("\n");
}
