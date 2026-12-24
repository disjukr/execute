// SPDX-License-Identifier: MIT

///|
/// One translation covers the full memory operand, including a possible
/// second page. Faults precede all writes, even the upper-half clear.
fn Step::vex(
  s : Step,
  op : @x86.VexOp,
  dst : @x86.Operand,
  left : Int32,
  src : @x86.Operand,
  wide : Bool,
  w : Int32,
) -> Unit {
  let bytes = if wide { 32 } else { 16 }
  let aligned = op is Copy(true)
  if dst is Mem(addr) && src is Xmm(reg) {
    let ptr = s.node(Check(s.address(addr), bytes, aligned, true))
    for i in 0..<(bytes / 8) {
      let bank = if i < 2 { XMM } else { YMM_HIGH }
      s.stores.push({
        address: ptr,
        offset: i * 8,
        bytes: 8,
        value: bank + reg * 2 + (i & 1),
      })
    }
    return
  }
  guard dst is Xmm(reg) else { abort("invalid VEX destination") }
  let ptr = if src is Mem(addr) {
    s.node(Check(s.address(addr), bytes, aligned, false))
  } else {
    -1
  }
  for i in 0..<(bytes / 16) {
    let bank = if i == 0 { XMM } else { YMM_HIGH }
    let slot = bank + 2 * reg
    let a = bank + 2 * left
    let (lo, hi) = if src is Xmm(right) {
      let b = bank + 2 * right
      (b, b + 1)
    } else {
      (s.node(Load(ptr, i * 16, 8)), s.node(Load(ptr, i * 16 + 8, 8)))
    }
    match op {
      Copy(_) => {
        s.put(slot, lo)
        s.put(slot + 1, hi)
      }
      Integer(kind) => s.packed_halves(kind, w, slot, a, lo, hi)
      Arithmetic(kind) => s.float_halves(kind, w, slot, a, lo, hi)
      Rearrange(x, y, u, v) => {
        let (low, high) = if i == 0 { (x, y) } else { (u, v) }
        s.put(slot, s.select_bytes(a, a + 1, lo, hi, low))
        s.put(slot + 1, s.select_bytes(a, a + 1, lo, hi, high))
      }
      SwizzleBytes => {
        s.put(slot, s.node(Swizzle(a, a + 1, lo)))
        s.put(slot + 1, s.node(Swizzle(a, a + 1, hi)))
      }
    }
  }
  if op is Arithmetic(_) {
    s.finish_sse()
  }
  if !wide {
    let zero = s.lit(0UL)
    s.put(YMM_HIGH + 2 * reg, zero)
    s.put(YMM_HIGH + 2 * reg + 1, zero)
  }
}
