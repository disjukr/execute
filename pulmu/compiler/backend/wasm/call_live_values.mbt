// SPDX-License-Identifier: MIT

///|
/// Reserve physical parameter 3 for the first scalar, followed by
/// the budget at 4. Additional parameters precede all compact locals.
/// An empty signature retains the normal reserved label word.
fn CallRole::parameters(role : CallRole) -> Int32 {
  match role {
    Recipient(_) | Consumer => 6
    Private(sig) =>
      4 + sig.inputs.length().max(1) + sig.args.length() + sig.extra_args()
    _ => 5
  }
}

///|
fn Code::call_type(c : Code, sig : CallSignature) -> Unit {
  c.op(0x60)
  c.uint(Private(sig).parameters())
  for _ in 0..<(4 + sig.inputs.length().max(1)) {
    c.op(0x7e)
  }
  for lane in sig.args {
    c.op(lane.kind)
  }
  for _ in 0..<sig.extra_args() {
    c.op(0x7e)
  }
  c.uint(1 + sig.scalar_returns() + sig.returns.length())
  for _ in 0..<(1 + sig.scalar_returns()) {
    c.op(0x7e)
  }
  for lane in sig.returns {
    c.op(lane.kind)
  }
}

///|
fn Code::live_inputs(c : Code, sig : CallSignature) -> Unit {
  for i, slot in sig.inputs {
    c.with_index(0x20, if i == 0 { 3 } else { 4 + i })
    c.set(VALUE + slot)
  }
  let base = 4 + sig.inputs.length().max(1)
  for i, lane in sig.args {
    c.with_index(0x20, base + i)
    c.unpack_lane(lane, slot => c.set(VALUE + slot))
  }
  if sig.word is Some(_) {
    c.with_index(0x20, base + sig.args.length())
    c.set(WORD_IN)
    c.with_index(0x20, base + sig.args.length() + 1)
    c.set(WORD_VALUE)
  }
  if sig.page is Some(_) {
    c.with_index(0x20, c.role.parameters() - 1)
    c.set(MAP_IN)
    c.get(VALUE + @ir.SP)
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.set(MAP_GUEST)
  }
  if sig.relay is Some(relay) {
    return c.relay_inputs(sig, relay)
  }
  // A short slice or segment guard can precede the first write.
  // This old value is a recovery input only. Initialize it *before*
  // the independent arithmetic prelude, even when the hot path is
  // guaranteed to replace it.
  sig.each_result((_, slot) => {
    if !sig.takes(slot) {
      c.get(FRAME)
      c.mem(0x29, 3, slot * 8)
      c.set(VALUE + slot)
    }
  })
}

///|
fn Code::live_results(c : Code, sig : CallSignature) -> Unit {
  if sig.relay is Some(relay) {
    for i in 0..<sig.return_words() {
      c.with_index(0x20, relay.base + i)
    }
    return
  }
  sig.each_argument(slot => {
    if !sig.gives(slot) && !sig.kept.contains(slot) {
      c.save(slot, VALUE + slot)
    }
  })
  for slot in sig.results {
    c.get(VALUE + slot)
  }
  if sig.returns_stop() {
    c.get(STOP)
  }
  if sig.delayed is Some(flags) {
    c.get(FLAG_TAG)
    for i in 0..<flags.captures {
      c.get(FLAG_COPY + i)
    }
  }
  if !sig.outputs.is_empty() {
    c.get(WORD_HOST)
    c.get(WORD_BITS)
  }
  if !sig.rets.is_empty() {
    c.get(MAP_OUT)
  }
  for lane in sig.returns {
    c.pack_lane(lane, slot => c.get(VALUE + slot))
  }
}

///|
/// Keep multi-value returns in dedicated locals. Sender slots can
/// be sparse or still hold the value required when the CALL fails.
/// Never let that allocation policy cause a premature frame store.
fn Code::collect_results(c : Code, sig : CallSignature) -> Int32 {
  let base = c.next_local
  c.next_local += sig.return_words()
  c.take_results(sig, base)
  base
}

///|
fn Code::publish_results(
  c : Code,
  sig : CallSignature,
  base : Int32,
  except : CallSignature?,
) -> Unit {
  sig.each_result((i, slot) => {
    if !(except is Some(other) && other.takes(slot)) {
      c.get(FRAME)
      c.with_index(0x20, base + i)
      c.mem(0x37, 3, slot * 8)
    }
  })
}

///|
/// The first three parameters have already been emitted. The same
/// signature is used by independent entry and the validated edge.
fn Code::call_arguments(
  c : Code,
  sig : CallSignature,
  budget : Int32,
  push : (Int32) -> Unit,
  word~ : Int32? = None,
  page~ : Int32? = None,
) -> Unit {
  if sig.inputs.is_empty() {
    c.lit(0UL)
  } else {
    push(sig.inputs[0])
  }
  c.get(budget)
  for i = 1; i < sig.inputs.length(); i = i + 1 {
    push(sig.inputs[i])
  }
  for lane in sig.args {
    c.pack_lane(lane, push)
  }
  if sig.word is Some(_) {
    match word {
      None => {
        c.lit(0UL)
        c.lit(0UL)
      }
      Some(index) if index < 0 => {
        c.get(WORD_HOST)
        c.get(WORD_BITS)
      }
      Some(index) => {
        c.with_index(0x20, index)
        c.with_index(0x20, index + 1)
      }
    }
  }
  if sig.page is Some(_) {
    match page {
      None => c.lit(0UL)
      Some(index) if index < 0 => c.get(MAP_OUT)
      Some(index) => c.with_index(0x20, index)
    }
  }
}

///|
fn Code::publish_kept(
  c : Code,
  sig : CallSignature,
  except : CallSignature?,
) -> Unit {
  for slot in sig.kept {
    if !(except is Some(other) && other.takes(slot)) {
      c.save(slot, VALUE + slot)
    }
  }
}

///|
fn Code::transfer_arguments(
  c : Code,
  group : CallGroup,
  destination : Int32,
  base : Int32,
) -> Unit {
  let sig = if destination < 0 {
    group.callee()
  } else {
    group.signature(destination)
  }
  if destination < 0 {
    c.call_arguments(
      sig,
      FUEL,
      slot => c.get(VALUE + slot),
      word=Some(-1),
      page=Some(-1),
    )
  } else {
    let callee = group.callee()
    // An unconsumed result still belongs to the architectural frame.
    c.publish_results(callee, base, Some(sig))
    c.publish_kept(callee, Some(sig))
    c.call_arguments(
      sig,
      FUEL,
      slot => {
        if callee.kept.contains(slot) {
          c.get(VALUE + slot)
        } else {
          c.with_index(0x20, base + callee.result_offset(slot))
        }
      },
      word=Some(
        base + callee.scalar_returns() - 2 - (!callee.rets.is_empty()).to_int(),
      ),
      page=Some(base + callee.scalar_returns() - 1),
    )
  }
}

///|
/// The normal dispatcher always enters through the external frame.
/// Publish every result before returning the retired count.
fn Code::invoke_private(c : Code, sig : CallSignature, index : Int32) -> Unit {
  c.get(FRAME)
  c.get(BASE)
  c.get(DATA)
  c.call_arguments(sig, BUDGET, slot => {
    c.get(FRAME)
    c.mem(0x29, 3, slot * 8)
  })
  c.with_index(0x10, index)
  let base = sig.wrapper_base()
  c.take_results(sig, base)
  c.publish_results(sig, base, None)
  c.publish_status(sig, base)
  c.restore_return_flags(sig, base)
}

///|
/// Record the contract for differential tests and cost analysis.
/// No guest code, absolute addresses or execution counts are stored.
fn Code::call_contract(m : Code, group : CallGroup) -> Unit {
  m.op(0)
  let flags = group.mode >= 6
  let mut size = if flags {
    13 + 6 * group.signatures.length()
  } else {
    11 + 4 * group.signatures.length()
  }
  let typed = group.mode >= 7
  if typed {
    for sig in group.signatures {
      size += 2 + 2 * (sig.args.length() + sig.returns.length())
    }
  }
  let pages = group.passes_pages()
  if pages {
    size += 2 * group.signatures.length()
  }
  let words = pages || group.passes_words()
  if words {
    size += group.signatures.length() * 2
  }
  let kept = group.signature(-1).kept
  if words || !kept.is_empty() {
    size += 1 + kept.length()
  }
  m.uint(size)
  m.raw(b"\x09pulmu:abi")
  m.op(
    if group.chain {
      7
    } else if pages {
      6
    } else if words {
      5
    } else if !kept.is_empty() {
      4
    } else if typed {
      3
    } else if flags {
      2
    } else {
      1
    },
  )
  for sig in group.signatures {
    for mask in [sig.incoming, sig.outgoing] {
      m.op(mask & 255)
      m.op((mask >> 8) & 255)
      if flags {
        // Bits 0..5 describe flags. Bit 6 identifies the internal
        // PC word and, for results, the associated stop code.
        m.op((mask >> @ir.CF) | (((mask >> @ir.PC) & 1) << 6))
      }
    }
    if typed {
      for lanes in [sig.args, sig.returns] {
        m.op(lanes.length())
        for lane in lanes {
          m.op(lane.slot)
          m.op(lane.kind)
        }
      }
    }
    if words {
      m.op(
        match sig.word {
          Some(w) => w.size
          None => 0
        },
      )
      m.op(if sig.outputs.is_empty() { 0 } else { sig.outputs[0].size })
      if pages {
        m.op(
          match sig.page {
            Some(p) => p.rights
            None => 0
          },
        )
        m.op((!sig.rets.is_empty()).to_int())
      }
    }
  }
  if words || !kept.is_empty() {
    m.op(kept.length())
    for slot in kept {
      m.op(slot)
    }
  }
  if flags {
    match group.signature(-1).delayed {
      Some(f) => {
        m.op(f.captures)
        m.op(f.programs.length())
      }
      None => m.raw(b"\x00\x00")
    }
  }
}
