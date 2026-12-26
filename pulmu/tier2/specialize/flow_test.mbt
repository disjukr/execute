// SPDX-License-Identifier: MIT

///|
fn flow_at(
  code : Bytes,
  entries : Array[UInt64],
  dst : UInt64,
) -> @specialize.Plan {
  let image = @ir.Image::new(code, 0UL)
  let blocks = @cfg.discover(image, entries)
  let plans = @specialize.specialize(blocks)
  for i, b in blocks {
    if b.pc == dst {
      return plans[i]
    }
  }
  abort("missing block")
}

///|
test "constant arguments prune direct edges but explicit entry points stay generic" {
  // mov eax,42 / jmp cmp / cmp eax,42 / jne / int3 / int3
  let code = b"\xb8\x2a\x00\x00\x00\xeb\x00\x83\xf8\x2a\x75\x01\xcc\xcc"
  let cmp = flow_at(code, [0UL], 7UL)
  assert_eq(cmp.guards.length(), 1)
  assert_eq(cmp.guards[0].slot, 0)
  assert_eq(cmp.guards[0].expected, 42UL)
  assert_true(@cfg.fixed_target(cmp.parts[0].step) is Some(12UL))
  let root = flow_at(code, [0UL, 7UL], 7UL)
  assert_true(root.guards.is_empty())
  assert_true(@cfg.fixed_target(root.parts[0].step) is None)
}

///|
test "a diamond keeps only common bits and a changing loop loses its initial constant" {
  // eax is 3 or 7, so the comparison with 8 is true on either path.
  let code = b"\x85\xc0\x74\x07\xb8\x07\x00\x00\x00\xeb\x05\xb8\x03\x00\x00\x00\x83\xf8\x08\x72\x01\xcc\xcc"
  let join = flow_at(code, [0UL], 16UL)
  assert_eq(join.guards.length(), 1)
  assert_eq(join.guards[0].mask, 0xfffffffffffffffbUL)
  assert_eq(join.guards[0].expected, 3UL)
  assert_true(@cfg.fixed_target(join.parts[0].step) is Some(22UL))
  let count = b"\xb8\x05\x00\x00\x00\xeb\x00\x83\xe8\x01\x75\xfb\xcc"
  let head = flow_at(count, [0UL], 7UL)
  assert_true(head.guards.is_empty())
  assert_true(@cfg.fixed_target(head.parts[0].step) is None)
}

///|
test "direct callees receive arguments without assuming the ABI after return" {
  let code = b"\xb9\x07\x00\x00\x00\xe8\x04\x00\x00\x00\x83\xc1\x07\xcc\x83\xc1\x01\xc3"
  let callee = flow_at(code, [0UL], 14UL)
  assert_eq(callee.guards.length(), 1)
  assert_eq(callee.guards[0].slot, 1)
  assert_eq(callee.guards[0].expected, 7UL)
  let continuation = flow_at(code, [0UL], 10UL)
  assert_true(continuation.guards.is_empty())
}
