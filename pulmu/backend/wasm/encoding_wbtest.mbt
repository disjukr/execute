// SPDX-License-Identifier: MIT

///|
test "only the first adjacent get can share a set, including long indices" {
  let c = Code::new()
  c.set(130)
  c.get(130)
  c.get(130)
  c.set(3)
  c.op(0x0b)
  c.get(3)
  c.set(3)
  c.get(2)
  assert_eq(
    Bytes::from_array(c.bytes[:]),
    b"\x22\x82\x01\x20\x82\x01\x21\x03\x0b\x20\x03\x21\x03\x20\x02",
  )
}

///|
test "single-use scalar expressions stay on the stack until their consumer" {
  let step = @ir.Image::new(b"\x48\x8d\x44\x8b\x08", 0UL).step(0UL)
  let c = Code::new(compact=true, short_access=true)
  c.step(step, 1, 1)
  assert_true(c.stack is None)
  assert_true(c.constants is None)
  assert_true(c.used[1] && c.used[3])
  // The shifted index and both additions need no local.
  for i, node in step.nodes {
    if node is Bin(_, _, _) {
      let id = c.slot(@ir.SLOTS + i)
      assert_true(id >= c.locals.length() || c.locals[id] == -1)
    }
  }
}

///|
test "memory addresses, shared results and PC selectors retain their locals" {
  let s = @ir.Image::new(b"\x48\x03\x44\x8b\x08", 0UL).step(0UL)
  let uses = stack_values(s).unwrap()
  let mut checked = 0
  for i, node in s.nodes {
    match node {
      Check(a, _, _, _) => {
        assert_true(uses[a - @ir.SLOTS] != 1)
        assert_true(uses[i] != 1)
        checked += 1
      }
      Load(_, _, _) => assert_true(uses[i] != 1)
      _ => ()
    }
  }
  assert_eq(checked, 1)
  for (slot, id) in s.writes {
    if slot == 0 {
      assert_true(uses[id - @ir.SLOTS] != 1)
    }
  }
  let branch = @ir.Image::new(b"\x75\x02", 0UL).step(0UL)
  let targets = stack_values(branch).unwrap()
  for (slot, id) in branch.writes {
    if slot == @ir.PC {
      assert_true(targets[id - @ir.SLOTS] != 1)
    }
  }
}

///|
test "sparse slots, split operands and SIMD use distinct dense locals" {
  let c = Code::new(compact=true, paged=true)
  let last = VALUE + @ir.SLOTS - 1
  let pointer = c.slot(@ir.SLOTS + 192)
  c.get(BUDGET)
  c.get(last)
  c.tee(pointer + 1)
  c.set(pointer)
  c.tee(VECTOR)
  c.set(FUEL)
  c.get(pointer + 1)
  c.set(last)
  assert_eq(c.next_local, 10)
  assert_eq(
    Bytes::from_array(c.bytes[:]),
    b"\x20\x04\x20\x05\x22\x06\x21\x07\x22\x08\x21\x09\x20\x06\x21\x05",
  )
  assert_true(c.used[@ir.SLOTS - 1])
  assert_false(c.used[0])
  let helper = Code::new()
  helper.tee(7)
  assert_eq(Bytes::from_array(helper.bytes[:]), b"\x22\x07")
}

///|
test "local IDs grow beyond a single LEB without changing the parameter ABI" {
  let c = Code::new(compact=true)
  for i = 0; i < 150; i = i + 1 {
    assert_eq(c.local_index(200 - i), 5 + i)
  }
  c.set(77)
  c.get(FRAME)
  assert_eq(Bytes::from_array(c.bytes[:]), b"\x21\x80\x01\x20\x00")
}
