// SPDX-License-Identifier: MIT

///|
/// Lift a flat PE32 caller, a leaf and the decoded continuation.
/// All memory addresses and branch decisions are the guest's own.
/// No public label other than the caller can enter the combined path.
pub fn float_transfer(
  caller : @cfg.Block,
  body : Array[@cfg.Block],
  continuation : @cfg.Block,
) -> FloatLeaf? {
  guard caller.steps.last() is Some(call) &&
    @cfg.call(call) &&
    @cfg.fixed_target(call) is Some(target) &&
    call.next == continuation.pc &&
    !continuation.steps.is_empty() &&
    body.length() <= 32 else {
    return None
  }
  let blocks = Map([])
  for b in body {
    if blocks.contains(b.pc) {
      return None
    }
    blocks[b.pc] = b
  }
  guard blocks.get(target) is Some(start) &&
    start.steps.any(s => s.x87 is Some(_)) else {
    return None
  }
  let (g, initial) = begin_leaf(
    blocks,
    true,
    more_paths=true,
    long_calls=true,
    check_ranges=true,
    track_inputs=true,
  )
  // Bound duplication at forks. cycle_step also bounds the total
  // decoded work and each arm to one publication interval.
  fn path(
    pc : UInt64,
    state : LeafState,
    depth : Int32,
    checks : Array[(Int32, Bool)],
  ) -> LeafFlow? {
    guard depth < 20 &&
      g.blocks.get(pc) is Some(b) &&
      b.steps.last() is Some(last) &&
      !@cfg.call(last) &&
      g.cycle_step(state, b, checks) else {
      return None
    }
    if @cfg.returns(last) {
      // Only forward RET if the lifted store/load chain supplies
      // exactly the return address of this CALL.
      guard state.regs[@ir.PC] == g.v.add(CodeAddress(continuation.pc)) &&
        g.exits.length() < 12 &&
        g.cycle_step(state, continuation, checks) &&
        state.stack.height == 0 &&
        !state.rounded else {
        return None
      }
      return Some(Guarded(checks, g.finish_path(state)))
    }
    if @cfg.fixed_target(last) is Some(next) {
      return path(next, state, depth + 1, checks)
    }
    let id = state.regs[@ir.PC]
    guard @cfg.two_targets(b) &&
      id >= @ir.SLOTS &&
      g.v.nodes[id - @ir.SLOTS] is Select(flag, a, z) &&
      a >= @ir.SLOTS &&
      z >= @ir.SLOTS &&
      g.v.nodes[a - @ir.SLOTS] is CodeAddress(left) &&
      g.v.nodes[z - @ir.SLOTS] is CodeAddress(right) &&
      path(left, state.fork(), depth + 1, []) is Some(yes) &&
      path(right, state, depth + 1, []) is Some(no) else {
      return None
    }
    // A conditional jump only observes whether its predicate is zero.
    // Peel inversions without changing the two already built arms.
    let mut predicate = flag
    let mut invert = false
    while predicate >= @ir.SLOTS {
      match g.v.nodes[predicate - @ir.SLOTS] {
        Bin(Eq, a, b) if g.v.constant(b) == Some(0UL) => predicate = a
        Bin(Xor, a, b) if g.v.constant(b) == Some(1UL) && g.v.bits(a).may <= 1UL =>
          predicate = a
        _ => break
      }
      invert = !invert
    }
    Some(
      Guarded(
        checks,
        if invert {
          Fork(predicate, no, yes)
        } else {
          Fork(predicate, yes, no)
        },
      ),
    )
  }
  let guards = []
  guard g.cycle_step(initial, caller, guards) &&
    path(target, initial, 0, guards) is Some(flow) &&
    g.comparisons > 0 &&
    g.exits.length() >= 2 &&
    g.finish_leaf(flow, None, lazy_spans=true, reuse=1) is Some(plan) else {
    return None
  }
  // Coalesce stamps inside this invocation only. There is no backedge
  // across which page translations or input values could stay live.
  Some({
    ..plan,
    resident_pages: true,
    share_stamps: true,
    written: leaf_writes(g.spans, plan.outputs),
    limits: g.leaf_bounds(weighted=true),
  })
}
