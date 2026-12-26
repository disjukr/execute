// SPDX-License-Identifier: MIT

///|
/// A small register-only countdown can finish in the current quantum
/// before an individual Wasm compilation will pay for itself. After
/// observing its first complete back edge, prove that its updates are
/// independent additions, bit masks, or toggles. The last decrement
/// determines every status flag except carry on DEC.
fn Cpu::countdown(
  self : Cpu,
  image : @ir.Image,
  start : UInt64,
  branch : UInt64,
  exit : UInt64,
  budget : UInt64,
) -> UInt64 {
  let first = (start - image.base).to_int()
  let last = (branch - image.base).to_int()
  let back = @x86.decode(image.code, last, long_mode=image.long_mode) catch {
    _ => return 0UL
  }
  guard back.op is JumpIf(5, delta) && last + back.len + delta == first else {
    return 0UL
  }
  let mut written = 0
  let mut inputs = 0
  let updates = []
  let mut pos = first
  while pos < last {
    let ins = @x86.decode(image.code, pos, long_mode=image.long_mode) catch {
      _ => return 0UL
    }
    pos += ins.len
    guard ins.bits is (32 | 64) else { return 0UL }
    let mask = @ir.mask(ins.bits)
    let (kind, dst, value) = match ins.op {
      Unary(Inc, Reg(dst)) => (@x86.Alu::Inc, dst, 1UL)
      Unary(Dec, Reg(dst)) => (@x86.Alu::Dec, dst, 1UL)
      Binary(kind, Reg(dst), src) if kind is (Add | Sub | Xor | And | Or) => {
        let value = match src {
          Reg(r) => {
            inputs = inputs | (1 << r)
            self.values[r]
          }
          Imm(n) => n
          _ => return 0UL
        }
        (kind, dst, value & mask)
      }
      _ => return 0UL
    }
    let bit = 1 << dst
    if (written & bit) != 0 {
      return 0UL
    }
    written = written | bit
    if (written & inputs) != 0 {
      return 0UL
    }
    updates.push((kind, dst, value, mask))
  }
  guard pos == last &&
    updates.last() is Some((kind, counter, unit, mask)) &&
    ((kind is (Sub | Dec) && unit == 1UL) || (kind == Add && unit == mask)) else {
    return 0UL
  }
  let left = self.values[counter] & mask
  let count = (updates.length() + 1).to_uint64()
  if left == 0UL || left > budget / count {
    return 0UL
  }
  // Every source is unchanged by the loop. Reconstruct the last
  // operands for carry and borrow before reducing the result modulo 2^w.
  let v = self.values
  for (op, dst, value, limit) in updates {
    let x = v[dst]
    match op {
      Inc | Dec => ()
      Add =>
        v[@ir.CF] = @flags.carry(
            (x + value * (left - 1UL)) & limit,
            value,
            limit,
            false,
          )
          .to_int()
          .to_uint64()
      Sub =>
        v[@ir.CF] = @flags.borrow(
            (x - value * (left - 1UL)) & limit,
            value,
            false,
          )
          .to_int()
          .to_uint64()
      _ => v[@ir.CF] = 0UL
    }
    v[dst] = (match op {
        Add | Inc => x + value * left
        Sub | Dec => x - value * left
        Xor => if (left & 1UL) != 0UL { x ^ value } else { x }
        And => x & value
        _ => x | value
      }) &
      limit
  }
  v[@ir.PF] = 1UL
  v[@ir.AF] = if kind == Add { 1UL } else { 0UL }
  v[@ir.ZF] = 1UL
  v[@ir.SF] = 0UL
  v[@ir.OF] = 0UL
  v[@ir.PC] = exit
  left * count
}
