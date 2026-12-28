// SPDX-License-Identifier: MIT

///|
/// One scalar read on every completed trip around a straight region.
/// The original GPR, flags, branch and all exit maps remain live. The
/// extra cursor may only be used inside a certified private page.
pub(all) struct RegionRange {
  block : Int32
  part : Int32
  pointer : Int32
  width : Int32
  terms : Array[(Int32, UInt64)]
  offset : UInt64
  narrow : Bool
  stride : Int32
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
/// The nontrivial prefix must do nothing except compute the address.
/// A literal reused after the load is still an immediate at its use.
/// Requiring the check and load to be adjacent excludes any intervening
/// effect, including the first half of an unaligned pair.
fn range_prefix(s : @ir.Step, stop : Int32) -> Bool {
  for i in 0..<stop {
    guard s.nodes[i] is (Literal(_) | Bin(Add | Sub | And | Mul | Shl, _, _)) else {
      return false
    }
  }
  let mut used = false
  fn read(id : Int32) -> Unit {
    if id >= @ir.SLOTS &&
      id <= @ir.SLOTS + stop &&
      !(s.nodes[id - @ir.SLOTS] is Literal(_)) {
      used = true
    }
  }
  for i in (stop + 2)..<s.nodes.length() {
    s.nodes[i].each_input(read)
  }
  for (_, id) in s.writes {
    read(id)
  }
  !used
}

///|
/// Use the same modulo-affine form as the single-block optimizer.
/// A 32-bit truncation in an expression is safe only if the final
/// address also discards carry out of bit 31.
fn range_form(s : @ir.Step, id : Int32) -> Linear? {
  guard id >= 0 && id < @ir.SLOTS + s.nodes.length() else { return None }
  let forms : Array[Linear?] = Array::makei(@ir.SLOTS, i => {
    if i < @ir.PC {
      Some({ row: Row::register(i), narrow: false, masked: false, })
    } else {
      None
    }
  })
  for i = 0; i + @ir.SLOTS <= id; i = i + 1 {
    forms.push(linear_node(s.nodes[i], forms, s.nodes))
  }
  guard forms[id] is Some(x) && (!x.narrow || x.masked) else { return None }
  Some(x)
}

///|
/// Verify a unique latch and a unique definition for each varying
/// address term. All other terms are immutable loop inputs. A branch
/// can leave early, but it cannot skip a read and stay in this loop.
fn RegionGraph::counted_range(
  g : RegionGraph,
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
) -> RegionRange? {
  let n = blocks.length()
  guard n >= 2 &&
    n <= 12 &&
    edges.length() == n &&
    g.count <= 4096 &&
    g.pred[0].length() == 2 &&
    g.pred[0].contains(n) &&
    g.pred[0].contains(n - 1) else {
    return None
  }
  let changes : FixedArray[(Int32, Int32, Int32)?] = FixedArray::make(
    @ir.PC,
    None,
  )
  let mut access = None
  let mut budget = 512
  for b, edge in edges {
    guard edge.transfer is (Direct | Conditional) &&
      edge.expected == blocks[(b + 1) % n].pc &&
      (b == 0 || (g.pred[b].length() == 1 && g.pred[b][0] == b - 1)) else {
      return None
    }
    for k, item in g.code[b] {
      let s = item.step
      budget -= s.nodes.length()
      guard budget >= 0 &&
        !item.raw_inputs &&
        !s.barrier &&
        s.event is None &&
        s.stores.is_empty() else {
        return None
      }
      for i, node in s.nodes {
        match node {
          Check(a, width, false, false) if width is (1 | 2 | 4 | 8) => {
            guard access is None &&
              i + 1 < s.nodes.length() &&
              s.nodes[i + 1] is Load(p, 0, bytes) &&
              p == i + @ir.SLOTS &&
              bytes == width &&
              range_prefix(s, i) else {
              return None
            }
            access = Some((b, k, i, a, width))
          }
          Load(p, _, _) if i > 0 &&
            p == i - 1 + @ir.SLOTS &&
            s.nodes[i - 1] is Check(_, _, false, false) => ()
          _ => if !pure_integer(node) { return None }
        }
      }
      for (slot, id) in s.writes {
        guard slot < @ir.PC else { continue }
        changes[slot] = match changes[slot] {
          Some(_) => Some((-1, -1, -1))
          None => Some((b, k, id))
        }
      }
    }
  }
  guard access is Some((block, part, i, a, width)) &&
    range_form(g.code[block][part].step, a) is Some(form) else {
    return None
  }
  let mask = if form.masked { 0xffffffffUL } else { 0xffffffffffffffffUL }
  let terms = []
  let mut offset = form.row.bias
  let mut stride = 0UL
  for reg, coefficient in form.row.terms {
    let factor = coefficient & mask
    if factor == 0UL {
      continue
    }
    terms.push((reg, factor))
    guard terms.length() <= 3 else { return None }
    if changes[reg] is Some((b, k, id)) {
      guard b >= 0 else { return None }
      let update = g.code[b][k]
      guard g.recurrence(reg, update.value(reg), update.after.slots[reg], n - 1) &&
        range_form(update.step, id) is Some(step) &&
        (!step.masked || form.masked) &&
        step.row.same(Row::register(reg), mask) else {
        return None
      }
      let add = factor * step.row.bias
      if b < block || (b == block && k < part) {
        offset += add
      }
      stride += add
    }
  }
  let bytes = stride.to_int()
  guard bytes != 0 &&
    bytes >= -512 &&
    bytes <= 512 &&
    (form.masked || bytes.to_int64().reinterpret_as_uint64() == stride) else {
    return None
  }
  Some({
    block,
    part,
    pointer: i + @ir.SLOTS,
    width,
    terms,
    offset: offset & mask,
    narrow: form.masked,
    stride: bytes,
  })
}
