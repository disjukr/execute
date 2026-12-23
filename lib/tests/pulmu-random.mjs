// SPDX-License-Identifier: MIT
export function generator(seed) {
  let state = Math.imul(seed, 0x9e3779b9);
  const random = () => state = (Math.imul(1664525,state) + 1013904223) >>> 0;
  const byte = () => random() >>> 24;
  const word = () => (BigInt(random()) << 32n) | BigInt(random());
  const pick = values => values[byte() % values.length];
  return {random, byte, word, pick};
}

// Longer paths exercise values shared by branches, flag computations and
// guard recovery. Restrict most operands to the same four registers and
// a small set of overlapping memory addresses to force aliases.
export function mixedInstruction(byte, pick) {
  const op = byte() % 22, reg = byte() & 3, rm = byte() & 3;
  const pair = 0xc0 | reg << 3 | rm;
  const mem = 0x47 | reg << 3; // [rdi + disp8]
  const disp = pick([0,-8,-1,1,4,8,16,48,64,byte()]);
  const prefix = pick([[],[],[0x48],[0x66]]);
  switch (op) {
    case 0: return [...prefix, 0x01 + (byte() & 3), pair];
    case 1: return [...prefix, 0x80, 0xc0 | (byte() & 63), byte()];
    case 2: return [...prefix, 0x83, 0xc0 | (byte() & 0x38) | rm, byte()];
    case 3: return [...prefix, 0x10 + (byte() & 3), mem, disp];
    case 4: return [0x0f, 0x90 + (byte() & 15), 0xc0 | (byte() & 7)];
    case 5: return [...prefix, 0x0f, 0x40 + (byte() & 15), pair];
    case 6: return [...prefix, 0x0f, pick([0xb6,0xb7,0xbe,0xbf]), mem, disp];
    case 7: return [...prefix, pick([0xc0,0xc1]), 0xc0 | (byte() & 0x38) | rm, byte()];
    case 8: return [...prefix, pick([0xd2,0xd3]), 0xc0 | (byte() & 0x38) | rm];
    case 9: return [...prefix, 0xf7, 0xe0 | (byte() & 8) | rm];
    case 10: return [...prefix, 0x6b, pair, byte()];
    case 11: return [...prefix, 0x28 + (byte() & 3), pair];
    case 12: return [0x66, 0x0f, pick([0xef,0xdf,0xeb,0xdb]), pair];
    case 13: return [0xf3, 0x0f, pick([0x6f,0x7f]), mem, disp];
    case 14: return [0x66, 0x48, 0x0f, pick([0x6e,0x7e]), pair];
    case 15: return [0xf2, 0x0f, pick([0x10,0x11]), mem, disp];
    case 16: return [0x0f, pick([0x10,0x11]), pair];
    case 17: return [0x86, 0xc0 | (byte() & 63)];
    case 18: return [0x48, 0x8d, mem, disp];
    case 19: return [...prefix, 0x88 + (byte() & 3), mem, disp];
    case 20: return byte() & 1 ? [...pick([[],[0x48],[0x49],[0x41]]),0x0f,0xc8+reg] :
      [...pick([[0x0f,0x50],[0x66,0x0f,0x50],[0x66,0x0f,0xd7]]),pair];
    default: return [...prefix, pick([0,1,0x29,0x31,0x38,0x39,0x84,0x85]), mem, disp];
  }
}
