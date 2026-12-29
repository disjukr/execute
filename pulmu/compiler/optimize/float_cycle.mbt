// SPDX-License-Identifier: MIT

///|
/// Lift one complete trip, including the callers' loop latch and the
/// next CALL. The observed edges select the instructions, never the
/// actual branch results or return addresses. A mismatch discards the
/// tentative stores and continues at the original, precise loop head.
pub fn float_cycle(
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
) -> FloatLeaf? {
  guard !edges.is_empty() &&
    edges.length() <= blocks.length() &&
    edges.length() <= 16 &&
    blocks[0].root else {
    return None
  }
  let entry = blocks[0].pc
  let (g, state) = begin_leaf(Map([]), true)
  let guards = []
  let mut returns = 0
  for i, edge in edges {
    let b = blocks[i]
    let next = if i + 1 < edges.length() { blocks[i + 1].pc } else { entry }
    guard edge.expected == next && b.steps.last() is Some(last) else {
      return None
    }
    state.count += b.steps.length()
    guard state.count == edge.retired && state.count <= 128 else { return None }
    for op in b.steps {
      guard op.event is None && !op.barrier else { return None }
      if op.x87 is Some((kind, opcode)) {
        guard !op.branches && g.floating(state, op, kind, opcode) else {
          return None
        }
      } else if !g.integer(state, op, stack_writes=true) {
        return None
      }
    }
    match edge.transfer {
      Direct => {
        guard @cfg.fixed_target(last) == Some(next) ||
          (!last.branches && last.next == next) else {
          return None
        }
      }
      Return => {
        guard @cfg.returns(last) else { return None }
        // A matching push normally folds away this guard. The initial
        // return word is a real input and can have been overwritten.
        let actual = state.regs[@ir.PC]
        let expected = g.v.add(CodeAddress(next))
        if actual != expected {
          guards.push((g.v.binary(Eq, actual, expected), true))
        }
        returns += 1
      }
      Conditional => {
        guard @cfg.two_targets(b) &&
          b.successors.contains(next) &&
          g.condition(state) is Some(flag) else {
          return None
        }
        guards.push((flag, b.successors[0] == next))
      }
      Exit => return None
    }
  }
  guard returns > 0 &&
    g.comparisons > 0 &&
    state.stack.height == 0 &&
    !state.rounded &&
    !state.stores.is_empty() &&
    blocks[edges.length() - 1].steps.last() is Some(last) &&
    @cfg.call(last) else {
    return None
  }
  let arm = g.finish_path(state)
  g.finish_leaf(arm, Some({ guards, extra: -1, return_pc: entry, }))
}
