// SPDX-License-Identifier: MIT

///|
/// A guarded x87 graph has already chosen the precision of each
/// operation. Keep that representation until an integer observer
/// needs the exact bits. Definitions follow the same demand order as
/// leaf_define, including its per-arm dominance test.
priv struct LeafTypes {
  widths : FixedArray[Int32]
  slots : FixedArray[Int32]
  stores : FixedArray[Int32]
}

///|
/// A real load may also be an integer on another path. Reinterpret
/// the same bits for that use. Do not move the fetch, change its
/// width or introduce another floating-point operation.
fn Code::begin_reals(
  c : Code,
  temps : TypedLocals,
  plan : @optimize.FloatLeaf,
) -> Unit {
  let n = plan.nodes.length()
  let widths = FixedArray::make(n, 0)
  for i, node in plan.nodes {
    widths[i] = match node {
      Load(_, _, 4 | 8) if plan.reals.contains(@ir.SLOTS + i) =>
        if node is Load(_, _, 4) {
          32
        } else {
          64
        }
      Bin(And, a, k) if a >= @ir.SLOTS &&
        widths[a - @ir.SLOTS] == 32 &&
        k >= @ir.SLOTS &&
        plan.nodes[k - @ir.SLOTS] is Literal(0x7fffffffUL) => 32
      FloatEval(_, _, _, _, _, _) => 32
      FloatBinary(FAdd | FSub | FMul | FDiv | FSqrt, w, _, _) => w
      _ => 0
    }
  }
  let stores = FixedArray::make(plan.outputs.length(), -1)
  for i, out in plan.outputs {
    if out.target is Word(_, _) &&
      out.values.any(id => id >= @ir.SLOTS && widths[id - @ir.SLOTS] == 32) {
      // Every path publishes exactly the low 32 bits. The mask in
      // leaf_choose still decides whether a particular store exists.
      stores[i] = c.typed_slot(0x7d)
    }
  }
  temps.graph = Some({ widths, slots: FixedArray::make(n, -1), stores, })
}

///|
fn Code::real_definition(
  c : Code,
  temps : TypedLocals,
  graph : LeafTypes,
  plan : @optimize.FloatLeaf,
  i : Int32,
  node : @ir.Node,
) -> Bool {
  let w = graph.widths[i]
  guard w > 0 else { return false }
  match node {
    Load(_, _, bytes) => {
      let (span, d) = plan.reads[@ir.SLOTS + i]
      c.get(c.slot(@ir.SLOTS + span))
      let offset = d - plan.spans[span].low + plan.field_bias(span)
      if c.stack_anchor(plan.spans[span], d, offset, bytes) {
        if w == 32 {
          c.raw(b"\xa7\xbe")
        } else {
          c.op(0xbf)
        }
      } else {
        c.mem(if w == 32 { 0x2a } else { 0x2b }, 0, offset)
        temps.real_loads += 1
      }
    }
    Bin(And, a, _) => {
      // Clearing the sign bit is exact even on negative zero.
      c.as_float(32, a)
      c.op(0x8b)
    }
    FloatEval(_, a, _, _, _, _) => {
      // The existing exact f64 -> f32 -> f64 test still precedes
      // every arithmetic use. No additional rounding is allowed.
      c.as_float(64, a)
      c.op(0xb6)
    }
    FloatBinary(op, _, a, b) => {
      c.float_result(op, w, a, b)
      temps.real_ops += 1
    }
    _ => abort("invalid floating-point definition")
  }
  if graph.slots[i] < 0 {
    graph.slots[i] = c.typed_slot(if w == 32 { 0x7d } else { 0x7c })
  }
  c.with_index(0x21, graph.slots[i])
  true
}

///|
/// A different-width use observes the bits of the original value.
/// Returning false for that use takes the ordinary integer route.
fn Code::read_real(c : Code, width : Int32, id : Int32) -> Bool {
  let i = id - @ir.SLOTS
  guard i >= 0 &&
    c.typed is Some(temps) &&
    temps.graph is Some(graph) &&
    i < graph.slots.length() &&
    graph.slots[i] >= 0 &&
    (width == 0 || width == graph.widths[i]) else {
    return false
  }
  c.with_index(0x20, graph.slots[i])
  if width == 0 {
    c.float_bits(graph.widths[i])
    temps.real_bits += 1
  }
  true
}

///|
fn Code::leaf_output(
  c : Code,
  homes : LeafHomes,
  i : Int32,
  id : Int32,
) -> Unit {
  if c.typed is Some(temps) &&
    temps.graph is Some(graph) &&
    graph.stores[i] >= 0 {
    c.as_float(32, id)
    c.with_index(0x21, graph.stores[i])
  } else {
    c.value(id)
    c.set(homes.first + i)
  }
}
