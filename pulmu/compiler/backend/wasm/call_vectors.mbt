// SPDX-License-Identifier: MIT

///|
/// Typed operands are local to the Wasm module. An XMM is two raw
/// words in the architectural frame, even when the edge only needs
/// the lowest single. No floating point arithmetic occurs on an edge.
priv struct CallLane {
  slot : Int32
  kind : Int32
}

///|
fn CallLane::words(lane : CallLane) -> Int32 {
  if lane.kind == 0x7b {
    2
  } else {
    1
  }
}

///|
fn CallLane::contains(lane : CallLane, slot : Int32) -> Bool {
  slot >= lane.slot && slot < lane.slot + lane.words()
}

///|
fn CallSignature::takes(sig : CallSignature, slot : Int32) -> Bool {
  if slot <= @ir.OF {
    (sig.incoming & (1 << slot)) != 0
  } else {
    sig.args.any(lane => lane.contains(slot))
  }
}

///|
fn CallSignature::gives(sig : CallSignature, slot : Int32) -> Bool {
  if slot <= @ir.OF {
    (sig.outgoing & (1 << slot)) != 0
  } else {
    sig.returns.any(lane => lane.contains(slot))
  }
}

///|
/// Legacy scalar single writes merge the previous upper dword with
/// a zero-extended low dword. Recognize the lifter's masks. Any other
/// change to the high bits requires a bit-exact double or vector.
fn call_single_write(s : @ir.Step, slot : Int32, value : Int32) -> Bool {
  guard value >= @ir.SLOTS &&
    s.nodes[value - @ir.SLOTS] is Bin(Or, kept, low) &&
    kept >= @ir.SLOTS &&
    s.nodes[kept - @ir.SLOTS] is Bin(And, old, bits) &&
    old == slot &&
    bits >= @ir.SLOTS &&
    s.nodes[bits - @ir.SLOTS] is Literal(0xffffffff00000000UL) &&
    low >= @ir.SLOTS else {
    return false
  }
  match s.nodes[low - @ir.SLOTS] {
    Literal(n) => n <= 0xffffffffUL
    Load(_, _, w) => w <= 4
    Bin(And, _, k) =>
      k >= @ir.SLOTS &&
      s.nodes[k - @ir.SLOTS] is Literal(n) &&
      n <= 0xffffffffUL
    _ => false
  }
}

///|
/// At a short exit the high dword may still come from an earlier
/// definition. Check every write, including the caller prefix and
/// early commits. One signature must work for every public entry.
fn CallGroup::plan_vectors(
  group : CallGroup,
  blocks : Array[@cfg.Block],
) -> Unit {
  let (incoming, outgoing, uses, kept) = group.value_flow(blocks, @ir.XMM)
  guard (incoming | outgoing | kept) != 0 else { return }
  let mut full = 0
  fn inspect(block : @cfg.Block) -> Unit {
    for step in block.steps {
      fn check(slot : Int32, id : Int32) -> Unit {
        if slot >= @ir.XMM &&
          slot < @ir.MXCSR &&
          slot != id &&
          !call_single_write(step, slot, id) {
          full = full | (1 << (slot - @ir.XMM))
        }
      }
      for (slot, id) in step.writes {
        check(slot, id)
      }
      for node in step.nodes {
        if node is CommitIf(_, writes) {
          for (slot, id) in writes {
            check(slot, id)
          }
        }
      }
    }
  }
  for block in group.prefix {
    inspect(block)
  }
  for i, block in group.members {
    if (i & 1) == 0 {
      inspect(block)
    }
  }
  fn lanes(dest : Array[CallLane], mask : Int32) -> Unit {
    for i = 0; i < 32; i = i + 2 {
      let pair = (mask >> i) & 3
      if pair == 3 {
        dest.push({ slot: @ir.XMM + i, kind: 0x7b, })
      } else if pair != 0 {
        let slot = @ir.XMM + i + pair - 1
        let kind = if pair == 1 && (full & (1 << i)) == 0 { 0x7d } else { 0x7c }
        dest.push({ slot, kind, })
      }
    }
  }
  let leaf = group.signature(-1)
  leaf.retain(@ir.XMM, kept)
  lanes(leaf.args, incoming)
  for block in blocks {
    inspect(block)
  }
  lanes(leaf.returns, outgoing)
  for i, mask in uses {
    lanes(group.signatures[i + 1].args, mask)
  }
}

///|
fn Code::pack_lane(c : Code, lane : CallLane, push : (Int32) -> Unit) -> Unit {
  push(lane.slot)
  match lane.kind {
    0x7b => {
      c.raw(b"\xfd\x12")
      push(lane.slot + 1)
      c.raw(b"\xfd\x1e\x01")
    }
    0x7d => c.raw(b"\xa7\xbe")
    0x7e => ()
    _ => c.op(0xbf)
  }
}

///|
/// The public wrapper reserves local 5 as a vector only if a packed
/// result needs splitting. A regular caller uses its compact scratch.
fn Code::unpack_lane(c : Code, lane : CallLane, put : (Int32) -> Unit) -> Unit {
  match lane.kind {
    0x7b => {
      c.tee(VECTOR)
      c.raw(b"\xfd\x1d\x00")
      put(lane.slot)
      c.get(VECTOR)
      c.raw(b"\xfd\x1d\x01")
    }
    0x7d => {
      c.raw(b"\xbc\xad")
      // All definitions preserve this part of the input frame. Even
      // a guard before the first instruction reconstructs all 64 bits.
      c.get(FRAME)
      c.mem(0x29, 3, lane.slot * 8)
      c.lit(0xffffffff00000000UL)
      c.raw(b"\x83\x84")
    }
    0x7e => ()
    _ => c.op(0xbd)
  }
  put(lane.slot + lane.words() - 1)
}

///|
fn CallSignature::return_words(sig : CallSignature) -> Int32 {
  let mut n = sig.scalar_returns()
  for lane in sig.returns {
    n += lane.words()
  }
  n
}

///|
fn CallSignature::wrapper_base(sig : CallSignature) -> Int32 {
  if sig.returns.any(lane => lane.kind == 0x7b) {
    6
  } else {
    5
  }
}

///|
fn Code::take_results(c : Code, sig : CallSignature, base : Int32) -> Unit {
  let mut offset = base + sig.return_words()
  for i = sig.returns.length() - 1; i >= 0; i = i - 1 {
    let lane = sig.returns[i]
    offset -= lane.words()
    c.unpack_lane(lane, slot => c.with_index(0x21, offset + slot - lane.slot))
  }
  for i = sig.scalar_returns() - 1; i >= 0; i = i - 1 {
    c.with_index(0x21, base + i)
  }
}

///|
/// A shared callee can return both words while one consumer only
/// needs a single half. Slice after collection, without interpreting
/// floating-point bits or reading a possibly obsolete frame cell.
fn CallSignature::result_offset(sig : CallSignature, slot : Int32) -> Int32 {
  if slot <= @ir.OF {
    return (sig.outgoing & ((1 << slot) - 1)).popcnt()
  }
  let mut offset = sig.scalar_returns()
  for lane in sig.returns {
    if lane.contains(slot) {
      return offset + slot - lane.slot
    }
    offset += lane.words()
  }
  abort("missing private result")
}

///|
fn CallSignature::each_argument(
  sig : CallSignature,
  visit : (Int32) -> Unit,
) -> Unit {
  for slot in sig.inputs {
    visit(slot)
  }
  for lane in sig.args {
    for i in 0..<lane.words() {
      visit(lane.slot + i)
    }
  }
}

///|
fn CallSignature::each_result(
  sig : CallSignature,
  visit : (Int32, Int32) -> Unit,
) -> Unit {
  for i, slot in sig.results {
    visit(i, slot)
  }
  let mut offset = sig.scalar_returns()
  for lane in sig.returns {
    for i in 0..<lane.words() {
      visit(offset + i, lane.slot + i)
    }
    offset += lane.words()
  }
}
