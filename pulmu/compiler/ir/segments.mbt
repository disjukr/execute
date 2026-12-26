// SPDX-License-Identifier: MIT

///|
/// Restore only status flags and the control bits writable at CPL 3.
/// Preserve IOPL and IF. SAHF leaves the overflow flag untouched.
fn Step::restore_flags(s : Step, v : Int32, w : Int32, iret : Bool) -> Unit {
  for i, pos in [0, 2, 4, 6, 7, 11] {
    if pos < w {
      s.put(CF + i, s.bit(v, pos))
    }
  }
  if w > 8 {
    let writable = (if iret { 0x254500UL } else { 0x244500UL }) & mask(w)
    let kept = s.bin(And, REST, s.lit(writable.lnot()))
    let flags = s.bin(Or, s.bin(And, v, s.lit(writable)), s.lit(2UL))
    s.put(REST, s.bin(Or, kept, flags))
  }
}

///|
/// The process supplies the two available user code descriptors. A mode
/// change terminates the region before fetching from the new code segment.
fn Step::change_code(s : Step, target : Int32, selector : Int32) -> Unit {
  let cs = s.trim(selector, 16)
  let compat = s.bin(Eq, cs, s.trim(CODE_SELECTORS, 16))
  let long_mode = s.bin(
    Eq,
    cs,
    s.trim(s.bin(Shr, CODE_SELECTORS, s.lit(16UL)), 16),
  )
  let invalid = s.bin(
    Or,
    s.bin(Eq, cs, s.lit(0UL)),
    s.bin(Eq, s.bin(Or, compat, long_mode), s.lit(0UL)),
  )
  ignore(s.node(TrapIf(invalid, 18)))
  s.put(SEGMENTS + 1, cs)
  s.put(PC, s.node(Select(compat, s.trim(target, 32), target)))
}

///|
fn Step::far_return(
  s : Step,
  w : Int32,
  pop : Int32,
  iret : Bool,
  native : Int32,
) -> Unit {
  let bytes = w / 8
  let n = if iret { if w == 64 { 5 } else { 3 } } else { 2 }
  let ptr = s.node(
    Check(
      if native == 32 {
        s.segment(s.trim(SP, 32), SS)
      } else {
        SP
      },
      n * bytes,
      false,
      false,
    ),
  )
  fn load(index : Int32) -> Int32 {
    s.node(Load(ptr, index * bytes, bytes))
  }
  s.change_code(load(0), load(1))
  if iret {
    s.restore_flags(load(2), w, true)
  }
  if n == 5 {
    s.put(SP, load(3))
    s.put(SEGMENTS + 2, s.trim(load(4), 16))
  } else {
    s.write(
      Reg(SP),
      s.bin(Add, SP, s.lit((pop + n * bytes).to_uint64())),
      native,
    )
  }
}
