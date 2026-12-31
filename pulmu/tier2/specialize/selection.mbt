// SPDX-License-Identifier: MIT

///|
/// Inspect only the already lifted blocks selected by the path builder.
/// A fact can justify trying a proof, never skipping one. The returned
/// mode is a single family, not a union of cumulative experiment bits.
/// 0 = existing region, 10 = resident, 18 = feasible, 21 = commit
/// at the outer RET before testing the latch, 64 = independent x87
/// function, 128 = loop window.
pub fn select_pass(
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge]?,
  wide : Bool,
  budget : Int32,
) -> (Int32, Int32) {
  let mut reads = false
  let mut writes = false
  let mut calls = 0
  let mut returns = false
  let mut x87 = false
  let mut looped = false
  for block in blocks {
    if block.successors.contains(block.pc) {
      looped = true
    }
    for step in block.steps {
      if !step.stores.is_empty() {
        writes = true
      }
      if !reads && step.nodes.any(n => n is Load(_, _, _)) {
        reads = true
      }
      if step.x87 is Some(_) {
        x87 = true
      }
      if @cfg.call(step) {
        calls += 1
      }
      if @cfg.returns(step) {
        returns = true
      }
    }
  }
  // A closed weighted graph has no preferred linear spine. It needs
  // the bounded route search before a cycle can be proved.
  let graph = edges is Some(route) && route.is_empty()
  let closed = match edges {
    Some(route) => !(route.last() is Some({ transfer: Exit, .. }))
    None => looped
  }
  let facts = reads.to_int() |
    (writes.to_int() << 1) |
    (closed.to_int() << 2) |
    ((calls > 0).to_int() << 3) |
    (returns.to_int() << 4) |
    (x87.to_int() << 5) |
    ((calls > 1).to_int() << 6) |
    (graph.to_int() << 7)
  let mode = if budget == 4 &&
    wide &&
    edges is None &&
    looped &&
    reads &&
    writes &&
    calls == 0 &&
    !returns &&
    !x87 {
    128
  } else if !wide &&
    !closed &&
    returns &&
    x87 &&
    blocks.length() > 0 &&
    (
      blocks[0].steps.any(step => step.x87 is Some(_)) ||
      (
      // A single direct CALL can supply the floating-point entry.
      // The consumer must close this open path at the actual return site.
        budget == 3 &&
        calls == 1 &&
        blocks.length() >= 3 &&
        blocks[0].steps.last() is Some(call) &&
        @cfg.call(call) &&
        @cfg.fixed_target(call) == Some(blocks[1].pc) &&
        blocks[1].steps.any(step => step.x87 is Some(_)) &&
        blocks[blocks.length() - 1].pc == call.next
      )
    ) &&
    (
      (budget == 5 && edges is None && calls == 0) ||
      (
        budget == 3 &&
        edges is Some(route) &&
        route.any(e => e.transfer is Return)
      )
    ) {
    // A hot entry need not have any dominant caller. On an open
    // path, the sampled RET is never a constant. Prove both arms
    // independently of the observed continuation and its budget.
    64
  } else if (budget == 2 || budget == 3) &&
    !wide &&
    edges is Some(route) &&
    closed &&
    x87 &&
    calls > 0 &&
    returns {
    if budget == 3 && (graph || calls > 1 || route.length() > 16) {
      // Only this public entry can run the first CALL without
      // executing the preceding latch. Require both destinations
      // before asking for a proof over all retained return arms.
      if graph &&
        blocks.length() <= 48 &&
        blocks[0].steps.last() is Some(call) &&
        @cfg.call(call) &&
        @cfg.fixed_target(call) is Some(target) &&
        call.next != blocks[0].pc &&
        blocks.any(b => b.pc == target) &&
        blocks.any(b => b.pc == call.next) {
        21
      } else {
        18
      }
    } else if !graph && route.length() <= 16 {
      10
    } else {
      0
    }
  } else {
    0
  }
  (mode, facts)
}
