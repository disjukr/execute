// SPDX-License-Identifier: MIT

///|
/// A plain write through a register plus displacement. The only
/// permitted update to that register is the pre-decrement in PUSH.
priv struct Spill {
  base : Int32
  displacement : UInt64
  advance : UInt64
  width : Int32
}

///|
fn spill(s : @ir.Step) -> Spill? {
  guard !s.barrier &&
    !s.branches &&
    s.event is None &&
    s.stores is [{ address: ptr, offset: 0, bytes: width, .. }] &&
    width is (1 | 2 | 4 | 8) else {
    return None
  }
  let mut operand = None
  for i, node in s.nodes {
    match node {
      Check(a, w, false, true) if w == width && ptr == @ir.SLOTS + i =>
        operand = Some(a)
      Literal(_) | CodeAddress(_) | Bin(_, _, _) => ()
      _ => return None
    }
  }
  guard operand is Some(a) else { return None }
  let (base, displacement) = if a < @ir.PC {
    (a, 0UL)
  } else if a >= @ir.SLOTS {
    match s.nodes[a - @ir.SLOTS] {
      Bin(Add, k, reg) if reg < @ir.PC &&
        k >= @ir.SLOTS &&
        s.nodes[k - @ir.SLOTS] is Literal(d) => (reg, d)
      Bin(Sub, reg, k) if reg == @ir.SP &&
        k >= @ir.SLOTS &&
        s.nodes[k - @ir.SLOTS] is Literal(d) &&
        d == width.to_uint64() => (reg, 0UL - d)
      _ => return None
    }
  } else {
    return None
  }
  let mut advance = 0UL
  for (slot, value) in s.writes {
    if slot == @ir.PC {
      continue
    }
    guard slot == @ir.SP && base == slot && value == a else { return None }
    advance = displacement
  }
  Some({ base, displacement, advance, width, })
}

///|
/// The guard checks the entire span against a single page. The first
/// store still supplies the fault address. All values are read before
/// issuing writes, including the successive pre-PUSH stack pointers.
fn covered_stores(steps : Array[@ir.Step], start : Int32) -> Fragment? {
  guard spill(steps[start]) is Some(first) else { return None }
  let mut shift = first.advance
  let mut low = 0
  let mut high = first.width
  let offsets = [0]
  for j = start + 1; j < steps.length(); j = j + 1 {
    guard spill(steps[j]) is Some(next) && next.base == first.base else {
      break
    }
    let delta = (shift + next.displacement - first.displacement).reinterpret_as_int64()
    if delta > high.to_int64() || delta < (low - next.width).to_int64() {
      break
    }
    let a = low.min(delta.to_int())
    let b = high.max(delta.to_int() + next.width)
    if b - a > 4096 {
      break
    }
    low = a
    high = b
    shift += next.advance
    offsets.push(delta.to_int())
  }
  guard offsets.length() > 1 else { return None }
  let end = start + offsets.length()
  let nodes : Array[@ir.Node] = [
    Literal(first.displacement + low.to_int64().reinterpret_as_uint64()),
    Bin(Add, @ir.SLOTS, first.base),
    Check(@ir.SLOTS + 1, high - low, false, true),
  ]
  let stores = []
  let mut sp = @ir.SP
  let mut pc = @ir.PC
  for i, offset in offsets {
    let step = steps[start + i]
    let delta = nodes.length()
    fn resolve(id : Int32) -> Int32 {
      if id == @ir.SP {
        sp
      } else if id == @ir.PC {
        pc
      } else if id >= @ir.SLOTS {
        id + delta
      } else {
        id
      }
    }
    for n in step.nodes {
      nodes.push(
        if n is Check(_, _, _, _) {
          Literal(0UL)
        } else {
          map_inputs(n, resolve)
        },
      )
    }
    let store = step.stores[0]
    stores.push(@ir.Store::{
      ..store,
      address: @ir.SLOTS + 2,
      offset: offset - low,
      value: resolve(store.value),
    })
    for (slot, id) in step.writes {
      if slot == @ir.SP {
        sp = resolve(id)
      } else {
        pc = resolve(id)
      }
    }
  }
  let writes = [(@ir.PC, pc)]
  if sp != @ir.SP {
    writes.push((@ir.SP, sp))
  }
  let step = compact(
    { ..steps[end - 1], pc: steps[start].pc, nodes, writes, stores, },
    None,
    [],
    None,
  )
  Some({
    start,
    end,
    step,
    single_page: [],
    grouped_reads: false,
    grouped_stores: true,
  })
}
