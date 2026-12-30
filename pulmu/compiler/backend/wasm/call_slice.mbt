// SPDX-License-Identifier: MIT

///|
/// A private group has exactly one entry per body here. A successful
/// edge consumes the full block. Faults can consume less but they
/// cannot reach the next function. Reject all implicit cycles. Even
/// a RET into its own block must leave through the outer dispatcher.
fn fixed_call_piece(b : @cfg.Block, result : Bool) -> Bool {
  guard !b.steps.is_empty() else { return false }
  for i, s in b.steps {
    if s.event is Some(_) ||
      s.barrier ||
      s.nodes.any(n => n is (CommitIf(_, _) | SkipIfZero(_))) ||
      (i + 1 < b.steps.length() && s.branches) {
      return false
    }
  }
  let last = b.steps[b.steps.length() - 1]
  if result {
    @cfg.returns(last)
  } else {
    @cfg.fixed_target(last) is Some(target) && target != b.pc
  }
}

///|
/// Do not change the dispatcher quantum or the maximum time between
/// publications. Variable arms and caller prefixes retain the block
/// checks and the independent epoch check at each dynamic return.
fn CallGroup::plan_slice(g : CallGroup, body : Array[@cfg.Block]) -> Unit {
  guard body is [b] &&
    fixed_call_piece(b, true) &&
    g.prefix.is_empty() &&
    g.aliases.is_empty() else {
    return
  }
  let leaf = b.steps.length()
  for i, part in g.members {
    guard fixed_call_piece(part, false) else { return }
    if (i & 1) == 0 {
      guard @cfg.call(part.steps[part.steps.length() - 1]) &&
        (leaf + part.steps.length() + g.members[i + 1].steps.length()).to_uint64() <=
        @ir.PUBLISH_INTERVAL else {
        return
      }
    }
  }
  g.slice = leaf
}

///|
/// The wrapper checks one total for the complete fast path. For a
/// short user quantum, admit exactly the longest whole-block prefix.
/// A partial final block resumes at its original PC with STOP 24.
/// No execution, debit or state publication occurs in this selector.
fn CallGroup::begin_slice(g : CallGroup, c : Code, part : Int32) -> Bool {
  guard g.slice > 0 else { return false }
  let first = if part < 0 { g.slice } else { g.members[part].steps.length() }
  let linked = part >= 0 && (part & 1) == 0
  let middle = first + g.slice
  let total = if linked {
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
    c.lit(middle.to_uint64())
    c.get(BUDGET)
    c.lit(middle.to_uint64())
    c.raw(b"\x54\x1b")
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
  c.lit((@cfg.fixed_target(site).unwrap() - base) & mask)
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
