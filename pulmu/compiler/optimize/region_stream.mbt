// SPDX-License-Identifier: MIT

///|
/// An estimate picks where to place one checked reader. It is never
/// used as a pointer. A spilled index or an intervening write can
/// change the actual address on any trip.
pub(all) struct Stream {
  block : Int32
  part : Int32
  pointer : Int32
  stride : Int32
  stable : Bool
}

///|
priv struct Advance {
  bytes : Int32
  stable : Bool
}

///|
/// Recognize a modular add to a GPR. A PE32 add can truncate the
/// result, a 64-bit update cannot carry a nested truncation.
fn RegionStep::increment(self : RegionStep, slot : Int32, id : Int32) -> Int32? {
  guard slot < @ir.PC && slot != @ir.SP && id >= @ir.SLOTS else { return None }
  let nodes = self.step.nodes
  fn immediate(i : Int32) -> UInt64? {
    if i >= @ir.SLOTS && nodes[i - @ir.SLOTS] is Literal(k) {
      Some(k)
    } else {
      None
    }
  }
  let node = nodes[id - @ir.SLOTS]
  let masked = node is Bin(And, _, _)
  let value = match node {
    Bin(And, a, b) if immediate(b) == Some(0xffffffffUL) && a >= @ir.SLOTS =>
      nodes[a - @ir.SLOTS]
    Bin(And, a, b) if immediate(a) == Some(0xffffffffUL) && b >= @ir.SLOTS =>
      nodes[b - @ir.SLOTS]
    _ => node
  }
  fn is_source(i : Int32) -> Bool {
    if i == slot {
      true
    } else if masked && i >= @ir.SLOTS {
      match nodes[i - @ir.SLOTS] {
        Bin(And, a, b) =>
          (a == slot && immediate(b) == Some(0xffffffffUL)) ||
          (b == slot && immediate(a) == Some(0xffffffffUL))
        _ => false
      }
    } else {
      false
    }
  }
  let delta = match value {
    Bin(Add, a, b) if is_source(a) && immediate(b) is Some(k) => k
    Bin(Add, a, b) if is_source(b) && immediate(a) is Some(k) => k
    Bin(Sub, a, b) if is_source(a) && immediate(b) is Some(k) => 0UL - k
    _ => return None
  }
  let n = delta.to_int()
  guard n != 0 &&
    n >= -256 &&
    n <= 256 &&
    (masked || n.to_int64().reinterpret_as_uint64() == delta) else {
    return None
  }
  Some(n)
}

///|
/// Recover a two-input loop phi by SSA number. Require a synthetic
/// first input, a single latch and the same definition on the latch.
/// After a save/restore the dependence can still predict locality
/// but must not justify hoisting any load or address.
fn RegionGraph::recurrence(
  g : RegionGraph,
  slot : Int32,
  before : Int32,
  after : Int32,
  latch : Int32,
) -> Bool {
  guard g.phis.get(before) is Some(phi) &&
    phi.block == 0 &&
    phi.slot == slot &&
    phi.args.length() == 2 else {
    return false
  }
  for i, parent in g.pred[0] {
    if parent == latch {
      if phi.args[i] != after {
        return false
      }
    } else if parent != g.code.length() || phi.args[i] != slot {
      return false
    }
  }
  true
}

///|
fn advance_scale(x : Advance, scale : Int32) -> Advance? {
  let stride = x.bytes * scale
  if stride != 0 && stride >= -512 && stride <= 512 {
    Some({ bytes: stride, stable: x.stable, })
  } else {
    None
  }
}

///|
/// Propagate the predicted stride along the hot spine. Drop the
/// induction proof when adding a separately loaded base. The reader
/// always checks the entire current address and a valid lease.
fn RegionGraph::stream(
  g : RegionGraph,
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
) -> Stream? {
  let n = edges.length()
  // Only walk the selected spine, even if a cold arm accounts for
  // most of this region's definitions.
  guard n >= 2 &&
    n <= 48 &&
    !(edges[n - 1].transfer is Exit) &&
    edges[n - 1].expected == blocks[0].pc else {
    return None
  }
  let rates : Map[Int32, Advance] = Map([])
  let mut budget = 2048
  let mut candidate : Stream? = None
  for b in 0..<n {
    for k, item in g.code[b] {
      guard !item.raw_inputs else { continue }
      let nodes = item.step.nodes
      budget -= nodes.length()
      guard budget >= 0 else { return None }
      fn prior(i : Int32) -> Advance? {
        rates.get(item.value(i))
      }
      fn constant(i : Int32) -> UInt64? {
        if i >= @ir.SLOTS && nodes[i - @ir.SLOTS] is Literal(v) {
          Some(v)
        } else {
          None
        }
      }
      for i, node in nodes {
        let id = i + @ir.SLOTS
        let next = match node {
          Bin(And, a, d) if constant(d) == Some(0xffffffffUL) => prior(a)
          Bin(And, a, d) if constant(a) == Some(0xffffffffUL) => prior(d)
          Bin(Shl, a, d) if prior(a) is Some(x) &&
            constant(d) is Some(bits) &&
            bits <= 8UL => advance_scale(x, 1 << bits.to_int())
          Bin(Mul, a, d) if prior(a) is Some(x) &&
            constant(d) is Some(scale) &&
            scale <= 256UL => advance_scale(x, scale.to_int())
          Bin(Mul, a, d) if prior(d) is Some(x) &&
            constant(a) is Some(scale) &&
            scale <= 256UL => advance_scale(x, scale.to_int())
          Bin(op, a, d) if op is (Add | Sub) &&
            prior(a) is Some(x) &&
            prior(d) is None =>
            Some({ ..x, stable: x.stable && constant(d) is Some(_), })
          Bin(Add, a, d) if prior(d) is Some(x) && prior(a) is None =>
            Some({ ..x, stable: x.stable && constant(a) is Some(_), })
          Check(a, 4, false, false) if prior(a) is Some(x) &&
            i + 1 < nodes.length() &&
            nodes[i + 1] is Load(p, 0, 4) &&
            p == id => {
            let choice : Stream = {
              block: b,
              part: k,
              pointer: id,
              stride: x.bytes,
              stable: x.stable,
            }
            if x.stable {
              return Some(choice)
            }
            if candidate is None {
              candidate = Some(choice)
            }
            None
          }
          _ => None
        }
        if next is Some(x) {
          rates[item.first + i] = x
        }
      }
      for (slot, id) in item.step.writes {
        guard slot < @ir.PC && slot != @ir.SP else { continue }
        let output = item.after.slots[slot]
        if item.increment(slot, id) is Some(bytes) {
          rates[output] = {
            bytes,
            stable: g.recurrence(slot, item.value(slot), output, n - 1),
          }
        } else if prior(id) is Some(x) {
          rates[output] = x
        }
      }
    }
  }
  candidate
}
