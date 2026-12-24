// SPDX-License-Identifier: MIT

///|
/// Only consider a complete self-loop ending in DEC/SUB 1 or ADD -1
/// and JNZ. No memory, events or flag readers may occur in the body.
/// Reject changing sources, including a destination read before its
/// first write. Multiple additions to one slot must use the same width.
fn induction(steps : Array[Action]) -> @ir.Induction? {
  let (counter, width) = match steps.last() {
    Some(Unary(Dec, dst, w)) | Some(AluImm(Sub, dst, 1UL, w)) => (dst, w)
    Some(AluImm(Add, dst, n, w)) if (n & @ir.mask(w)) == @ir.mask(w) => (dst, w)
    _ => return None
  }
  guard width >= 32 else { return None }
  let changes : Array[@ir.Increment] = []
  for i in 0..<(steps.length() - 1) {
    let (dst, src, scale, bits) = match steps[i] {
      Nop => continue
      Unary(Inc, d, w) => (d, -1, 1UL, w)
      Unary(Dec, d, w) => (d, -1, 0UL - 1UL, w)
      AluImm(Add, d, n, w) => (d, -1, n, w)
      AluImm(Sub, d, n, w) => (d, -1, 0UL - n, w)
      AluReg(Add, d, s, w) => (d, s, 1UL, w)
      AluReg(Sub, d, s, w) => (d, s, 0UL - 1UL, w)
      _ => return None
    }
    changes.push({ dst, src, scale, mask: @ir.mask(bits), })
  }
  @ir.Induction::new(counter, width, changes)
}
