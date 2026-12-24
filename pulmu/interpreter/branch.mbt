// SPDX-License-Identifier: MIT

///|
/// Fuse an equality test at the end of a prepared block. The caller
/// reserves the entire block. Keep the original indices and size so
/// a short slice or a fault still stops at the exact guest instruction.
fn fuse_zero_jump(steps : Array[Action], exit : Exit) -> Unit {
  guard exit is Branch(next, cc, target) &&
    (cc == 4 || cc == 5) &&
    !steps.is_empty() else {
    return
  }
  let zero = cc == 4
  let i = steps.length() - 1
  match steps[i] {
    TestReg(src, mask, bits) | AluImm(Test, src, mask, bits) => {
      let mask = mask & @ir.mask(bits)
      // A transfer descriptor can own the final load. It will either
      // skip the entire group or resume inside it, so leave that load
      // intact and specialize only the following test.
      if i > 0 &&
        steps[i - 1] is Load(pc, dst, base, d, bytes) &&
        dst == src &&
        (
          i == 1 ||
          !(steps[i - 2] is (Load(_, _, _, _, _) | Transfer(_, _, _, _, _, _)))
        ) {
        steps[i - 1] = ReadJump(
          pc, base, d, bytes, dst, mask, bits, zero, next, target,
        )
      } else {
        steps[i] = TestJump(src, mask, bits, zero, next, target)
      }
    }
    CompareMem(pc, op, base, d, bits, imm) if op is Test ||
      (op is Cmp && imm == 0UL) => {
      let mask = if op is Test { imm & @ir.mask(bits) } else { @ir.mask(bits) }
      steps[i] = ReadJump(
        pc,
        base,
        d,
        bits / 8,
        -1,
        mask,
        bits,
        zero,
        next,
        target,
      )
    }
    _ => ()
  }
}

///|
#inline
fn Run::branch(
  run : Run,
  v : FixedArray[UInt64],
  yes : Bool,
  next : UInt64,
  target : UInt64,
) -> UInt64 {
  v[@ir.PC] = if yes { target } else { next }
  // Count only evaluated conditions. A collapsed induction loop
  // retires additional trips without evaluating their flags.
  if run.samples == 256 &&
    ((yes && run.taken != 256) || (!yes && run.taken != 0)) {
    run.samples = 128
    run.taken = run.taken >> 1
  }
  if run.samples < 256 {
    run.samples += 1
    run.taken += yes.to_int()
  }
  run.size
}

///|
#inline
fn Run::zero_jump(
  run : Run,
  v : FixedArray[UInt64],
  tested : UInt64,
  bits : Int32,
  zero : Bool,
  next : UInt64,
  target : UInt64,
) -> UInt64 {
  set_szp(v, tested, bits)
  clear_carries(v)
  run.branch(v, (tested == 0UL) == zero, next, target)
}
