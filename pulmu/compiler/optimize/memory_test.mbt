// SPDX-License-Identifier: MIT

///|
fn last_memory(code : Bytes, private_memory : Bool) -> @ir.Step {
  let parts = @optimize.optimize(sequence(code), private_memory~)
  parts[parts.length() - 1].step
}

///|
test "private memory follows the latest defining store across stack updates, copies and disjoint writes" {
  for
    code in [
      // push rax / pop rcx
      b"\x50\x59",
      // mov [rbx],rax / mov [rbx+8],edx / movzx ecx,word [rbx+5]
       b"\x48\x89\x03\x89\x53\x08\x0f\xb7\x4b\x05",
      // mov [rbx],eax / mov rcx,rbx / movzx edx,byte [rcx+2]
       b"\x89\x03\x48\x89\xd9\x0f\xb6\x51\x02",
      // mov [rbx],42 / xor eax,eax / mov ecx,[rbx]
       b"\xc7\x03\x2a\x00\x00\x00\x31\xc0\x8b\x0b",
      // mov rax,[rbx] / mov rcx,[rbx]
       b"\x48\x8b\x03\x48\x8b\x0b",
    ] {
    let private_step = last_memory(code, true)
    assert_false(private_step.nodes.iter().any(n => n is Load(_, _, _)))
    assert_false(private_step.nodes.iter().any(n => n is Check(_, _, _, _)))
    let shared = last_memory(code, false)
    assert_true(shared.nodes.iter().any(n => n is Load(_, _, _)))
    assert_true(shared.nodes.iter().any(n => n is Check(_, _, _, _)))
  }
}

///|
test "unknown aliases, partial stores, overwritten values, barriers and targets cut forwarding" {
  for
    code in [
      b"\x48\x89\x03\x89\x12\x48\x8b\x0b", b"\x48\x89\x03\x89\x53\x07\x48\x8b\x0b",
      b"\x48\x89\x03\x48\x31\xc0\x48\x8b\x0b", b"\x48\x89\x03\x0f\xae\xf0\x48\x8b\x0b",
      b"\x48\x89\x03\xeb\x00\x48\x8b\x0b", b"\x48\x89\x03\x48\x89\xd3\x48\x8b\x0b",
      b"\x48\x89\x03\x48\x8b\x4b\x01",
    ] {
    let private_step = last_memory(code, true)
    assert_true(private_step.nodes.iter().any(n => n is Load(_, _, _)))
    assert_true(private_step.nodes.iter().any(n => n is Check(_, _, _, _)))
  }
}
