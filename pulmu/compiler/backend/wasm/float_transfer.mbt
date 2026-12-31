// SPDX-License-Identifier: MIT

///|
/// Try a complete direct call before the ordinary group wrapper.
/// Reading a fresh sparse frame is essential for independently callable
/// labels. A guard miss tail-calls the wrapper with its original ABI.
fn Code::transfer_entry(
  parent : Code,
  group : CallGroup,
  body : Array[@cfg.Block],
  segments : Int32,
  source : @ir.Image,
) -> Code? {
  guard !parent.probe_calls.is_empty() else { return None }
  // A shared prefix has exactly one CALL block. Only its second public
  // root can enter that block directly. Other roots (including a
  // single prefixed caller) must execute the prefix in the wrapper.
  let first = if group.prefix.is_empty() {
    0
  } else {
    guard group.aliases.length() >= 2 &&
      group.members.length() == 2 &&
      group.aliases[1] == group.members[0].pc else {
      return None
    }
    2
  }
  let (members, mask, _) = @baseline.prepare_region(
    group.members,
    source,
    None,
    flat_data=true,
  )
  let c = Code::new(
    compact=true,
    paged=true,
    leased=true,
    epoch_global=true,
    relocate=parent.relocate,
    short_access=parent.short_access,
    versioned=parent.versioned,
    shared=parent.shared,
  )
  c.get(BASE)
  c.set(ORIGIN)
  c.get(DATA)
  c.set(EPOCH)
  c.get(SIZE)
  c.set(PARAM)
  c.get(BUDGET)
  c.set(FUEL)
  c.typed = Some(TypedLocals::new(reals=true))
  c.raw(b"\x02\x40")
  c.guard_segments(segments | mask, fallback=true)
  c.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
  let mut found = false
  for i = 0; i + 1 < members.length(); i = i + 2 {
    if @optimize.float_transfer(members[i], body, members[i + 1]) is Some(plan) {
      c.float_leaf(
        plan,
        members[i].pc,
        false,
        None,
        transfer=Some((first + i, group.count)),
      )
      found = true
    }
  }
  guard found else { return None }
  c.sparse = None
  c.op(0x0b)
  c.get(FRAME)
  c.get(ORIGIN)
  c.get(EPOCH)
  c.get(PARAM)
  c.get(BUDGET)
  Some(c)
}
