// SPDX-License-Identifier: MIT

///|
fn Step::bit(self : Step, v : Int32, bit : Int32) -> Int32 {
  self.node(Bit(v, bit))
}

///|
/// The low bit inverts each pair of x86 conditions.
fn Step::condition(self : Step, cc : Int32) -> Int32 {
  let positive = match cc >> 1 {
    0 => OF
    1 => CF
    2 => ZF
    3 => self.bin(Or, CF, ZF)
    4 => SF
    5 => PF
    6 => self.bin(Xor, SF, OF)
    _ => self.bin(Or, ZF, self.bin(Xor, SF, OF))
  }
  if (cc & 1) == 0 {
    positive
  } else {
    self.bin(Xor, positive, self.lit(1UL))
  }
}

///|
fn Step::alu(
  self : Step,
  op : @x86.Alu,
  dst : @x86.Operand,
  left : Int32,
  right : Int32,
  bits : Int32,
) -> Unit {
  let zero = self.lit(0UL)
  if left == right && op is Sbb {
    // SBB r,r turns the incoming carry into a zero or all-ones mask.
    // Both low bytes have even parity. CF itself is unchanged.
    let one = self.lit(1UL)
    self.write(dst, self.bin(Sub, zero, CF), bits)
    self.put(PF, one)
    self.put(AF, CF)
    self.put(ZF, self.bin(Xor, CF, one))
    self.put(SF, CF)
    self.put(OF, zero)
    return
  }
  if left == right && op is (Xor | Sub | Cmp) {
    if op != Cmp {
      self.write(dst, zero, bits)
    }
    let one = self.lit(1UL)
    self.put(CF, zero)
    self.put(PF, one)
    self.put(AF, zero)
    self.put(ZF, one)
    self.put(SF, zero)
    self.put(OF, zero)
    return
  }
  let cin = if op is (Adc | Sbb) { CF } else { zero }
  let logical = op is (And | Or | Xor | Test)
  let subtract = op is (Sub | Cmp | Sbb | Dec | Neg)
  let identity = op is (Cmp | Sub | Add) &&
    right >= SLOTS &&
    self.nodes[right - SLOTS] is Literal(0UL)
  let value = match op {
    _ if identity => left
    And | Or | Test if left == right => left
    And | Test => self.bin(And, left, right)
    Or => self.bin(Or, left, right)
    Xor => self.bin(Xor, left, right)
    Not => {
      self.write(dst, self.bin(Xor, left, self.lit(mask(bits))), bits)
      return
    }
    _ => {
      let kind : Binary = if subtract { Sub } else { Add }
      let result = self.bin(kind, left, right)
      if cin == CF {
        self.bin(kind, result, cin)
      } else {
        result
      }
    }
  }
  let result = self.trim(value, bits)
  if !(op is (Cmp | Test)) {
    self.write(dst, result, bits)
  }
  self.put(PF, self.node(EvenParity(result)))
  self.put(SF, self.bit(result, bits - 1))
  self.put(ZF, self.bin(Eq, result, zero))
  if logical || identity {
    self.put(CF, zero)
    self.put(OF, zero)
    self.put(AF, zero)
    return
  }
  if !(op is (Inc | Dec)) {
    let carry = if cin == zero {
      // The operands are already width-limited. Wraparound in plain
      // addition is equivalent to the result being below the addend.
      if subtract {
        Bin(Lt, left, right)
      } else {
        Bin(Lt, result, left)
      }
    } else if !subtract && left == right {
      // Doubling shifts the top bit into CF regardless of carry-in.
      Bit(left, bits - 1)
    } else if bits < 64 {
      // Inputs were narrowed before the operation. Its extra bit is
      // the carry for ADC and the sign of the exact difference for SBB.
      Bit(value, bits)
    } else if subtract {
      Borrow(left, right, cin)
    } else {
      Carry(left, right, mask(bits), cin)
    }
    self.put(CF, self.node(carry))
  }
  self.put(AF, self.node(Auxiliary(left, right, result)))
  self.put(OF, self.node(Overflow(left, right, result, bits - 1, subtract)))
}

///|
fn Step::flags(self : Step) -> Int32 {
  let mut flags = REST
  for i, bit in [0, 2, 4, 6, 7, 11] {
    flags = self.bin(
      Or,
      flags,
      self.bin(Shl, CF + i, self.lit(bit.to_uint64())),
    )
  }
  flags
}
