// SPDX-License-Identifier: MIT

///|
fn Step::byte_flags(s : Step, al : Int32) -> Unit {
  s.put(PF, s.node(EvenParity(al)))
  s.put(ZF, s.bin(Eq, al, s.lit(0UL)))
  s.put(SF, s.bit(al, 7))
}

///|
/// DAA/DAS use the unadjusted AL and incoming CF for the high
/// correction. A borrow from the low subtraction can also set CF.
fn Step::decimal_adjust(
  s : Step,
  ascii : Bool,
  subtract : Bool,
) -> Unit {
  let al = s.trim(0, 8)
  let low = s.bin(Or, AF, s.bin(Lt, s.lit(9UL), s.trim(al, 4)))
  let zero = s.lit(0UL)
  let op : Binary = if subtract { Sub } else { Add }
  s.put(AF, low)
  if ascii {
    let offset = s.node(Select(low, s.lit(0x106UL), zero))
    let ax = s.bin(And, s.bin(op, 0, offset), s.lit(0xff0fUL))
    s.write(Reg(0), ax, 16)
    s.put(CF, low)
  } else {
    let high = s.bin(Or, CF, s.bin(Lt, s.lit(0x99UL), al))
    let ones = s.node(Select(low, s.lit(6UL), zero))
    let tens = s.node(Select(high, s.lit(0x60UL), zero))
    let result = s.trim(s.bin(op, al, s.bin(Or, ones, tens)), 8)
    let carry = if subtract {
      s.bin(Or, high, s.bin(Lt, al, ones))
    } else {
      high
    }
    s.write(Reg(0), result, 8)
    s.put(CF, carry)
    s.byte_flags(result)
  }
}

///|
/// AAM and AAD accept any byte radix. Division by zero must exit
/// before the first register or flag changes.
fn Step::adjust_radix(s : Step, divide : Bool, base : UInt64) -> Unit {
  let zero = s.lit(0UL)
  let al = s.trim(0, 8)
  let radix = s.lit(base)
  let result = if divide {
    ignore(s.node(TrapIf(s.bin(Eq, radix, zero), 17)))
    let q = s.node(Quotient(zero, al, radix))
    let r = s.bin(Sub, al, s.bin(Mul, q, radix))
    s.bin(Or, s.bin(Shl, q, s.lit(8UL)), r)
  } else {
    let ah = s.read(High(0), 8)
    s.trim(s.bin(Add, al, s.bin(Mul, ah, radix)), 8)
  }
  s.write(Reg(0), result, 16)
  s.byte_flags(s.trim(result, 8))
  s.put(CF, zero)
  s.put(AF, zero)
  s.put(OF, zero)
}
