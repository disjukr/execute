// SPDX-License-Identifier: MIT

///|
/// A split repair has no deopt target. Speculate only on a complete
/// straight-line PE32 return. Keep the original unprojected block for
/// every miss, including a non-flat segment or an actual page split.
pub fn repair_leaf(block : @cfg.Block) -> (FloatLeaf, Int32)? {
  guard block.root && block.steps.last() is Some(last) && @cfg.returns(last) else {
    return None
  }
  // A handful of operations already share the scalar x87 adapter.
  // Reserve the additional prelude for longer runs.
  let mut count = 0
  for step in block.steps {
    if step.x87 is Some(_) {
      count += 1
    }
  }
  guard count >= 12 else { return None }
  let (flat, mask) = flat_block(block, true)
  guard (mask & CS_LIMIT_GUARD) != 0 else { return None }
  let (g, state) = begin_leaf(Map([(flat.pc, flat)]), true, output_buffers=true)
  guard g.path(flat.pc, state, 0) is Some(flow) &&
    flow is Return(_) &&
    g.exits.length() == 1 &&
    g.exits[0].count == flat.steps.length() &&
    !g.exits[0].stores.is_empty() &&
    g.finish_leaf(flow, None) is Some(plan) else {
    return None
  }
  // Unlike a caller cycle this can write both SP-relative temporaries
  // and external buffers. Always check each full physical interval
  // against the other writers and readers. Never narrow the footprint
  // or hold a writer over a return.
  Some(({ ..plan, resident_pages: true, limits: g.leaf_bounds(), }, mask))
}
