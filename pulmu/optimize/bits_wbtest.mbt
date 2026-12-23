// SPDX-License-Identifier: MIT

///|
/// Exhaust all value/uncertainty combinations for four bits and spread
/// them over the low nibble, sign and byte boundaries. The abstract
/// transfer must contain the concrete result even across wraparound.
test "known bits overapproximate every scalar binary operation" {
  let ops : Array[@ir.Binary] = [
    Add,
    Sub,
    Mul,
    And,
    Or,
    Xor,
    Shl,
    Shr,
    Sar,
    Eq,
    Lt,
  ]
  for spread in [1UL, 0x1111111111111111UL, 0x1000000000000001UL] {
    let cases : Array[(UInt64, Bits)] = []
    for i in 0..<16 {
      let x = i.to_uint64() * spread
      for j in 0..<16 {
        let unknown = j.to_uint64() * spread
        cases.push((x, { must: x & unknown.lnot(), may: x | unknown, }))
      }
    }
    for (x, a) in cases {
      for (y, b) in cases {
        for op in ops {
          let out = a.binary(op, b)
          let z = @ir.eval(op, x, y)
          if (out.must & z) != out.must || (z & out.may) != z {
            fail("unsound abstract result at \{x}, \{y}")
          }
        }
      }
    }
  }
}
