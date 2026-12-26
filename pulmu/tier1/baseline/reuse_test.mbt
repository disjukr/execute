// SPDX-License-Identifier: MIT

///|
test "flat data bases are guarded as a group and never baked into a restored image" {
  let code = b"\x26\x8b\x03\x2e\x8b\x0e\x36\x8b\x14\x24\x89\x17\x64\x8b\x03\x65\x8b\x03\xeb\xec"
  let cache = @baseline.WorkerCache::new()
  fn count(steps : Array[@ir.Step], seg : Int32) -> Int32 {
    steps
    .filter(s => s.nodes.any(n => n is Bin(Add, a, _) && a == seg))
    .length()
  }
  for i in 0..<4 {
    let image = @ir.Image::new(code, 0UL, long_mode=false)
    if i != 0 {
      assert_true(cache.restore(image, 0UL))
    }
    let raw = @cfg.discover(image, [0UL])
    let flat_data = i < 2
    let (blocks, mask, _) = @baseline.prepare_region(
      raw,
      image,
      Some(cache),
      flat_data~,
    )
    assert_eq(mask, if flat_data { 15 } else { 0 })
    let (hits, _) = cache.counts()
    assert_eq(hits, i & 1)
    for j in 0..<4 {
      let seg = @ir.DATA_BASES + j
      assert_eq(count(raw[0].steps, seg), 1)
      assert_eq(count(blocks[0].steps, seg), if flat_data { 0 } else { 1 })
    }
    for seg in [@ir.FS_BASE, @ir.GS_BASE] {
      assert_eq(count(blocks[0].steps, seg), 1)
    }
    assert_eq(blocks[0].steps[3].stores.length(), 1)
    assert_true(blocks[0].steps[3].nodes.any(n => n is Check(_, 4, _, _)))
  }
}

///|
test "unsegmented x87 input retains its 32-bit trim and ordered pair of reads" {
  let code = b"\xd9\x03\xd8\x43\x04\xd9\x5b\x08\xeb\xf6"
  let image = @ir.Image::new(code, 0UL, long_mode=false)
  let raw = @cfg.discover(image, [0UL])
  let (blocks, mask, _) = @baseline.prepare_region(
    raw,
    image,
    None,
    flat_data=true,
  )
  assert_eq(mask, 8)
  let steps = blocks[0].steps
  let (_, expr) = @optimize.single_x87(steps, @optimize.baseline(steps), 0).unwrap()
  let group = @optimize.single_reads(expr.values, 0, expr.stages[0].limit).unwrap()
  assert_eq(group.segment, -1)
  assert_eq(group.extent, 8)
  assert_eq(group.loads, [(0, 0, 4), (1, 4, 4)])
  assert_true(steps[0].nodes.any(n => n is Bin(And, _, _)))
}

///|
test "restored PE32 return checks retain their original limit and stack base" {
  let cache = @baseline.WorkerCache::new()
  for i in 0..<3 {
    let image = @ir.Image::new(b"\xc2\x10\x00", 0UL, long_mode=false)
    if i != 0 {
      assert_true(cache.restore(image, 0UL))
    }
    let raw = @cfg.discover(image, [0UL])
    let (blocks, mask, _) = @baseline.prepare_region(
      raw,
      image,
      Some(cache),
      flat_data=i != 2,
    )
    assert_eq(mask, @optimize.CS_LIMIT_GUARD | (if i != 2 { 4 } else { 0 }))
    let original = raw[0].steps[0]
    let guarded = blocks[0].steps[0]
    assert_true(original.nodes.any(n => n is TrapIf(_, 18)))
    assert_false(guarded.nodes.any(n => n is TrapIf(_, 18)))
    assert_true(guarded.nodes.any(n => n is Check(_, 4, _, _)))
    assert_true(guarded.nodes.any(n => n is Load(_, _, 4)))
    assert_eq(cache.counts().0, if i == 1 { 1 } else { 0 })
  }
}
