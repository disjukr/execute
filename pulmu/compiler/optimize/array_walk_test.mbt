// SPDX-License-Identifier: MIT

///|
test "a counted array walk keeps independent byte limits and an invariant descriptor" {
  // [rsi+rdx] -> eax, add [rbx], store [rsi], add rsi,4,
  // compare updated cursor against [rbx+8].
  let b = sequence(
    b"\x8b\x04\x16\x03\x03\x89\x06\x48\x83\xc6\x04\x48\x3b\x73\x08\x72\xef",
  )
  let p = @optimize.array_walk(b).unwrap()
  assert_eq(p.distance, 4)
  assert_eq(p.spans.length(), 3)
  assert_eq(p.spans[0].stride, 4)
  assert_eq(p.spans[1].stride, 0)
  assert_eq(p.spans[1].high, 16)
  assert_eq(p.spans[2].rights, 2)
  assert_eq(p.spans[2].stride, 4)
  assert_eq(p.starts[1], p.starts[0] + 1)
  assert_eq(p.starts[4], p.starts[3])
  let back = sequence(
    b"\x8b\x04\x16\x03\x03\x89\x06\x48\x83\xee\x04\x48\x3b\x73\x08\x77\xef",
  )
  assert_eq(@optimize.array_walk(back).unwrap().spans[2].stride, -4)
}

///|
test "array walks reject a replaced pointer, narrow update, second definition and interlocked store" {
  for
    code in [
      b"\x8b\x04\x16\x03\x03\x89\x06\x48\x8b\x36\x48\x3b\x73\x08\x72\xf0", b"\x8b\x04\x16\x03\x03\x89\x06\x83\xc6\x04\x48\x3b\x73\x08\x72\xf0",
      b"\x8b\x04\x16\x03\x03\x89\x06\x48\x83\xc6\x04\x48\xff\xc6\x48\x3b\x73\x08\x72\xec",
      b"\x8b\x04\x16\x03\x03\xf0\x01\x06\x48\x83\xc6\x04\x48\x3b\x73\x08\x72\xee",
    ] {
    assert_true(@optimize.array_walk(sequence(code)) is None)
  }
}

///|
test "an access following an induction update uses its new displacement on the first trip" {
  let steps = sequence(
    b"\x48\x83\xc6\x04\x8b\x04\x16\x03\x03\x89\x06\x48\x3b\x73\x08\x72\xef",
  )
  let p = @optimize.array_walk(steps).unwrap()
  assert_eq(p.spans[0].low, 4)
  assert_eq(p.spans[2].low, 4)
  assert_eq(p.spans[2].high, 8)
}
