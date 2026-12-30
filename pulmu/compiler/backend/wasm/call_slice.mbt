// SPDX-License-Identifier: MIT

///|
/// A straight-line chunk has a known debit if it finishes. Reject
/// instructions that suspend or jump out before the end. Only a
/// checked callee can publish a partial x87 result as a side exit.
fn fixed_debit(b : @cfg.Block, fp_exit~ : Bool = false) -> Bool {
  guard !b.steps.is_empty() else { return false }
  for i, s in b.steps {
    if s.event is Some(_) ||
      s.barrier ||
      s.nodes.any(n => {
        match n {
          SkipIfZero(_, _) => true
          CommitIf(_, writes) => !fp_exit || !writes.any(w => w.0 == @ir.FSW)
          _ => false
        }
      }) ||
      (i + 1 < b.steps.length() && s.branches) {
      return false
    }
  }
  true
}

///|
fn fixed_call_piece(b : @cfg.Block, result : Bool) -> Bool {
  guard fixed_debit(b) else { return false }
  let last = b.steps[b.steps.length() - 1]
  if result {
    @cfg.returns(last)
  } else {
    @cfg.fixed_target(last) is Some(target) && target != b.pc
  }
}

///|
/// The lower bound pays for the cheapest complete suffix. A longer
/// arm needs its own check only at its first unpaid destination.
/// The upper bound limits the entire chain between publications.
priv struct CallCredit {
  shortest : Int32
  longest : Int32
  guards : Map[UInt64, Int32]
}

///|
fn call_credit(body : Array[@cfg.Block]) -> CallCredit? {
  guard body.length() > 1 && body.length() <= 20 else { return None }
  let nodes = Map([])
  for b in body {
    guard fixed_debit(b, fp_exit=true) && !nodes.contains(b.pc) else {
      return None
    }
    let last = b.steps[b.steps.length() - 1]
    if @cfg.returns(last) {
      guard b.successors.is_empty() else { return None }
    } else {
      guard !@cfg.call(last) &&
        (
          @cfg.two_targets(b) ||
          (
            @cfg.fixed_target(last) is Some(pc) &&
            b.successors is [next] &&
            pc == next
          )
        ) else {
        return None
      }
    }
    nodes[b.pc] = b
  }
  let costs : Map[UInt64, (Int32, Int32)] = Map([])
  fn visit(pc : UInt64) -> (Int32, Int32)? {
    if costs.get(pc) is Some(span) {
      // The zero marker is present only while walking this path.
      return if span.0 == 0 { None } else { Some(span) }
    }
    guard nodes.get(pc) is Some(b) else { return None }
    costs[pc] = (0, 0)
    let mut lo = 0
    let mut hi = 0
    for i, next in b.successors {
      // A missing block is an explicit side exit, before that block.
      let child = if nodes.contains(next) {
        guard visit(next) is Some(span) else { return None }
        span
      } else {
        (0, 0)
      }
      lo = if i == 0 { child.0 } else { lo.min(child.0) }
      hi = hi.max(child.1)
    }
    let n = b.steps.length()
    let cost = (lo + n, hi + n)
    costs[pc] = cost
    Some(cost)
  }
  guard visit(body[0].pc) is Some((shortest, longest)) &&
    costs.length() == body.length() else {
    return None
  }
  let guards = Map([])
  if shortest != longest {
    for b in body {
      let paid = costs[b.pc].0 - b.steps.length()
      for next in b.successors {
        if costs.get(next) is Some((need, _)) && need > paid {
          // A join must work even for the least generous predecessor.
          guards[next] = need
        }
      }
    }
  }
  Some({ shortest, longest, guards, })
}

///|
/// No change to the dispatcher quantum, stripe lifetime, or generation
/// checks on dynamic transfers. A modified return cannot re-enter a
/// private label using credit granted to the original invocation.
fn CallGroup::plan_slice(g : CallGroup, body : Array[@cfg.Block]) -> Unit {
  guard !g.chain && g.aliases.is_empty() && g.expanded is None else { return }
  let credit = if body is [b] && fixed_call_piece(b, true) {
    let n = b.steps.length()
    CallCredit::{ shortest: n, longest: n, guards: Map([]), }
  } else {
    guard call_credit(body) is Some(plan) else { return }
    plan
  }
  // After an arbitrary caller prefix, the public budget no longer
  // describes the amount left at CALL. Likewise, a dynamic consumer
  // may loop back to itself. Keep both pieces fully checked and pay
  // only for the callee DAG, at its real entry with the remaining
  // fuel. Independent and linked entries share that same first test.
  if !g.prefix.is_empty() ||
    g.members.any(b => @cfg.returns(b.steps[b.steps.length() - 1])) {
    if body.length() > 1 && credit.longest.to_uint64() <= @ir.PUBLISH_INTERVAL {
      credit.guards[body[0].pc] = credit.shortest
      g.extra_guards = Some(credit.guards)
    }
    return
  }
  for i, part in g.members {
    guard fixed_debit(part) else { return }
    let last = part.steps[part.steps.length() - 1]
    if (i & 1) == 0 {
      guard @cfg.call(last) &&
        (g.indirect is Some(_) || @cfg.fixed_target(last) is Some(_)) &&
        (credit.longest + part.steps.length() + g.members[i + 1].steps.length()).to_uint64() <=
        @ir.PUBLISH_INTERVAL else {
        return
      }
    } else {
      guard !@cfg.call(last) &&
        !part.successors.contains(part.pc) &&
        (@cfg.fixed_target(last) is Some(_) || @cfg.two_targets(part)) else {
        return
      }
    }
  }
  g.slice = credit.shortest
  if credit.shortest != credit.longest {
    g.extra_guards = Some(credit.guards)
  }
}

///|
/// Variable-length paths can consume some of the consumer's credit.
/// Check its exact budget normally after the callee has returned.
fn CallGroup::prepaid(g : CallGroup) -> Bool {
  if g.slice == 0 {
    g.current < 0 && g.extra_guards is Some(_)
  } else {
    g.extra_guards is None || g.current < 0 || (g.current & 1) == 0
  }
}

///|
/// The wrapper checks one total for the complete fast path. For a
/// short user quantum, admit exactly the longest whole-block prefix.
/// A partial final block resumes at its original PC with STOP 24.
/// No execution, debit or state publication occurs in this selector.
fn CallGroup::begin_slice(g : CallGroup, c : Code, part : Int32) -> Bool {
  guard g.slice > 0 else { return false }
  let variable = g.extra_guards is Some(_)
  guard !variable || part < 0 || (part & 1) == 0 else { return false }
  let first = if part < 0 { g.slice } else { g.members[part].steps.length() }
  let linked = part >= 0 && (part & 1) == 0
  let middle = first + g.slice
  let total = if linked && variable {
    middle
  } else if linked {
    middle + g.members[part + 1].steps.length()
  } else {
    first
  }
  if linked {
    c.get(BUDGET)
    c.set(SIZE)
  }
  c.get(BUDGET)
  c.lit(total.to_uint64())
  c.raw(b"\x54\x04\x40")
  if linked {
    c.get(BUDGET)
    c.lit(first.to_uint64())
    c.raw(b"\x54\x04\x40")
  }
  c.get(FRAME)
  c.lit(24UL)
  c.mem(0x37, 3, @ir.SLOTS * 8)
  c.get(FRAME)
  c.lit(0UL)
  c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
  c.raw(b"\x42\x00\x0f\x0b")
  if linked {
    c.lit(first.to_uint64())
    if !variable {
      c.lit(middle.to_uint64())
      c.get(BUDGET)
      c.lit(middle.to_uint64())
      c.raw(b"\x54\x1b")
    }
    c.set(BUDGET)
    c.op(0x0b)
  }
  linked
}

///|
/// The return count remains on the operand stack. Only exhaustion of
/// a shortened slice requests replay. A real fault or a changed epoch
/// from a shorter prefix always wins.
fn CallGroup::finish_slice(
  g : CallGroup,
  c : Code,
  part : Int32,
  base : UInt64,
  wide : Bool,
) -> Unit {
  c.get(SIZE)
  c.get(BUDGET)
  c.raw(b"\x52\x04\x40")
  c.get(FRAME)
  c.mem(0x29, 3, @ir.SLOTS * 8)
  c.raw(b"\x50\x04\x40")
  // Artificial exhaustion cannot defer a generation change or
  // redirect a changed RET into a short-budget retry of our consumer.
  let caller = g.members[part]
  let site = caller.steps[caller.steps.length() - 1]
  c.get(FRAME)
  c.lit(9UL)
  c.lit(24UL)
  c.lit(1UL)
  c.get(FRAME)
  c.mem(0x29, 3, @ir.PC * 8)
  c.get(BASE)
  c.op(0x7d)
  if !wide {
    c.raw(b"\xa7\xad")
  }
  let mask = if wide { 0xffffffffffffffffUL } else { 0xffffffffUL }
  let target = match g.indirect {
    Some(pc) => pc
    None => @cfg.fixed_target(site).unwrap()
  }
  c.lit((target - base) & mask)
  c.lit((site.next - base) & mask)
  c.get(BUDGET)
  c.lit(caller.steps.length().to_uint64())
  c.raw(b"\x51\x1b\x51\x1b")
  c.raw(b"\x23\x00\xfe\x11\x03\x00")
  c.get(DATA)
  c.raw(b"\x52\x1b")
  c.mem(0x37, 3, @ir.SLOTS * 8)
  c.raw(b"\x0b\x0b")
}

///|
/// A committed direct CALL to an external label goes straight to
/// group_edge. Keep the last atomic epoch load there after all frame
/// and lock writes. Never defer an internal or indirect transition.
fn CallGroup::final_epoch(
  g : CallGroup,
  b : @cfg.Block,
  labels : Map[UInt64, Int32],
) -> Bool {
  let i = g.current
  guard g.mode >= 12 && i >= 0 && (i & 1) == 0 && g.members[i].pc == b.pc else {
    return false
  }
  let last = b.steps[b.steps.length() - 1]
  @cfg.call(last) &&
  @cfg.fixed_target(last) is Some(target) &&
  target - (b.pc & 0xfffffffffffff000UL) >= 4096UL &&
  !labels.contains(target)
}
