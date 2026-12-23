// SPDX-License-Identifier: MIT

///|
/// A step commits one element. A fault or time slice preserves the
/// outstanding count and the address of the first unprocessed element.
fn Step::string_op(
  s : Step,
  kind : @x86.StringKind,
  ab : Int32,
  seg : @x86.Segment,
  rep : Int32,
  w : Int32,
  long_mode : Bool,
) -> Unit {
  let src : @x86.Operand = Mem({
    base: 6,
    index: -1,
    shift: 0,
    displacement: 0,
    address_bits: ab,
    segment: seg,
  })
  let dst : @x86.Operand = Mem({
    base: 7,
    index: -1,
    shift: 0,
    displacement: 0,
    address_bits: ab,
    segment: if long_mode {
      Flat
    } else {
      ES
    },
  })
  let count = if rep != 0 {
    let count = s.read(Reg(1), ab)
    ignore(s.node(SkipIfZero(count, s.next)))
    count
  } else {
    1
  }
  let mut equal = ZF
  match kind {
    Movs => s.write(dst, s.read(src, w), w)
    Stos => s.write(dst, s.read(Reg(0), w), w)
    Lods => s.write(Reg(0), s.read(src, w), w)
    Cmps | Scas => {
      let a = s.read(if kind == Cmps { src } else { Reg(0) }, w)
      let b = s.read(dst, w)
      s.alu(Cmp, Reg(0), a, b, w)
      equal = s.bin(Eq, a, b)
    }
  }
  let bytes = (w / 8).to_uint64()
  let step = s.node(Select(s.bit(REST, 10), s.lit(0UL - bytes), s.lit(bytes)))
  if kind is (Movs | Lods | Cmps) {
    s.write(Reg(6), s.bin(Add, 6, step), ab)
  }
  if kind != Lods {
    s.write(Reg(7), s.bin(Add, 7, step), ab)
  }
  if rep != 0 {
    let next = s.bin(Sub, count, s.lit(1UL))
    s.write(Reg(1), next, ab)
    let mut more = s.bin(Lt, s.lit(0UL), next)
    if kind is (Cmps | Scas) {
      let ok = if rep == 0xf3 { equal } else { s.bin(Xor, equal, s.lit(1UL)) }
      more = s.bin(And, more, ok)
    }
    s.put(
      PC,
      s.node(Select(more, s.code_address(s.pc), s.code_address(s.next))),
    )
  }
}
