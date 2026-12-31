// SPDX-License-Identifier: MIT

///|
fn sample(root : UInt64, pc : UInt64, field : Int32) -> UInt64 {
  if field == @profile.CALLER {
    return 0x3000UL
  }
  if field == @profile.FETCH {
    return match pc {
      0x2000UL => @profile.PRESENT | 7UL
      0x2002UL => @profile.PRESENT | 4UL
      0x2004UL => @profile.PRESENT | 3UL
      0x2006UL => @profile.PRESENT | 9UL
      0x3000UL | 0x3002UL | 0x4000UL =>
        @profile.PRESENT | @profile.CANDIDATE | 0xffffffffUL
      0x5000UL =>
        @profile.PRESENT | @profile.CANDIDATE | @profile.LEAF | 0xfffffffeUL
      _ => 0UL
    }
  }
  if root == pc {
    return match field {
      @profile.OPEN => @profile.header(10, true, true, 4, 2)
      0 => 0x909090909090e0ffUL
      1 => 0x90c3UL
      2 => @profile.visit(0, 8)
      3 => @profile.visit(2, 2)
      4 => @profile.visit(4, 1)
      5 => @profile.visit(6, -2)
      6 | 8 => 0UL
      7 => 0x2002UL
      9 => 0x2000UL
      _ => abort("unexpected field")
    }
  }
  if field == @profile.OPEN {
    @profile.header(8, false, false, 0, 0)
  } else {
    0x9090909090909090UL
  }
}

///|
test "private discovery opens page-relative x87 evidence after branch pairs" {
  let hint = @ir.X87_HINT | @ir.X87_WIDE | (3 << 12) | 4
  let failed = @ir.X87_HINT | @ir.X87_REJECTED | 6
  fn ask(_root : UInt64, _pc : UInt64, field : Int32) -> UInt64 {
    match field {
      @profile.OPEN => @profile.header(8, false, false, 1, 1, x87=2)
      0 => 0x9090909090909090UL
      1 => @profile.visit(4, 1)
      2 => 0UL
      3 => 0x1004UL
      4 => hint.to_uint64()
      5 => failed.to_uint64()
      _ => abort("unexpected field")
    }
  }
  let plan = discover([0x1000UL], ask, across=false, regroup=false)
  assert_eq(plan.x87[0x1004UL], hint)
  assert_eq(plan.x87[0x1006UL], failed)
  assert_eq(plan.observed[0x1004UL].val, 1)
  let pair = discover([0x1000UL, 0x2004UL], ask, across=true, regroup=true)
  pair.x87[0x2004UL] = @ir.X87_REJECTED
  ignore(pair.neighbor.unwrap()(0x2004UL))
  assert_eq(pair.x87[0x2004UL], hint | @ir.X87_REJECTED)
  assert_eq(pair.x87[0x1004UL], hint)
}

///|
test "private compilation reconstructs the complete origin and chooses warm starts" {
  let roots = [0x1000UL]
  let d = discover(roots, sample, across=true, regroup=false)
  assert_eq(roots, [0x1000UL, 0x1002UL])
  assert_eq(d.observed[0x1006UL].val, -2)
  assert_eq(d.image.code, b"\xff\xe0\x90\x90\x90\x90\x90\x90\xc3\x90")
  assert_true(d.image.long_mode && d.image.many_returns())
  assert_eq(d.image.destinations(0x1000UL), Some((0x2000UL, 0x2002UL)))
  assert_eq(d.continuation, Some(0x3000UL))
}

///|
test "private peers need similar heat, a proven reverse edge or an independent leaf" {
  let d = discover([0x1000UL], sample, across=true, regroup=false)
  let peer = d.neighbor.unwrap()
  let leaf = d.leaf.unwrap()
  assert_true(peer(0x2002UL) is None)
  let first = peer(0x2000UL).unwrap()
  assert_false(first.long_mode)
  assert_true(physical_equal(first, peer(0x2002UL).unwrap()))
  assert_true(peer(0x2004UL) is None && peer(0x2006UL) is None)
  assert_true(peer(0x3002UL) is None)
  assert_true(peer(0x3000UL) is Some(_) && peer(0x3002UL) is Some(_))
  assert_true(peer(0x4000UL) is None && leaf(0x4000UL) is None)
  assert_true(leaf(0x5000UL) is Some(_))
}

///|
test "a join can only reopen the nominated roots and local discovery stays local" {
  let d = discover([0x1000UL, 0x2002UL], sample, across=true, regroup=true)
  let peer = d.neighbor.unwrap()
  assert_true(peer(0x2002UL) is Some(_) && peer(0x2000UL) is None)
  assert_true(d.observed.is_empty() && d.leaf is None)
  let roots = [0x1000UL]
  let single = discover(roots, sample, across=false, regroup=false)
  assert_eq(roots, [0x1000UL])
  assert_true(single.neighbor is None && single.leaf is None)
  assert_eq(single.observed[0x1002UL].val, 2)
}
