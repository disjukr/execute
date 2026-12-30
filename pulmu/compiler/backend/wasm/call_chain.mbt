// SPDX-License-Identifier: MIT

///|
/// A -> B -> C -> B -> A, with a bounded Wasm stack. B has a
/// separate private input and returns the results of its continuation.
/// The final extra result is the number of instructions retired in
/// that continuation. A PC comparison alone cannot prove B ran RET.
priv struct CallRelay {
  inner : Int32
  count : Int32
  mut base : Int32
}

///|
fn CallGroup::callee_index(g : CallGroup) -> Int32 {
  if g.chain && g.current >= 2 {
    0
  } else {
    -1
  }
}

///|
fn CallGroup::callee(g : CallGroup) -> CallSignature {
  g.signature(g.callee_index())
}

///|
/// The decoder admitted one direct calling block and a single RET
/// block in the middle. All outer sites call the same middle function.
/// Reuse the leaf's summary at both boundaries. A register may cross
/// B's first block unchanged and still be needed by C.
fn CallGroup::plan_chain(g : CallGroup, body : Array[@cfg.Block]) -> Unit {
  let live = g.requested == 5
  let leaf = call_summary(body)
  let (reads, writes) = call_use_def(g.members[0], flags=false, bank=0)
  let (uses, returns) = call_use_def(g.members[1], flags=false, bank=0)
  let mut produced = 0
  let mut needed = 0
  let consumers = []
  for i = 2; i < g.members.length(); i = i + 2 {
    let (_, made) = call_use_def(g.members[i], flags=false, bank=0)
    let (take, _) = call_use_def(g.members[i + 1], flags=false, bank=0)
    produced = produced | made
    needed = needed | take
    consumers.push(take)
  }
  let mut changed = 0
  for arm in leaf.exits {
    changed = changed | arm.writes
  }
  let take = if live {
    produced & (reads | (leaf.inputs & writes.lnot()))
  } else {
    0
  }
  let give = if live { needed & (writes | changed | returns) } else { 0 }
  let inner = if live { leaf.inputs & (writes | take) } else { 0 }
  let result = if live { changed & (uses | (give & returns.lnot())) } else { 0 }
  g.signatures.push(CallSignature::new(inner, result))
  g.signatures.push(CallSignature::new(result, give))
  for mask in consumers {
    g.signatures.push(CallSignature::new(mask & give, 0))
  }
  let middle = CallSignature::new(take, give)
  middle.relay = Some({ inner, count: g.members[1].steps.length(), base: -1, })
  g.signatures.push(middle)
}

///|
/// Incoming values belong to the middle function until its first
/// direct edge. Load other inputs to C for cuts before their producer.
/// Result slots are disjoint from these registers and from C's results.
fn Code::relay_inputs(c : Code, sig : CallSignature, relay : CallRelay) -> Unit {
  for i in 0..<@ir.PC {
    if (relay.inner & (1 << i)) != 0 && !sig.takes(i) {
      c.get(FRAME)
      c.mem(0x29, 3, i * 8)
      c.set(VALUE + i)
    }
  }
  relay.base = c.next_local
  c.next_local += sig.return_words()
}

///|
/// Publish inputs not forwarded to C, including values that must
/// remain visible on an interrupted CALL.
fn Code::relay_boundary(c : Code, g : CallGroup) -> Unit {
  if g.chain && g.current == 0 {
    let inner = g.signature(-1)
    for slot in g.signature(0).inputs {
      if !inner.takes(slot) {
        c.save(slot, VALUE + slot)
      }
    }
  }
}

///|
/// An interrupted first half never entered B's return block. The
/// complete state is already in the frame. Only recover the results
/// promised to A. The zero-initialized completion word stays zero.
fn Code::relay_miss(c : Code, g : CallGroup) -> Unit {
  if g.chain && g.current == 0 {
    let sig = g.signature(0)
    let base = sig.relay.unwrap().base
    for i, slot in sig.results {
      c.get(FRAME)
      c.mem(0x29, 3, slot * 8)
      c.with_index(0x21, base + i)
    }
  }
}

///|
/// Even a fault or an exhausted budget in the second half returns
/// its exact partial results. Forward them to the owner for recovery.
fn Code::relay_collect(c : Code, g : CallGroup) -> Unit {
  let sig = g.signature(0)
  let base = sig.relay.unwrap().base
  c.take_results(g.signature(1), base)
  c.with_index(0x22, base + sig.results.length())
}
