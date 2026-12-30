// SPDX-License-Identifier: MIT

///|
/// Reserve physical parameter 3 for the first scalar, followed by
/// the budget at 4. Additional parameters precede all compact locals.
/// An empty signature retains the normal reserved label word.
fn CallRole::parameters(role : CallRole) -> Int32 {
  match role {
    Recipient(_) | Consumer => 6
    Private(sig) => 4 + sig.inputs.length().max(1)
    _ => 5
  }
}

///|
fn Code::call_type(c : Code, sig : CallSignature) -> Unit {
  c.op(0x60)
  c.uint(Private(sig).parameters())
  for _ in 0..<Private(sig).parameters() {
    c.op(0x7e)
  }
  c.uint(1 + sig.results.length())
  c.op(0x7e)
  for _ in sig.results {
    c.op(0x7e)
  }
}

///|
fn Code::live_inputs(c : Code, sig : CallSignature) -> Unit {
  for i, slot in sig.inputs {
    c.with_index(0x20, if i == 0 { 3 } else { 4 + i })
    c.set(VALUE + slot)
  }
  // A short slice or segment guard can precede the first write.
  // This old value is a recovery input only. Initialize it *before*
  // the independent arithmetic prelude, even when the hot path is
  // guaranteed to replace it.
  for slot in sig.results {
    if (sig.incoming & (1 << slot)) == 0 {
      c.get(FRAME)
      c.mem(0x29, 3, slot * 8)
      c.set(VALUE + slot)
    }
  }
}

///|
fn Code::live_results(c : Code, sig : CallSignature) -> Unit {
  for slot in sig.inputs {
    if (sig.outgoing & (1 << slot)) == 0 {
      c.save(slot, VALUE + slot)
    }
  }
  for slot in sig.results {
    c.get(VALUE + slot)
  }
}

///|
/// Keep multi-value returns in dedicated locals. Sender slots can
/// be sparse or still hold the value required when the CALL fails.
/// Never let that allocation policy cause a premature frame store.
fn Code::collect_results(c : Code, sig : CallSignature) -> Int32 {
  let base = c.next_local
  c.next_local += sig.results.length()
  for i = sig.results.length() - 1; i >= 0; i = i - 1 {
    c.with_index(0x21, base + i)
  }
  base
}

///|
fn Code::publish_results(
  c : Code,
  sig : CallSignature,
  base : Int32,
  except : Int32,
) -> Unit {
  for i, slot in sig.results {
    if (except & (1 << slot)) == 0 {
      c.get(FRAME)
      c.with_index(0x20, base + i)
      c.mem(0x37, 3, slot * 8)
    }
  }
}

///|
/// The first three parameters have already been emitted. The same
/// signature is used by independent entry and the validated edge.
fn Code::call_arguments(
  c : Code,
  sig : CallSignature,
  budget : Int32,
  push : (Int32) -> Unit,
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
}

///|
fn Code::transfer_arguments(
  c : Code,
  group : CallGroup,
  destination : Int32,
  base : Int32,
) -> Unit {
  let sig = group.signature(destination)
  if destination < 0 {
    c.call_arguments(sig, FUEL, slot => c.get(VALUE + slot))
  } else {
    let callee = group.signature(-1)
    // An unconsumed result still belongs to the architectural frame.
    c.publish_results(callee, base, sig.incoming)
    c.call_arguments(sig, FUEL, slot => {
      c.with_index(0x20, base + (callee.outgoing & ((1 << slot) - 1)).popcnt())
    })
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
  for i = sig.results.length() - 1; i >= 0; i = i - 1 {
    c.with_index(0x21, 5 + i)
  }
  c.publish_results(sig, 5, 0)
}

///|
/// Record the contract for differential tests and cost analysis.
/// No guest code, absolute addresses or execution counts are stored.
fn Code::call_contract(m : Code, group : CallGroup) -> Unit {
  m.op(0)
  m.uint(11 + 4 * group.signatures.length())
  m.raw(b"\x09pulmu:abi\x01")
  for sig in group.signatures {
    for mask in [sig.incoming, sig.outgoing] {
      m.op(mask & 255)
      m.op((mask >> 8) & 255)
    }
  }
}
