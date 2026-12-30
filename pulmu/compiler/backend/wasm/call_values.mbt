// SPDX-License-Identifier: MIT

///|
/// The public wrapper and dispatcher retain their five-word ABI.
/// The fixed comparison passes a GPR and SP and returns retired,
/// SP and the accumulator. The live policy computes a signature for
/// the shared callee and a separate one for each continuation.
priv enum CallRole {
  Ordinary
  Sender(Int32)
  Recipient(Int32)
  Consumer
  Sending(CallSignature)
  Private(CallSignature)
}

///|
fn Code::private_entry(c : Code) -> Bool {
  c.role is (Recipient(_) | Consumer | Private(_))
}

///|
/// Slots with a private home may not fall back to a stale frame cell
/// in a sparse cold arm or in the independent floating-point prelude.
fn Code::forwarded(c : Code, slot : Int32) -> Bool {
  match c.role {
    Ordinary => false
    Sending(sig) => sig.takes(slot) || sig.kept.contains(slot)
    Private(sig) if sig.relay is Some(edge) =>
      sig.takes(slot) || (slot < @ir.PC && (edge.inner & (1 << slot)) != 0)
    Private(sig) => sig.takes(slot) || sig.gives(slot)
    Sender(reg) => slot == @ir.SP || slot == reg
    Recipient(reg) => slot == @ir.SP || slot == reg || slot == 0
    Consumer => slot == @ir.SP || slot == 0
  }
}

///|
/// The compiler only needs to find an opportunity. Every chosen value
/// is still loaded at public entries, and preserved on every side exit.
fn CallGroup::pick_argument(
  group : CallGroup,
  body : Array[@cfg.Block],
) -> Unit {
  let produced = FixedArray::make(16, false)
  for i, caller in group.members {
    if (i & 1) != 0 {
      continue
    }
    for step in caller.steps {
      for (slot, _) in step.writes {
        if slot > 0 && slot < 16 && slot != @ir.SP {
          produced[slot] = true
        }
      }
    }
  }
  // The first straight-line use must precede any definition. Other
  // incoming arguments retain the normal frame ABI.
  for step in body[0].steps {
    step.each_input(slot => {
      if group.argument < 0 && slot > 0 && slot < 16 && produced[slot] {
        group.argument = slot
      }
    })
    if group.argument >= 0 {
      return
    }
    for (slot, _) in step.writes {
      if slot > 0 && slot < 16 {
        produced[slot] = false
      }
    }
  }
}

///|
fn CallGroup::role(group : CallGroup) -> CallRole {
  if group.expanding() {
    return Ordinary
  }
  if group.mode >= 5 {
    if group.current >= 0 &&
      (group.current & 1) == 0 &&
      !(group.chain && group.current == 0) {
      Sending(group.callee())
    } else {
      Private(group.signature(group.current))
    }
  } else if group.mode != 4 {
    Ordinary
  } else if group.current < 0 {
    Recipient(group.argument)
  } else if (group.current & 1) == 0 {
    Sender(group.argument)
  } else {
    Consumer
  }
}

///|
fn Code::private_inputs(c : Code) -> Unit {
  if c.role is Private(sig) {
    c.live_inputs(sig)
    return
  }
  guard c.private_entry() else { return }
  // The additional parameter has physical index 5. Read both inputs
  // before SIZE becomes the store tag and before any segment guard.
  c.raw(b"\x20\x05")
  c.set(VALUE + @ir.SP)
  let slot = match c.role {
    Recipient(reg) => {
      // The incoming accumulator survives a fault before its first
      // definition, including a failed arithmetic prelude.
      c.get(FRAME)
      c.mem(0x29, 3, 0)
      c.set(VALUE)
      reg
    }
    _ => 0
  }
  if slot >= 0 {
    c.get(SIZE)
    c.set(VALUE + slot)
  }
}

///|
/// A private exit already has its retired count on the operand stack.
/// A continuation commits once, including on a pre-instruction failure.
/// A callee leaves responsibility for its results with the caller.
fn Code::private_results(c : Code) -> Unit {
  match c.role {
    Private(sig) => c.live_results(sig)
    Recipient(reg) => {
      if reg >= 0 {
        c.save(reg, VALUE + reg)
      }
      c.get(VALUE + @ir.SP)
      c.get(VALUE)
    }
    Consumer => {
      c.save(@ir.SP, VALUE + @ir.SP)
      c.save(0, VALUE)
    }
    _ => ()
  }
}
