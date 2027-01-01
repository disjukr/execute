// SPDX-License-Identifier: MIT

///|
test "only a single checked read and pure update may share a writer stripe" {
  let s = @ir.Image::new(b"\x83\x03\x01", 0UL).step(0UL)
  let store = s.stores[0]
  assert_true(s.single_update())
  assert_false({ ..s, stores: [{ ..store, offset: 1, }], }.single_update())
  assert_false({ ..s, stores: [{ ..store, bytes: 2, }], }.single_update())
  assert_false({ ..s, stores: [store, store], }.single_update())
  for
    extra in [
      @ir.Node::TrapIf(0, 6),
      SkipIfZero(1, 0UL),
      CommitIf(0, []),
      Check(0, 4, false, false),
      Load(store.address, 0, 4),
      Assist(0, 0, 0, 0, 0, 0, 0),
    ] {
    let nodes = s.nodes.copy()
    nodes.push(extra)
    assert_false({ ..s, nodes, }.single_update())
  }
}
