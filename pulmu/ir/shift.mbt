// SPDX-License-Identifier: MIT

///|
/// The count mask is applied before the optional narrow rotate modulus.
/// A zero effective count still performs the destination access.
fn Step::shift(
  self : Step,
  kind : @x86.ShiftKind,
  dst : @x86.Operand,
  amount : @x86.Operand,
  other : @x86.Operand?,
  bits : Int32,
) -> Unit {
  let x = self.read(dst, bits, write=true)
  let zero = self.lit(0UL)
  let one = self.lit(1UL)
  let width = self.lit(bits.to_uint64())
  let raw = self.trim(self.read(amount, 8), if bits == 64 { 6 } else { 5 })
  let through = kind is (ThroughLeft | ThroughRight)
  let rotate = through || kind is (RotateLeft | RotateRight)
  let left = kind is (Left | RotateLeft | ThroughLeft | DoubleLeft)
  let mut count = raw
  if bits < 32 && through {
    // The masked count is at most 31. Reduce modulo 9 or 17.
    for multiple in [2, 1] {
      let k = self.lit(((bits + 1) * multiple).to_uint64())
      count = self.node(
        Select(self.bin(Lt, count, k), count, self.bin(Sub, count, k)),
      )
    }
  } else if bits < 32 && rotate {
    count = self.bin(And, raw, self.lit((bits - 1).to_uint64()))
  }
  let active = if through { count } else { raw }
  let remaining = self.bin(Sub, width, count)
  let before = self.bin(Sub, count, one)
  let source = if kind == Arithmetic && bits != 64 {
    let pad = self.lit((64 - bits).to_uint64())
    self.bin(Sar, self.bin(Shl, x, pad), pad)
  } else {
    x
  }
  let shift : Binary = if left {
    Shl
  } else if kind == Arithmetic {
    Sar
  } else {
    Shr
  }
  let reverse : Binary = if left { Shr } else { Shl }
  let shifted = self.bin(shift, source, count)
  let mut result = shifted
  if through {
    let tail = self.bin(reverse, self.bin(reverse, x, remaining), one)
    let carry = self.bin(Shl, CF, if left { before } else { remaining })
    result = self.bin(Or, shifted, self.bin(Or, tail, carry))
  } else if rotate || other is Some(_) {
    let y = if other is Some(src) { self.read(src, bits) } else { x }
    result = self.bin(Or, shifted, self.bin(reverse, y, remaining))
  }
  result = self.trim(result, bits)
  let value = self.node(Select(active, result, x))
  self.write(dst, value, bits)
  let carry = if rotate && !through {
    self.bit(result, if left { 0 } else { bits - 1 })
  } else {
    self.bin(
      And,
      self.bin(Shr, source, if left { remaining } else { before }),
      one,
    )
  }
  let sign = self.bit(result, bits - 1)
  let overflow = if left {
    self.bin(Xor, sign, carry)
  } else if rotate {
    self.bin(Xor, sign, self.bit(result, bits - 2))
  } else {
    self.bin(Xor, sign, self.bit(x, bits - 1))
  }
  self.put(CF, self.node(Select(active, carry, CF)))
  // OF is defined only for a single-bit shift.
  self.put(
    OF,
    self.node(
      Select(active, self.bin(And, self.bin(Eq, raw, one), overflow), OF),
    ),
  )
  if !rotate {
    self.put(SF, self.node(Select(active, sign, SF)))
    self.put(ZF, self.node(Select(active, self.bin(Eq, result, zero), ZF)))
    self.put(PF, self.node(Select(active, self.node(EvenParity(result)), PF)))
    self.put(AF, self.node(Select(active, zero, AF)))
  }
}
