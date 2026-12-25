// SPDX-License-Identifier: MIT

///|
pub struct Countdown {
  counter : Int32
  bits : Int32
  priv block : @cfg.Block
}

///|
/// Recognize only the complete decoded loop in this image. This also
/// excludes borrowed instructions, interior roots and alternative
/// instruction streams. The counter and sources obey Tier 0's proof.
pub fn countdown(image : @ir.Image, b : @cfg.Block) -> Countdown? {
  let size = b.steps.length()
  guard image.long_mode &&
    size >= 2 &&
    size <= 24 &&
    @cfg.two_targets(b) &&
    b.successors.contains(b.pc) else {
    return None
  }
  let branch = b.steps[size - 1]
  guard instruction(image, branch) is Some({ op: JumpIf(5, delta), .. }) &&
    branch.next + delta.to_int64().reinterpret_as_uint64() == b.pc else {
    return None
  }
  let dec = b.steps[size - 2]
  guard instruction(image, dec) is Some(last) &&
    last.bits is (32 | 64) &&
    dec.next == branch.pc else {
    return None
  }
  let counter = match last.op {
    Unary(Dec, Reg(r)) | Binary(Sub, Reg(r), Imm(1UL)) => r
    Binary(Add, Reg(r), Imm(n)) if (n & @ir.mask(last.bits)) ==
      @ir.mask(last.bits) => r
    _ => return None
  }
  Some({ counter, bits: last.bits, block: b, })
}

///|
/// Both induction reduction and unrolling use the same verified
/// decrement and terminal JNZ. Prefer the closed form when available.
pub fn Countdown::induction(
  self : Countdown,
  image : @ir.Image,
) -> @ir.Induction? {
  let b = self.block
  let size = b.steps.length()
  let changes : Array[@ir.Increment] = []
  for i in 0..<(size - 2) {
    let s = b.steps[i]
    guard !s.branches &&
      !s.barrier &&
      s.event is None &&
      s.next == b.steps[i + 1].pc &&
      instruction(image, s) is Some(ins) else {
      return None
    }
    let (dst, src, scale) = match ins.op {
      Nop => continue
      Unary(Inc, Reg(d)) => (d, -1, 1UL)
      Unary(Dec, Reg(d)) => (d, -1, 0UL - 1UL)
      Binary(Add, Reg(d), Imm(n)) => (d, -1, n)
      Binary(Sub, Reg(d), Imm(n)) => (d, -1, 0UL - n)
      Binary(Add, Reg(d), Reg(r)) => (d, r, 1UL)
      Binary(Sub, Reg(d), Reg(r)) => (d, r, 0UL - 1UL)
      _ => return None
    }
    changes.push({ dst, src, scale, mask: @ir.mask(ins.bits), })
  }
  @ir.Induction::new(self.counter, self.bits, changes)
}
