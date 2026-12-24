// SPDX-License-Identifier: MIT

///|
test "return sites follow nested calls and merge distinct callers conservatively" {
  fn predict(bytes : Bytes, long_mode : Bool) -> Map[UInt64, UInt64] {
    let blocks = @cfg.discover(@ir.Image::new(bytes, 0UL, long_mode~), [0UL])
    let labels = Map([])
    for i, block in blocks {
      labels[block.pc] = i
    }
    let result = Map([])
    for i, site in @cfg.return_sites(blocks, labels) {
      if site >= 0 {
        result[blocks[i].pc] = blocks[site].pc
      }
    }
    result
  }
  for mode in [false, true] {
    // 0 calls 6, 6 calls 12. Both returns follow a nested continuation.
    let nested = predict(
      b"\xe8\x01\x00\x00\x00\xcc\xe8\x01\x00\x00\x00\xc3\xc2\x04\x00", mode,
    )
    assert_eq(nested.length(), 2)
    assert_eq(nested[11UL], 5UL)
    assert_eq(nested[12UL], 11UL)
    let arms = predict(b"\xe8\x01\x00\x00\x00\xcc\x74\x01\xc3\xc3", mode)
    assert_eq(arms[8UL], 5UL)
    assert_eq(arms[9UL], 5UL)
    let shared = predict(
      b"\xe8\x06\x00\x00\x00\xe8\x01\x00\x00\x00\xcc\xc3", mode,
    )
    assert_eq(shared.length(), 0)
    let other = predict(b"\xe8\x01\x00\x00\x00\xcc\xff\xe0", mode)
    assert_eq(other.length(), 0)
  }
}

///|
test "loop inputs include callees absent from a two-target call history" {
  // CALL RAX, JMP back, three RETs, and an independent jump to a self-loop.
  let image = @ir.Image::new(
    b"\xff\xd0\xeb\xfc\xc3\xc3\xc3\xeb\x00\xeb\xfe", 0UL,
  )
  for pc in [4UL, 5UL, 6UL] {
    image.observe_indirect(0UL, pc)
    image.observe_indirect(pc, 2UL)
  }
  let roots = [0UL, 2UL, 4UL, 5UL, 6UL, 7UL, 9UL]
  let blocks = @cfg.discover(image, roots, observed=Some(Map([])))
  let labels = Map([])
  for i, block in blocks {
    labels[block.pc] = i
  }
  assert_false(blocks[labels[0UL]].successors.contains(4UL))
  let inputs = @cfg.loop_inputs(blocks, labels).unwrap()
  for pc in [0UL, 2UL, 4UL, 5UL, 6UL] {
    assert_true(inputs[labels[pc]] > 0)
  }
  assert_eq(inputs[labels[7UL]], 0)
  assert_eq(inputs[labels[9UL]], 0)
}
