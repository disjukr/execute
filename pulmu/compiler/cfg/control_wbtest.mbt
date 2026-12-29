// SPDX-License-Identifier: MIT

///|
fn graph(edges : Array[Array[Int32]], roots : Array[Int32]) -> Array[Block] {
  Array::makei(edges.length(), i => {
    pc: i.to_uint64(),
    root: roots.contains(i),
    steps: [],
    successors: edges[i].map(x => x.to_uint64()),
  })
}

///|
test "dominance frontiers include loop headers and independent entries" {
  let nested = graph([[1], [7, 2], [4, 3], [2], [5, 6], [1], [1], []], [0])
  let (_, _, _, joins) = merge_order(nested)
  assert_eq(joins, [[], [1], [1, 2], [2], [1], [1], [1], []])
  let split = graph([[1], [2], [1], [3], [5, 6], [7], [7], []], [0, 2, 4])
  let (_, _, _, independent) = merge_order(split)
  assert_eq(independent, [[1], [2], [1], [3], [], [7], [7], []])
}

///|
test "dominators distinguish joins and nested loops with several latches" {
  // The inner loop, 2 -> 3 -> 2, exits to 4. Both arms at 4
  // return to 1. Reaching 7 requires visiting 1 but not 2.
  let blocks = graph([[1], [7, 2], [4, 3], [2], [5, 6], [1], [1], []], [0])
  let g = control(blocks)
  assert_eq(g.idom[0], 8)
  assert_eq(g.idom[1], 0)
  assert_eq(g.idom[2], 1)
  assert_eq(g.idom[4], 2)
  assert_eq(g.common(3, 6), 2)
  assert_eq(g.common(4, 7), 1)
  assert_eq(g.depth[0], 0)
  assert_eq(g.depth[1], 1)
  assert_eq(g.depth[2], 2)
  assert_eq(g.depth[3], 2)
  assert_eq(g.depth[4], 1)
  assert_eq(g.depth[7], 0)
  let placed = layout(blocks)
  assert_eq(placed[0].pc, 0UL)
  assert_eq(placed[2].pc, 2UL)
  assert_eq(placed[3].pc, 3UL)
  assert_eq(placed[7].pc, 7UL)
}

///|
test "alternate entries, missing successors, irreducible cycles and disconnected code" {
  let blocks = graph([[1], [2, 99], [1], [3], [5, 6], [7], [7], []], [0, 2, 4])
  let g = control(blocks)
  assert_eq(g.idom[1], 8)
  assert_eq(g.idom[2], 8)
  assert_eq(g.depth[1], 0)
  assert_eq(g.depth[2], 0)
  assert_eq(g.idom[3], 8)
  assert_eq(g.depth[3], 1)
  assert_eq(g.idom[7], 4)
  let placed = layout(blocks)
  let ids = placed.map(b => b.pc)
  for i in 0..<8 {
    assert_true(ids.contains(i.to_uint64()))
  }
}
