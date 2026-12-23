// SPDX-License-Identifier: MIT

///|
fn Step::bit(self : Step, v : Int32, bit : Int32) -> Int32 {
  self.bin(And, self.bin(Shr, v, self.lit(bit.to_uint64())), self.lit(1UL))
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
  let value = match op {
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
  if logical {
    self.put(CF, zero)
    self.put(OF, zero)
    self.put(AF, zero)
    return
  }
  if !(op is (Inc | Dec)) {
    let carry = if subtract {
      Borrow(left, right, cin)
    } else {
      Carry(left, right, mask(bits), cin)
    }
    self.put(CF, self.node(carry))
  }
  let diff = self.bin(Xor, left, right)
  self.put(AF, self.bit(self.bin(Xor, diff, result), 4))
  let signs = if subtract {
    diff
  } else {
    self.bin(Xor, diff, self.lit(mask(bits)))
  }
  self.put(
    OF,
    self.bit(self.bin(And, self.bin(Xor, left, result), signs), bits - 1),
  )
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
