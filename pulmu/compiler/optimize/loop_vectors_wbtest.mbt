// SPDX-License-Identifier: MIT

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
