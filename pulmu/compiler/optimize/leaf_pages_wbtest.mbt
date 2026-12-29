// SPDX-License-Identifier: MIT

///|
test "only a dominating readable translation can supply a second read" {
  fn span(root : Int32, low : Int32, rights : Int32) -> ArraySpan {
    {
      terms: [(root, 1UL)],
      low,
      high: low + 4,
      pointer: root,
      narrow: true,
      rights,
      stride: 0,
    }
  }
  let spans = [
    span(@ir.SP, -24, 3),
    span(1, 8, 1),
    span(@ir.SLOTS, 0, 1),
    span(3, 32, 1),
    span(6, 4104, 1),
    span(7, 24, 3),
  ]
  let reads = Map([(@ir.SLOTS, (0, 4))])
  let masks = [63UL, 3UL]
  let fields = leaf_pages(spans, reads, masks, true)
  assert_true(fields[0] is None && fields[1] is None)
  assert_eq(fields[2].unwrap().source, 0)
  assert_false(fields[2].unwrap().same_base)
  assert_eq(fields[3].unwrap().source, 1)
  assert_true(fields[3].unwrap().same_base)
  assert_eq(fields[3].unwrap().bias, 24)
  assert_eq(leaf_pages(spans, reads, masks, false)[3].unwrap().bias, 0)
  assert_true(fields[4] is None && fields[5] is None)
  // A pointer left over from a different return is never evidence.
  assert_true(leaf_pages(spans, reads, [52UL, 63UL], true).all(x => x is None))
  spans[0] = span(@ir.SP, -24, 2)
  assert_true(leaf_pages(spans, reads, masks, true)[2] is None)
}
