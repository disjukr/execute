// SPDX-License-Identifier: MIT
// A PhysicalStorageBuffer pointer is a value, so it can be copied through
// a local variable, a phi node, a function parameter or a buffer member.
// The low word is a byte offset, the high word identifies a live VkBuffer.
export const physical=t=>t.kind==="pointer" && t.storage===5349;

export function address(s,type,value) {
  let buffer=s.resources.get("deviceMemory");
  if (!buffer) {
    const name="deviceMemory",slot=s.opts.internalSlot??{group:0,binding:1};
    buffer={name,atomic:s.atomic.has(name),physical:true,
      reflection:{internal:"addresses",group:slot.group,wgslBinding:slot.binding}};
    s.resources.set(name,buffer);
  }
  return {buffer,type:type.element,storage:type.storage,offset:0,address:value};
}

export function offsetPointer(p) {
  if (!p.buffer?.physical) throw Error("Expected a physical buffer pointer");
  const bytes=typeof p.offset==="number" ? p.offset+"u" : p.offset;
  return "("+p.address+" + vec2u("+bytes+", 0u))";
}

// The page table holds sorted triples (buffer ID, data offset, byte size).
// Keep the lookup table out of reach of stores, even for invalid pointers.
// Word zero is reserved, and is never copied back to a guest allocation.
export function addressLookup(buffer) {
  const load=i=>buffer.atomic?"atomicLoad(&deviceMemory["+i+"])":"deviceMemory["+i+"]";
  return [
    "fn addressWord(addr: vec2u, delta: u32) -> u32 {",
    "  let offset = addr.x + delta;",
    "  var lo = 0u;",
    "  var hi = "+load("1u")+";",
    "  while (lo < hi) {",
    "    let mid = lo + (hi - lo) / 2u;",
    "    let i = 2u + 3u * mid;",
    "    let id = "+load("i")+";",
    "    if (id < addr.y) { lo = mid + 1u; }",
    "    else if (id > addr.y) { hi = mid; }",
    "    else {",
    "      if (offset >= "+load("i+2u")+") { return 0u; }",
    "      return "+load("i+1u")+" + offset / 4u;",
    "    }",
    "  }",
    "  return 0u;",
    "}",
  ].join("\n");
}

// Only the address operations use a pair of words. The ICD does not
// advertise general shaderInt64 arithmetic.
export function addressMath(s,op,a,b,dest,source) {
  if (op===113 || op===114) {
    if (source.bits===64) return dest+"("+a+".x)";
    return "vec2u(u32("+a+"), "+(op===114?"select(0u,0xffffffffu,"+a+" < 0i)":"0u")+")";
  }
  if (op===128 || op===130) {
    const sign=op===128?"+":"-",carry=op===128?"low < x.x":"x.x < y.x";
    const fn=op===128?"addAddress":"subAddress";
    s.helpers.set(fn,"fn "+fn+"(x: vec2u, y: vec2u) -> vec2u { let low=x.x "+sign+" y.x; "+
      "return vec2u(low, x.y "+sign+" y.y "+sign+" select(0u,1u,"+
      carry+")); }");
    return fn+"("+a+", "+b+")";
  }
  if (op===170 || op===171) return (op===171?"!":"")+"all("+a+" == "+b+")";
  if ([124,169,197,198,199,200].includes(op)) return;
  throw Error("Unsupported 64-bit address operation "+op);
}
