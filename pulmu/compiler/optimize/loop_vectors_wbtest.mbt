// SPDX-License-Identifier: MIT

///|
test "private PE32 copies validate every vector projection and alignment" {
  let two = b"\x0f\x10\x06\x0f\x11\x07\x0f\x28\x46\x10\x0f\x29\x47\x10"
  let word = b"\x8b\x46\x20\x89\x47\x20"
  let (body, saved, ordered) = private_body32(ssa_block(0UL, two + word, [])).unwrap()
  assert_eq(saved, 4)
  assert_false(ordered)
  assert_eq(body.aligned.length(), 2)
  assert_eq(body.stores.length(), 5)
  // Different aligned displacements on a single base cannot both
  // satisfy the guest alignment requirement.
  let other = b"\x0f\x28\x46\x28"
  assert_true(private_body32(ssa_block(0UL, two + other, [])) is None)
}

///|
test "private PE32 transfers include all 64 operands and their call frame" {
  let mut code = b"\x56"
  for _ in 0..<32 {
    code = code + b"\x8b\x06\x89\x07"
  }
  let ret = b"\x5e\xc3"
  let (body, saved, _) = private_body32(ssa_block(0UL, code + ret, [])).unwrap()
  assert_eq(body.count, 67)
  assert_eq(body.spans.length(), 3)
  assert_eq(saved, 64)
  for _ in 0..<7 {
    code = code + b"\x8b\x06\x89\x07"
  }
  assert_true(private_body32(ssa_block(0UL, code + ret, [])) is None)
}

///|
test "PE32 records keep complete transfer fragments after the pointer load" {
  // Reload ESI. Changes to the data registers EAX and EDX do not
  // invalidate the addresses of the remaining fields.
  let head = b"\x8b\x75\x00"
  let fields = b"\x8b\x06\x89\x07\x8b\x56\x04\x89\x57\x04"
  let row = fields +
    b"\x0f\x10\x46\x08\x0f\x11\x47\x08" +
    b"\x8b\x46\x18\x89\x47\x18"
  let tail = b"\x8b\x55\x10\x83\xc2\x01\xeb\x00"
  let program = ssa_block(0UL, head + row + tail, [])
  assert_true(private_body32(program) is None)
  let region = private_section32(program).unwrap()
  assert_eq(region.parts[region.first].start, 1)
  assert_eq(region.parts[region.last].end, 9)
  assert_eq(region.plan.count, 8)
  assert_eq(region.saved, 6)
  assert_false(region.ordered)
  // Neither half can justify an independent section after another
  // source reload in the middle.
  let split = head + fields + head + fields + tail
  assert_true(private_section32(ssa_block(0UL, split, [])) is None)
}

///|
/// Each aligned operand must stay aligned on every preflighted trip.
/// A relative displacement is measured from the start of its span.
test "PE32 packed walks reject misaligned recurrences and incompatible offsets" {
  // MOVDQA xmm0,[esi+8], MOVDQU [edi],xmm0. Only the load is aligned.
  let copy = b"\x66\x0f\x6f\x46\x08\xf3\x0f\x7f\x07"
  let next = b"\x83\xc6\x10\x83\xc7\x10\x49\x75\xee"
  let b = ssa_block(0UL, copy + next, [0UL, 18UL])
  let (plan, _, _) = private_body32(b).unwrap()
  assert_eq(plan.aligned.length(), 1)
  assert_eq(plan.aligned[0], 0)
  assert_eq(plan.stores.length(), 2)
  assert_eq(plan.stores[1].offset, 8)
  let odd = b"\x83\xc6\x08\x83\xc7\x10\x49\x75\xee"
  assert_true(private_body32(ssa_block(0UL, copy + odd, [0UL, 18UL])) is None)
  let both = b"\x66\x0f\x6f\x0e" +
    copy +
    b"\x83\xc6\x10\x83\xc7\x10\x49\x75\xea"
  assert_true(private_body32(ssa_block(0UL, both, [0UL, 22UL])) is None)
}

///|
test "PE32 scalar SSE speculation covers complete walks with an invariant control word" {
  let prefix = b"\xf3\x0f\x10\x06\xf3\x0f\x59\xc1"
  let tail = b"\x89\x07\x83\xc6\x04\x83\xc7\x04\x49\x75\xe9"
  let trunc = b"\xf3\x0f\x2c\xc0"
  let block = ssa_block(0UL, prefix + trunc + tail, [0UL, 23UL])
  let (plan, _, _) = private_body32(block).unwrap()
  assert_eq(
    plan.nodes.filter(n => n is FloatEval(_, _, _, _, _, _)).length(),
    2,
  )
  assert_false(plan.writes.any(p => p.0 == @ir.MXCSR))
  // LDMXCSR and narrowing need independent rounding or status handling.
  for op in [b"\x0f\xae\x56\x04", b"\xf2\x0f\x5a\xc0"] {
    let b = ssa_block(0UL, prefix + op + tail, [0UL, 23UL])
    assert_true(private_body32(b) is None)
  }
}

///|
test "PE32 packed arithmetic keeps the status dependency inside a repeating walk" {
  // MOVUPS, ADDPS, MULPS, MOVUPS followed by a counted latch.
  let prefix = b"\x0f\x10\x06\x0f\x58\xc1"
  let tail = b"\x0f\x11\x07\x83\xc6\x10\x83\xc7\x10\x49\x75\xeb"
  let code = prefix + b"\x0f\x59\xc2" + tail
  let (plan, _, _) = private_body32(ssa_block(0UL, code, [0UL, 21UL])).unwrap()
  assert_eq(plan.nodes.filter(n => n is Float4(_, _, _, _, _, _)).length(), 2)
  assert_true(plan.writes.any(p => p.0 == @ir.MXCSR))
  // A memory operand, LDMXCSR and SQRTPS each need their
  // own exception or control semantics.
  for op in [b"\x0f\x59\x16", b"\x0f\xae\x16", b"\x0f\x51\xc2"] {
    let block = ssa_block(0UL, prefix + op + tail, [0UL, 21UL])
    assert_true(private_body32(block) is None)
  }
}

///|
test "PE32 private walks distinguish reloads after a store to another span" {
  let latch = b"\x83\xc6\x04\x83\xc7\x04\x49\x75\xf1"
  fn ordered(ops : Bytes) -> Bool {
    let block = ssa_block(0UL, ops + latch, [0UL, 15UL])
    let (_, _, ok) = private_body32(block).unwrap()
    ok
  }
  // Read ESI and EDI before the store, or reload the EDI word
  // itself. Neither case moves an ESI read above an EDI store.
  assert_true(ordered(b"\x8b\x06\x8b\x17\x89\x07"))
  assert_true(ordered(b"\x8b\x06\x89\x07\x8b\x17"))
  assert_false(ordered(b"\x8b\x06\x89\x07\x8b\x16"))
}

///|
test "pack only terminal binary32 trees with adjacent, ordered destinations" {
  // Use scalar integer inputs rather than an indexed array.
  let nodes : Array[@ir.Node] = []
  let stores : Array[LoopStore] = []
  let convert = @fp.code(@fp.COPY, @fp.I32, @fp.I32, @fp.F32, sse=true)
  for i in 0..<4 {
    let id = @ir.SLOTS + nodes.length()
    nodes.push(FloatEval(convert, i, 0, i, 0, @ir.MXCSR))
    nodes.push(FloatBinary(FMul, 32, id, @ir.XMM))
    stores.push({ span: 0, offset: i * 4, bytes: 4, value: id + 1, })
  }
  let body : LoopBody = {
    spans: [],
    nodes,
    reads: Map([]),
    stores,
    writes: [],
    guards: [],
    cells: Map([]),
    aligned: Map([]),
    reused: 0,
    forwarded: 0,
    eliminated: 0,
    count: 1,
  }
  let v = body.vectors(1).unwrap()
  assert_eq(v.packs.length(), 1)
  assert_eq(v.outputs.length(), 4)
  assert_eq(v.inputs, [0, 1, 2, 3, @ir.XMM, @ir.XMM, @ir.XMM, @ir.XMM])
  assert_true(body.vectors(0) is None)
  let original = stores[3]
  for
    s in [
      { ..original, span: 1, },
      { ..original, offset: 10, },
      { ..original, offset: 16, },
      { ..original, bytes: 2, },
    ] {
    stores[3] = s
    assert_true(body.vectors(1) is None)
  }
  stores[3] = original
  let first = nodes[1]
  nodes[1] = FloatBinary(FSub, 32, @ir.SLOTS, @ir.XMM)
  assert_true(body.vectors(1) is None)
  nodes[1] = first
  nodes.push(Bin(Add, @ir.SLOTS + 1, 0))
  assert_true(body.vectors(1) is None)
}
