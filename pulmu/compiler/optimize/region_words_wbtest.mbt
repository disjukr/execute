// SPDX-License-Identifier: MIT

///|
test "variable shifts enclose every six-bit count including replicated signs" {
  for op in [@ir.Shl, @ir.Shr, @ir.Sar] {
    for
      v in [
        0UL, 1UL, 0xffUL, 0x80000000UL, 0xaaaaaaaa55555555UL, 0x8000000000000000UL,
        0xffffffffffffffffUL,
      ] {
      let a = exact(v)
      for mask in [0UL, 1UL, 5UL, 31UL, 32UL, 47UL, 63UL] {
        for low in [0UL, 2UL, 7UL, 16UL, 32UL, 35UL] {
          let fact = a.variable_shift(op, {
            must: low | 64UL,
            may: low | mask | 64UL,
          })
          let mut lo = 0xffffffffffffffffUL
          let mut hi = 0UL
          for i in 0..<64 {
            let n = low | (mask & i.to_uint64())
            let y = @ir.eval(op, v, n)
            lo = lo & y
            hi = hi | y
          }
          assert_true(fact.must == lo && fact.may == hi)
        }
      }
    }
  }
}

///|
test "word bounds respect masked comparisons, alternative roots and assignment order" {
  let yes = ssa_block(16UL, b"\x31\xc8\xc3", [], long_mode=true)
  let no = ssa_block(5UL, b"\x31\xc8\xc3", [], long_mode=true)
  // cmp ecx, 32 / jb taken. Only the true arm can use an i32 shift
  // with the original count. The guest high half stays unknown.
  let head = ssa_block(
    0UL,
    b"\x83\xf9\x20\x72\x0b",
    [16UL, 5UL],
    long_mode=true,
  )
  fn input(b : Array[@cfg.Block], i : Int32, s : Int32) -> Bits {
    let f = b.map(r => optimize(r.steps))
    let g = region_graph(b, f, []).unwrap()
    let mut result = any_bits
    g.word_inputs(b, (k, j, v) => if k == i && j == 0 { result = v.inputs[s] })
    result
  }
  assert_eq(input([head, no, yes], 2, 1).may, 0xffffffff0000001fUL)
  assert_eq(input([head, no, yes], 1, 1).may, any_bits.may)
  assert_eq(input([head, no, { ..yes, root: true, }], 2, 1).may, any_bits.may)
  // Replacing RCX after the compare leaves its flags intact.
  let changed = ssa_block(
    0UL,
    b"\x83\xf9\x20\x48\x89\xd1\x72\x08",
    [16UL, 8UL],
    long_mode=true,
  )
  assert_eq(input([changed, yes], 1, 1).may, any_bits.may)
  let root = ssa_block(0UL, b"\x75\x0e", [16UL, 2UL])
  let a = ssa_block(2UL, b"\x83\xe1\x07\xeb\x19", [32UL], long_mode=true)
  let b = ssa_block(16UL, b"\x83\xe1\x0f\xeb\x0b", [32UL], long_mode=true)
  let end = ssa_block(32UL, b"\x31\xc8\xc3", [], long_mode=true)
  assert_eq(input([root, a, b, end], 3, 1).may, 15UL)
  let unknown = ssa_block(16UL, b"\xeb\x0e", [32UL])
  assert_eq(input([root, a, unknown, end], 3, 1).may, any_bits.may)
  // A changing backedge never inherits an entry-only assertion.
  let seed = ssa_block(0UL, b"\x83\xe1\x07\xeb\x0b", [16UL], long_mode=true)
  let body = ssa_block(
    16UL,
    b"\x31\xc8\x48\xff\xc1\xeb\xf9",
    [16UL],
    long_mode=true,
  )
  assert_eq(input([seed, body], 1, 1).may, any_bits.may)
}

///|
test "bounded multiplication retains upper and alignment facts without trusting wrap" {
  let v : Values = {
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
    nodes: [],
    facts: [],
    seen: Map([]),
  }
  for x in [0UL, 1UL, 0xfUL, 0xf8UL, 0xfffffffcUL, 0x8000000000000000UL] {
    for y in [0UL, 1UL, 3UL, 0x3eUL, 0xffffffffUL, 0xfffffffffffffffeUL] {
      v.inputs[0] = { must: 0UL, may: x, }
      v.inputs[1] = { must: 0UL, may: y, }
      let product = v.range_bits(Bin(Mul, 0, 1))
      for a in [0UL, x & 0x56UL, x] {
        for b in [0UL, y & 0xaaUL, y] {
          let value = a * b
          assert_eq(value & product.may, value)
          assert_eq(value & product.must, product.must)
        }
      }
    }
  }
  v.inputs[0] = { must: 0UL, may: 7UL, }
  v.inputs[1] = { must: 0UL, may: 15UL, }
  assert_eq(v.range_bits(Bin(Mul, 0, 1)).may, 127UL)
}
