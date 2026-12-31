// SPDX-License-Identifier: MIT

///|
/// A verified trace gives the primary route. Follow alternate successors
/// only through its existing private labels. A shared callee can have
/// several continuations. Keep the return address of this call site.
fn cycle_routes(
  blocks : Array[@cfg.Block],
  primary : Array[Int32],
  limit : Int32,
  caller_latch~ : Bool = false,
) -> Array[Array[Int32]] {
  // A weighted component has no distinguished linear trace. Its
  // stack starts with an unknown continuation. Each such return
  // must have one observed target and is guarded during lifting.
  let component = primary.is_empty()
  let only = if component { [] } else { [primary] }
  if limit <= 1 || primary.length() == blocks.length() {
    return only
  }
  let labels = Map([])
  for i, b in blocks {
    if b.steps.is_empty() || labels.contains(b.pc) {
      return only
    }
    labels[b.pc] = i
  }
  let latch = if component {
    0UL
  } else {
    let tail = blocks[primary[primary.length() - 1]].steps
    tail[tail.length() - 1].next
  }
  let choices : Array[(Int32, Array[Int32])] = []
  let latches : Array[(Int32, Array[Int32])] = []
  let extended = limit > 3
  let mut left = if extended { 384 } else { 128 }
  let step_limit = if extended { 384 } else { 128 }
  let block_limit = if extended { 48 } else { 24 }
  fn visit(
    i : Int32,
    path : Array[Int32],
    stack : Array[UInt64],
    spent : Int32,
    seen : Array[(Int32, UInt64?)],
  ) -> Unit {
    // A repeated nested call to the same function can be acyclic.
    // Key a visit by both its private label and actual continuation.
    let key = (i, if extended { stack.last() } else { None })
    guard left > 0 && path.length() < block_limit && !seen.contains(key) else {
      return
    }
    let visited = seen.copy()
    visited.push(key)
    left -= 1
    let b = blocks[i]
    let count = spent + b.steps.length()
    guard count <= step_limit else { return }
    let last = b.steps[b.steps.length() - 1]
    let trail = path.copy()
    trail.push(i)
    let pending = stack.copy()
    fn follow(pc : UInt64) -> Unit {
      if labels.get(pc) is Some(j) {
        if j != 0 {
          visit(j, trail, pending, count, visited)
        } else if caller_latch &&
          component &&
          pending.is_empty() &&
          !@cfg.returns(last) &&
          !@cfg.call(last) &&
          trail.any(at => blocks[at].steps.last() is Some(s) && @cfg.call(s)) {
          // Entry before CALL. At this backedge the callee has already
          // returned, and the caller has prepared its next invocation.
          latches.push((count, trail))
        }
      }
    }
    if @cfg.call(last) {
      guard @cfg.fixed_target(last) is Some(next) && b.successors.contains(next) else {
        return
      }
      if next == blocks[0].pc {
        if pending.is_empty() &&
          (component || last.next == latch) &&
          trail != primary {
          choices.push((count, trail))
        }
      } else if pending.length() < 3 {
        pending.push(last.next)
        follow(next)
      }
    } else if @cfg.returns(last) {
      let continuation = match pending.pop() {
        Some(pc) => if b.successors.contains(pc) { Some(pc) } else { None }
        None => if component && b.successors is [pc] { Some(pc) } else { None }
      }
      if continuation is Some(pc) {
        if component && pc == blocks[0].pc && pending.is_empty() {
          choices.push((count, trail))
        } else {
          follow(pc)
        }
      }
    } else if @cfg.two_targets(b) {
      // Explore both literal paths, without executing either one.
      follow(b.successors[1])
      follow(b.successors[0])
    } else if b.successors is [next] {
      follow(next)
    }
  }
  visit(0, [], if component { [] } else { [latch] }, 0, [])
  // Preserve the existing graph when a return already closes the loop.
  if choices.is_empty() {
    choices.append(latches)
  }
  // Limit additional compilation to the shortest verified alternatives.
  while only.length() < limit {
    let mut best = None
    let mut cost = step_limit + 1
    for choice in choices {
      let (n, path) = choice
      if n < cost && !only.contains(path) {
        best = Some(path)
        cost = n
      }
    }
    guard best is Some(path) else { break }
    only.push(path)
  }
  only
}

///|
fn LeafBuilder::cycle_step(
  g : LeafBuilder,
  state : LeafState,
  block : @cfg.Block,
  guards : Array[(Int32, Bool)],
) -> Bool {
  state.count += block.steps.length()
  g.visits += block.steps.length()
  guard state.count <= 384 && g.visits <= 2048 else { return false }
  for op in block.steps {
    guard op.event is None && !op.barrier else { return false }
    if op.x87 is Some((kind, opcode)) {
      guard !op.branches &&
        g.floating(
          state,
          op,
          kind,
          opcode,
          checks=if g.more_paths { Some(guards) } else { None },
        ) else {
        return false
      }
    } else if !g.integer(state, op, stack_writes=true) {
      return false
    }
  }
  true
}

///|
/// Keep the state before a split and each branch's distinct reaching
/// definitions through the join. Only guards on the selected path
/// have to hold. Stores and popped cells merge at a single commit.
fn LeafBuilder::cycle_path(
  g : LeafBuilder,
  blocks : Array[@cfg.Block],
  paths : Array[Array[Int32]],
  pos : Int32,
  state : LeafState,
  guards : Array[(Int32, Bool)],
  prune : Bool,
  finish : UInt64,
) -> LeafFlow? {
  let route = paths[0]
  // A path ending in a conditional branch can take its backedge
  // before a sibling path executes another block.
  fn successor(path : Array[Int32], i : Int32) -> UInt64 {
    if i + 1 < path.length() {
      blocks[path[i + 1]].pc
    } else {
      finish
    }
  }
  for i in pos..<route.length() {
    let b = blocks[route[i]]
    guard b.steps.last() is Some(last) && g.cycle_step(state, b, guards) else {
      return None
    }
    let next = successor(route, i)
    if @cfg.returns(last) {
      // The first return word is a real input. A nested CALL can
      // forward its value only through a complete unaliased store.
      let actual = state.regs[@ir.PC]
      let expected = g.v.add(CodeAddress(next))
      if actual != expected {
        guards.push((g.v.binary(Eq, actual, expected), true))
      }
    } else if @cfg.two_targets(b) {
      guard b.successors.contains(next) else { return None }
      guard g.condition(state) is Some(flag) else {
        // An inlined return can decide a later test in the caller.
        // Filter only on a proven PC, never on the branch samples.
        // A dead continuation need not reject this entire path set.
        if prune && paths.length() > 1 {
          let actual = state.regs[@ir.PC]
          guard actual >= @ir.SLOTS &&
            g.v.nodes[actual - @ir.SLOTS] is CodeAddress(target) &&
            b.successors.contains(target) else {
            return None
          }
          let active = paths.filter(path => successor(path, i) == target)
          guard !active.is_empty() else { return None }
          if active.length() != paths.length() {
            return g.cycle_path(
              blocks,
              active,
              i + 1,
              state,
              guards,
              prune,
              finish,
            )
          }
        }
        // A known return value may have folded the caller's branch.
        guard state.regs[@ir.PC] == g.v.add(CodeAddress(next)) &&
          paths.all(path => successor(path, i) == next) else {
          return None
        }
        continue
      }
      if paths.length() > 1 {
        let yes = []
        let no = []
        for path in paths {
          let pc = successor(path, i)
          if b.successors[0] == pc {
            yes.push(path)
          } else if b.successors[1] == pc {
            no.push(path)
          } else {
            return None
          }
        }
        if !yes.is_empty() && !no.is_empty() {
          let y = []
          let n = []
          guard g.cycle_path(blocks, yes, i + 1, state.fork(), y, prune, finish)
            is Some(a) &&
            g.cycle_path(blocks, no, i + 1, state, n, prune, finish) is Some(z) else {
            return None
          }
          // An identical SSA condition and sense on both successors
          // depends only on reads required by both. Keep the Guarded
          // boundaries, even when empty, to open branch-local pages.
          if g.checked is Some(_) {
            let both = y.filter(pair => n.contains(pair))
            if !both.is_empty() {
              for pair in both {
                if !guards.contains(pair) {
                  guards.push(pair)
                }
              }
              return Some(
                Fork(
                  flag,
                  Guarded(y.filter(pair => !both.contains(pair)), a),
                  Guarded(n.filter(pair => !both.contains(pair)), z),
                ),
              )
            }
          }
          return Some(Fork(flag, Guarded(y, a), Guarded(n, z)))
        }
      }
      guards.push((flag, b.successors[0] == next))
    } else {
      guard @cfg.fixed_target(last) == Some(next) ||
        (!last.branches && last.next == next) else {
        return None
      }
    }
  }
  guard paths.length() == 1 &&
    state.stack.height == 0 &&
    !state.rounded &&
    !state.stores.is_empty() else {
    return None
  }
  Some(g.finish_path(state))
}

///|
/// Lift complete trips through a verified PE32 call loop. The recorded
/// path supplies a budget and candidate edges, never the actual branch
/// results. Rebuild a smaller graph if an alternate isn't representable.
pub fn float_cycle(
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
  limit~ : Int32 = 1,
  commit_at_ret~ : Bool = false,
  automatic~ : Bool = false,
) -> FloatLeaf? {
  // Change the commit boundary independently of the arithmetic
  // policy. Its fallback must be identical to the ranged cycle.
  let policy = match limit {
    16 => 13
    21 => 20
    _ => limit
  }
  if limit >= 16 &&
    !blocks.is_empty() &&
    blocks[0].root &&
    blocks.length() <= 48 &&
    (edges.is_empty() || edges.last() is Some({ transfer: Return, .. })) &&
    blocks.any(b => b.steps.any(s => s.x87 is Some(_))) &&
    blocks.any(b => b.steps.last() is Some(s) && @cfg.call(s)) &&
    blocks.any(b => b.steps.last() is Some(s) && @cfg.returns(s)) {
    // Search up to the normal call-loop limit when the inlined
    // return can eliminate impossible continuations. Use only eight
    // alternatives for the original bounded comparison.
    let choices = cycle_routes(
      blocks,
      [],
      if limit >= 18 {
        20
      } else {
        8
      },
      caller_latch=limit >= 18,
    )
    if (limit == 21 || (limit == 18 && commit_at_ret)) &&
      edges.is_empty() &&
      returning_cycle(blocks, choices, policy) is Some(plan) {
      return Some(plan)
    }
    return lift_cycles(blocks, choices, policy, automatic~)
  }
  guard !edges.is_empty() &&
    edges.length() <= blocks.length() &&
    edges.length() <= 16 &&
    blocks[0].root else {
    return None
  }
  let entry = blocks[0].pc
  let mut returns = 0
  let mut retired = 0
  let primary = []
  for i, edge in edges {
    let b = blocks[i]
    let next = if i + 1 < edges.length() { blocks[i + 1].pc } else { entry }
    retired += b.steps.length()
    guard edge.retired == retired &&
      edge.expected == next &&
      b.steps.last() is Some(last) else {
      return None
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
        returns += 1
      }
      Conditional => {
        guard @cfg.two_targets(b) && b.successors.contains(next) else {
          return None
        }
      }
      Exit => return None
    }
    primary.push(i)
  }
  guard returns > 0 &&
    blocks[edges.length() - 1].steps.last() is Some(last) &&
    @cfg.call(last) else {
    return None
  }
  let count = match limit {
    4 => 3
    5 => 7
    6
    | 7
    | 8
    | 9
    | 10
    | 11
    | 12
    | 13
    | 14
    | 15
    | 16
    | 17
    | 18
    | 19
    | 20
    | 21
    | 22 => 20
    _ => limit.min(3)
  }
  let paths = cycle_routes(blocks, primary, count)
  lift_cycles(blocks, paths, policy, automatic~)
}

///|
/// Start at the public CALL block, but commit at the callee's RET.
/// The first invocation already has the next node in registers. On
/// later trips the ordinary caller prefix computes it before the CALL.
/// This leaves an exact continuation even when the next branch exits.
fn returning_cycle(
  blocks : Array[@cfg.Block],
  routes : Array[Array[Int32]],
  policy : Int32,
) -> FloatLeaf? {
  guard !routes.is_empty() &&
    blocks[0].steps.last() is Some(call) &&
    @cfg.call(call) &&
    @cfg.fixed_target(call) is Some(target) &&
    call.next != blocks[0].pc else {
    return None
  }
  let arms : Array[Array[Int32]] = []
  for path in routes {
    guard path.length() >= 3 && path[0] == 0 && blocks[path[1]].pc == target else {
      return None
    }
    let mut depth = 1
    let inside = []
    for i = 1; i < path.length(); i = i + 1 {
      guard blocks[path[i]].steps.last() is Some(last) else { return None }
      inside.push(path[i])
      if @cfg.call(last) {
        depth += 1
      }
      if @cfg.returns(last) {
        depth -= 1
        if depth == 0 {
          guard i + 1 < path.length() && blocks[path[i + 1]].pc == call.next else {
            return None
          }
          break
        }
      }
    }
    guard depth == 0 else { return None }
    if !arms.contains(inside) {
      arms.push(inside)
    }
  }
  // One bounded attempt. The ordinary cycle remains available if
  // the continuation is not a single prefix or a mergeable diamond.
  let (g, state) = begin_leaf(Map([]), true, more_paths=true, long_calls=true)
  guard g.prefix(state, blocks, target) is Some(prefix) &&
    prefix.return_pc == call.next &&
    g.cycle_path(blocks, arms, 0, state, prefix.guards, true, call.next)
    is Some(flow) &&
    g.comparisons > 0 else {
    return None
  }
  g.finish_leaf(flow, Some(prefix), lazy_spans=true, reuse=policy - 6)
}

///|
fn lift_cycles(
  blocks : Array[@cfg.Block],
  paths : Array[Array[Int32]],
  limit : Int32,
  automatic~ : Bool,
) -> FloatLeaf? {
  let entry = blocks[0].pc
  while !paths.is_empty() {
    let (g, state) = begin_leaf(
      Map([]),
      true,
      more_paths=limit >= 3,
      long_calls=limit >= 5,
      track_inputs=limit == 15,
      check_ranges=automatic && limit == 18,
    )
    let guards = []
    if g.cycle_path(blocks, paths, 0, state, guards, limit >= 18, entry)
      is Some(flow) &&
      g.comparisons > 0 &&
      g.finish_leaf(
        flow,
        Some({ guards, extra: -1, return_pc: entry, }),
        lazy_spans=limit >= 4,
        reuse=limit - 6,
      )
      is Some(plan) {
      if automatic && limit == 18 {
        // Keep the forced passes independent for differential replay.
        // A failed backwards proof retains the original input checks.
        return Some({
          ..plan,
          limits: g.leaf_bounds(weighted=true),
          defer_flags: true,
          hold_stack: true,
          range_writer: g.range_writer(plan.pinned_spans),
        })
      }
      return Some(plan)
    }
    ignore(paths.pop())
  }
  None
}
