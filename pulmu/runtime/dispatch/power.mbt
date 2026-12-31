// SPDX-License-Identifier: MIT

///|
/// FYL2X, FYL2XP1 and F2XM1 are pure once decoded. Their fixed-point
/// series are expensive even when the same inputs repeat. Keep a bounded
/// table per execution instance. No page, guest pointer or frame survives
/// the call. A CPU that never uses these instructions allocates no slots.
const POWER_SET_BITS = 8

///|
const POWER_WAYS = 4

///|
const POWER_WORDS = 8

///|
let powers : Ref[FixedArray[UInt64]] = Ref([])

///|
fn power_result(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> @fp.X87Result {
  // Mix both ends of each significand. Values loaded from f32 or f64
  // have many trailing zeros. Every field is still compared on a hit.
  let sig = x ^ ((y << 23) | (y >> 41))
  let mix = sig ^ (xh << 32) ^ yh ^ (ctrl << 17) ^ desc.to_uint64()
  let set = ((mix * 0x9e3779b97f4a7c15UL) >> (64 - POWER_SET_BITS)).to_int()
  let stride = 1 + POWER_WAYS * POWER_WORDS
  if powers.val.length() == 0 {
    powers.val = FixedArray::make((1 << POWER_SET_BITS) * stride, 0UL)
  }
  let table = powers.val
  let base = set * stride
  // A zero descriptor is empty. No power operation has that encoding.
  for way in 0..<POWER_WAYS {
    let i = base + 1 + way * POWER_WORDS
    let key = table[i]
    if key.to_int() == desc &&
      table[i + 1] == x &&
      table[i + 2] == xh &&
      table[i + 3] == y &&
      table[i + 4] == yh &&
      table[i + 5] == ctrl {
      // Both words are observable. The second includes the condition
      // codes and exceptions, also for unmasked source exceptions.
      return {
        lo: table[i + 6],
        hi: table[i + 7],
        route: (key >> 32).to_int(),
      }
    }
  }
  let { lo, hi, route, } = @fp.x87_power_result(desc, x, xh, y, yh, ctrl)
  let victim = table[base].to_int()
  table[base] = ((victim + 1) % POWER_WAYS).to_uint64()
  let i = base + 1 + victim * POWER_WORDS
  table[i] = desc.to_uint64() | (route.to_uint64() << 32)
  table[i + 1] = x
  table[i + 2] = xh
  table[i + 3] = y
  table[i + 4] = yh
  table[i + 5] = ctrl
  table[i + 6] = lo
  table[i + 7] = hi
  { lo, hi, route, }
}
