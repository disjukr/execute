// SPDX-License-Identifier: MIT

///|
pub fn eval(op : Binary, a : UInt64, b : UInt64) -> UInt64 {
  match op {
    Add => a + b
    Mul => a * b
    Sub => a - b
    And => a & b
    Or => a | b
    Xor => a ^ b
    Shl => a << b.to_int()
    Shr => a >> b.to_int()
    Sar => (a.reinterpret_as_int64() >> b.to_int()).reinterpret_as_uint64()
    Eq => (a == b).to_uint64()
    Lt => (a < b).to_uint64()
  }
}

///|
pub fn swap(value : UInt64, bits : Int32) -> UInt64 {
  let mut n = 0UL
  for i = 0; i < bits; i = i + 8 {
    n = (n << 8) | ((value >> i) & 255UL)
  }
  n
}
