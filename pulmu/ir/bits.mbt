// SPDX-License-Identifier: MIT

///|
/// A register bit index into memory denotes a signed bit-string offset.
/// An imm8 or a register destination wraps in the selected element.
fn Step::test_bit(
  s : Step,
  kind : @x86.BitKind,
  dst : @x86.Operand,
  index : @x86.Operand,
  w : Int32,
) -> Unit {
  let pos = s.read(index, w)
  let off = s.bin(And, pos, s.lit((w - 1).to_uint64()))
  let mut ptr = -1
  let word = if dst is Mem(a) {
    let delta = if index is Reg(_) {
      let pad = s.lit((64 - w).to_uint64())
      let bytes = s.bin(Sar, s.bin(Shl, pos, pad), s.lit((67 - w).to_uint64()))
      Some(s.bin(And, bytes, s.lit((w / 8 - 1).to_uint64().lnot())))
    } else {
      None
    }
    ptr = s.node(Check(s.address(a, delta~), w / 8, false, kind != TestBit))
    s.node(Load(ptr, 0, w / 8))
  } else {
    s.read(dst, w)
  }
  s.put(CF, s.trim(s.bin(Shr, word, off), 1))
  if kind == TestBit {
    return
  }
  let bit = s.bin(Shl, s.lit(1UL), off)
  let result = match kind {
    SetBit => s.bin(Or, word, bit)
    FlipBit => s.bin(Xor, word, bit)
    ResetBit => s.bin(And, word, s.bin(Xor, bit, s.lit(mask(64))))
    TestBit => return
  }
  if ptr >= 0 {
    s.stores.push({ address: ptr, offset: 0, bytes: w / 8, value: result, })
  } else {
    s.write(dst, result, w)
  }
}

///|
pub fn count(kind : @x86.ScanKind, x : UInt64) -> UInt64 {
  match kind {
    Leading | Reverse => x.clz().to_uint64()
    Trailing | Forward => x.ctz().to_uint64()
    Population => x.popcnt().to_uint64()
  }
}

///|
fn Step::scan(
  s : Step,
  kind : @x86.ScanKind,
  dst : @x86.Operand,
  src : @x86.Operand,
  w : Int32,
) -> Unit {
  let x = s.read(src, w)
  let zero = s.lit(0UL)
  let empty = s.bin(Eq, x, zero)
  let n = s.node(Count(kind, x))
  match kind {
    Forward | Reverse => {
      s.put(ZF, empty)
      let offset = if kind == Forward { n } else { s.bin(Sub, s.lit(63UL), n) }
      s.write(dst, s.node(Select(empty, s.read(dst, w), offset)), w)
    }
    Population => {
      s.put(ZF, empty)
      for f in [CF, OF, AF, SF, PF] {
        s.put(f, zero)
      }
      s.write(dst, n, w)
    }
    Leading | Trailing => {
      let value = if kind == Leading {
        s.bin(Sub, n, s.lit((64 - w).to_uint64()))
      } else {
        s.node(Select(empty, s.lit(w.to_uint64()), n))
      }
      s.put(CF, empty)
      s.put(ZF, s.bin(Eq, value, zero))
      s.write(dst, value, w)
    }
  }
}
