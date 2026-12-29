// SPDX-License-Identifier: MIT

///|
test "fixed x87 cells meet at a diamond and the loop header" {
  for mode in [false, true] {
    fn project(
      right : Bytes,
      pop : Bytes,
      root : Bool,
      reject : Bool,
    ) -> Array[Map[Int32, FloatSite]]? {
      let header = ssa_block(
        0UL,
        b"\xd9\x03\x75\x0c",
        [4UL, 16UL],
        long_mode=mode,
      )
      let arm = ssa_block(16UL, right, [32UL], long_mode=mode)
      let blocks = [
        header,
        ssa_block(4UL, b"\xeb\x1a", [32UL], long_mode=mode),
        { ..arm, root, },
        ssa_block(32UL, pop, [0UL], long_mode=mode),
      ]
      let parts = blocks.map(b => optimize(b.steps, split_stores=true))
      let g = region_graph(blocks, parts, []).unwrap()
      let hints = if reject {
        Some(Map([(0UL, @ir.X87_REJECTED)]))
      } else {
        None
      }
      g.float_frame(blocks, parts, hints)
    }
    let link = b"\xeb\x0e"
    let pop = b"\xd9\x1b\xeb\xdc"
    let ok = project(link, pop, false, false).unwrap()
    assert_eq(ok[0][0].height, 0)
    assert_eq(ok[3][0].height, 1)
    assert_eq(ok[3][0].plan.stages[0].height, -1)
    // Start midway, disagree on one arm, leak a cell per trip,
    // reject an observed expression, or read the raw 80-bit image.
    assert_true(project(link, pop, true, false) is None)
    assert_true(project(b"\xd9\x03\xeb\x0c", pop, false, false) is None)
    assert_true(project(link, b"\xeb\xde", false, false) is None)
    assert_true(project(link, pop, false, true) is None)
    assert_true(project(link, b"\xdb\x3b\xeb\xdc", false, false) is None)
  }
}
