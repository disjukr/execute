// SPDX-License-Identifier: MIT

///|
fn sample(root : UInt64, pc : UInt64, field : Int32) -> UInt64 {
  if field == CALLER {
    return 0x3000UL
  }
  if field == FETCH {
    return match pc {
      0x2000UL => PRESENT | 7UL
      0x2002UL => PRESENT | 4UL
      0x2004UL => PRESENT | 3UL
      0x2006UL => PRESENT | 9UL
      0x3000UL | 0x3002UL | 0x4000UL => PRESENT | CANDIDATE | 0xffffffffUL
      0x5000UL => PRESENT | CANDIDATE | LEAF | 0xfffffffeUL
      _ => 0UL
    }
  }
  if root == pc {
    return match field {
      OPEN => header(10, true, true, 4, 2)
      0 => 0x909090909090e0ffUL
      1 => 0x90c3UL
      2 => visit(0, 8)
      3 => visit(2, 2)
      4 => visit(4, 1)
      5 => visit(6, -2)
      6 | 8 => 0UL
      7 => 0x2002UL
      9 => 0x2000UL
      _ => abort("unexpected field")
    }
  }
  if field == OPEN {
    header(8, false, false, 0, 0)
  } else {
    0x9090909090909090UL
  }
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
