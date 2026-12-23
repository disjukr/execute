// SPDX-License-Identifier: MIT

///|
fn sequence(code : Bytes) -> Array[@ir.Step] {
  let image = @ir.Image::new(code, 0UL)
  let mut pc = 0UL
  let steps = []
  while image.contains(pc) {
    let s = image.step(pc) catch { _ => abort("bad test code") }
    steps.push(s)
    pc = s.next
  }
  steps
}

///|
test "overwrite flags and fold repeated updates without emitting intermediate values" {
  let steps = sequence(b"\xb8\x0a\x00\x00\x00\x83\xc0\x14\x83\xe8\x05")
  let fragments = @optimize.optimize(steps)
  assert_eq(fragments.length(), 1)
  let s = fragments[0].step
  assert_true(s.nodes.length() < steps[1].nodes.length())
  for n in s.nodes {
    assert_true(n is (Literal(_) | CodeAddress(_)))
  }
  for (slot, id) in s.writes {
    if slot == 0 {
      assert_true(s.nodes[id - @ir.SLOTS] is Literal(25UL))
    }
  }
}

///|
test "retain the previous state on a fault, including a dead load" {
  let steps = sequence(b"\x48\xff\xc0\x8b\x0b\x31\xc9\x89\x03")
  let fragments = @optimize.optimize(steps)
  assert_eq(fragments.length(), 3)
  assert_eq(fragments[1].start, 1)
  assert_eq(fragments[1].end, 3)
  let node = fragments[1].step
  assert_true(node.nodes.iter().any(n => n is Check(_, 4, false, false)))
  assert_true(node.nodes.iter().any(n => n is Load(_, _, 4)))
  assert_eq(fragments[2].step.stores.length(), 1)
}

///|
test "two XCHG instructions cancel with parallel assignments" {
  let steps = sequence(b"\x48\x91\x48\x91")
  let s = @optimize.optimize(steps)[0].step
  assert_eq(s.writes.length(), 1)
  assert_eq(s.writes[0].0, @ir.PC)
}

///|
test "constant branch after a narrow load keeps the load and its access check" {
  // movzx eax,byte [rbx] / cmp eax,256 / jb target
  let steps = sequence(b"\x0f\xb6\x03\x3d\x00\x01\x00\x00\x72\x02")
  let s = @optimize.optimize(steps)[0].step
  assert_true(s.nodes.iter().any(n => n is Check(_, 1, false, false)))
  assert_true(s.nodes.iter().any(n => n is Load(_, _, 1)))
  assert_false(s.nodes.iter().any(n => n is Select(_, _, _)))
  assert_true(@cfg.fixed_target(s) is Some(12UL))
}

///|
test "alignment and disjoint masks survive integer calculations" {
  // and rax,-16 / add rax,8 / test al,7 / jz target
  let steps = sequence(b"\x48\x83\xe0\xf0\x48\x83\xc0\x08\xa8\x07\x74\x01")
  let s = @optimize.optimize(steps)[0].step
  assert_true(@cfg.fixed_target(s) is Some(13UL))
}

///|
test "carry address facts only through successful accesses within a basic block" {
  // and rbx,-16 / mov eax,[rbx] / movdqu xmm0,[rbx] / mov edx,[rbx+13]
  let steps = sequence(b"\x48\x83\xe3\xf0\x8b\x03\xf3\x0f\x6f\x03\x8b\x53\x0d")
  let parts = @optimize.optimize(steps)
  assert_eq(parts.length(), 4)
  assert_eq(parts[1].single_page.length(), 1)
  assert_eq(parts[2].single_page.length(), 1)
  assert_eq(parts[3].single_page.length(), 0)
  // A jump or a replacement of the base destroys the proof.
  for
    bytes in [
      b"\x48\x83\xe3\xf0\xeb\x00\x8b\x03", b"\x48\x83\xe3\xf0\x48\x89\xd3\x8b\x03",
    ] {
    let split = @optimize.optimize(sequence(bytes))
    assert_eq(split[split.length() - 1].single_page.length(), 0)
  }
}
