// SPDX-License-Identifier: MIT

///|
test "permission, removal and remapping preserve the first fault address" {
  let s = @mmu.Space::new()
  let p = 0x100000000UL
  assert_true(s.map(p, 0x5000UL, 3))
  assert_true(s.map(p + 4096UL, 0x1000UL, 1))
  assert_true(s.fault(p + 4093UL, 8, @mmu.READ) is None)
  assert_eq(s.fault(p + 4093UL, 8, @mmu.WRITE), Some(p + 4096UL))
  assert_eq(s.fault(p + 4093UL, 8, @mmu.EXECUTE), Some(p + 4093UL))
  assert_true(s.map(p, 0UL, 0))
  assert_eq(s.page(p, @mmu.READ), @mmu.MISS)
  assert_true(s.map(p, 0x8000UL, 5))
  assert_eq(s.page(p + 2UL, @mmu.EXECUTE), 0x8000UL)
  assert_false(s.map(p + 4UL, 0UL, 7))
}

///|
test "executable aliases share invalidation and the last unmap releases the frame" {
  let s = @mmu.Space::new()
  assert_true(s.map(0UL, 4096UL, 5))
  assert_true(s.map(4096UL, 4096UL, 3))
  assert_true(s.map(8192UL, 4096UL, 5))
  let prev = s.epoch()
  assert_true(s.written(s.page(4100UL, @mmu.WRITE) + 4UL))
  assert_true(s.epoch() != prev)
  assert_true(s.map(0UL, 0UL, 0))
  assert_true(s.written(4096UL))
  assert_true(s.map(8192UL, 4096UL, 1))
  assert_false(s.written(4096UL))
}
