// SPDX-License-Identifier: MIT

///|
/// A private self edge uses live GPR values at each original operand.
/// Keep the effective address modulo 2^32, including scaled indices,
/// negative displacements and bases loaded earlier in this trip.
fn LeafBuilder::trip_address(
  g : LeafBuilder,
  state : LeafState,
  step : @ir.Step,
  id : Int32,
) -> Int32? {
  guard range_form(step, id) is Some(form) &&
    (
      form.masked ||
      (form.row.bias <= 0xffffffffUL && form.row.terms.all(x => x == 0UL))
    ) else {
    return None
  }
  let v = g.v
  let mut addr = v.add(Literal(form.row.bias & 0xffffffffUL))
  for r, coefficient in form.row.terms {
    let scale = coefficient & 0xffffffffUL
    if scale != 0UL {
      guard r < 8 else { return None }
      let term = if scale == 1UL {
        state.regs[r]
      } else {
        v.binary(Mul, state.regs[r], v.add(Literal(scale)))
      }
      addr = v.binary(Add, addr, term)
    }
  }
  Some(v.binary(And, addr, v.add(Literal(0xffffffffUL))))
}

///|
pub(all) struct TripFloats {
  inputs : FixedArray[Bool]
  limits : (UInt64, UInt64)
  images : UInt64
  probes : Map[Int32, TripProbe]
  hazards : Map[Int32, Array[@ir.Store]]
}

///|
/// Two inputs on a 2^-63 grid have an exact product on the smallest
/// normal grid. Addition and multiplication propagate the exponent
/// bound independently. Reject a graph once a result could escape.
let trip_range : Binary32 = { unit: -63, top: 40, }

///|
/// A dense self loop whose stores are conditional on taking the
/// backedge. Keep the terminating trip on the original path, including
/// its fallthrough and precise budget and operand exits.
pub fn float_trip32(
  block : @cfg.Block,
  index : Int32,
  observe : Bool,
  evidence : Map[UInt64, Int32]?,
) -> BranchTrip? {
  let count = block.steps.length()
  guard count >= 8 &&
    count <= 64 &&
    block.successors.contains(block.pc) &&
    @cfg.two_targets(block) else {
    return None
  }
  let (b, mask) = flat_block(block, true)
  let (g, state) = begin_leaf(Map([]), false, trip=true)
  let v = g.v
  let regs = state.regs
  for i, step in b.steps {
    guard !step.barrier &&
      step.event is None &&
      (i + 1 == count || !step.branches) else {
      return None
    }
    if step.x87 is Some((op, opcode)) {
      guard !step.branches &&
        !(op is Compare(_, _, _, _)) &&
        !(evidence is Some(map) &&
        map.get(step.pc) is Some(bits) &&
        (bits & (@ir.X87_REJECTED | @ir.X87_WIDE)) != 0) &&
        g.floating(state, step, op, opcode) else {
        return None
      }
    } else {
      let mut ok = true
      step.each_input(id => {
        if id >= 8 && id < @ir.SLOTS && !(id >= @ir.CF && id <= @ir.OF) {
          ok = false
        }
      })
      guard ok && g.integer(state, step) else { return None }
    }
  }
  let stack = state.stack
  let pc = regs[@ir.PC]
  guard stack.height == 0 &&
    stack.occupied == 0 &&
    !state.rounded &&
    state.stores.length() > 0 &&
    state.stores.length() <= 6 &&
    g.reals.length() > 0 &&
    g.reads.length() <= 26 &&
    pc >= @ir.SLOTS &&
    v.nodes[pc - @ir.SLOTS] is Select(cond, yes, no) &&
    yes >= @ir.SLOTS &&
    no >= @ir.SLOTS &&
    v.nodes[yes - @ir.SLOTS] is CodeAddress(a) &&
    v.nodes[no - @ir.SLOTS] is CodeAddress(c) &&
    a != c &&
    (a == block.pc || c == block.pc) &&
    b.successors.contains(b.steps[count - 1].next) else {
    return None
  }
  let last = b.steps[count - 1]
  let again = if a == block.pc {
    cond
  } else {
    v.binary(Eq, cond, v.add(Literal(0UL)))
  }
  // Even a dead floating operand could raise an exception. Keep
  // every original input and carry its new SSA number through DCE.
  let roots = [(again, 0UL), (v.add(Literal(count.to_uint64())), 0UL)]
  for id, _ in g.reals {
    roots.push((id, 0UL))
  }
  // Each operation preserves the condition codes except C1. The last
  // non-rounding operation clears C1 and a balanced trip preserves TOP.
  regs[@ir.FSW] = v.binary(And, @ir.FSW, v.add(Literal(0xfdffUL)))
  let writes = []
  for slot in 0..<@ir.SLOTS {
    if regs[slot] != slot && slot != @ir.PC {
      writes.push((slot, regs[slot]))
    }
  }
  let mut images = 0UL
  for i, id in stack.slots {
    if id >= 0 {
      images = images | (1UL << (i * 8))
      writes.push((@ir.ST + i * 2, id))
    }
  }
  let stores : Array[@ir.Store] = state.stores.map(s => {
    address: s.span,
    bytes: 4,
    offset: 0,
    value: s.value,
  })
  let step = compact(
    { ..last, nodes: v.nodes, stores, writes, },
    Some(v),
    [],
    None,
    guards=Some(roots),
  )
  // An integer expression depending on flags from before the trip
  // might have to run the previous block's deferred flag program.
  let mut valid = true
  fn check(id : Int32) -> Unit {
    if id >= 8 && id < @ir.SLOTS && id != @ir.FSW {
      valid = false
    }
  }
  step.each_input(check)
  check(roots[0].0)
  guard valid && step.nodes.length() <= 216 else { return None }
  let inputs = FixedArray::make(@ir.SLOTS + step.nodes.length(), false)
  for i in 2..<roots.length() {
    inputs[roots[i].0] = true
  }
  let repeat = roots[0].0
  let debit = roots[1].0
  let fixed = if observe {
    [(index, if last.next == b.pc { 0x100000001UL } else { 0x200000001UL })]
  } else {
    []
  }
  let updates = trip_updates(step, repeat, -1)
  let probes = trip_probes(step, updates)
  let floats = Some({
    inputs,
    limits: trip_range.input_limits(),
    images,
    probes,
    hazards: trip_hazards(step, probes),
  })
  Some({
    step,
    segments: mask,
    fixed: Some(fixed),
    budget: count,
    repeat,
    debit,
    updates: Some(updates),
    flags: split_flags(
      step,
      _ => true,
      covered=true,
      extra=Some([repeat, debit]),
      floats=true,
    ),
    votes: [],
    floats,
  })
}

///|
/// A dword probe can cover neighbours with the same affine address
/// modulo 2^32. The anchor's entire interval must fit on one page.
/// Keep a separate SSA pointer for each original point in store order.
pub(all) struct TripProbe {
  anchor : Int32
  delta : Int32
  low : Int32
  high : Int32
}

///|
fn trip_probes(s : @ir.Step, updates : TripUpdates) -> Map[Int32, TripProbe] {
  let forms : Array[Linear?] = Array::makei(@ir.SLOTS, i => {
    if i < 8 {
      Some({ row: Row::register(i), narrow: false, masked: false, })
    } else {
      None
    }
  })
  let groups : Array[(Int32, Row)] = []
  let probes : Map[Int32, TripProbe] = Map([])
  for i, node in s.nodes {
    let id = i + @ir.SLOTS
    forms.push(linear_node(node, forms, s.nodes))
    guard node is Check(addr, 4, false, _) && forms[addr] is Some(form) else {
      continue
    }
    let row = form.row
    let mut shared = false
    for (p, base) in groups {
      let delta = (row.bias - base.bias).to_int()
      if delta >= -128 &&
        delta <= 128 &&
        updates.fixed[id] == updates.fixed[p] &&
        base.same(row, 0xffffffffUL) {
        let old = probes[p]
        probes[p] = {
          ..old,
          low: old.low.min(delta),
          high: old.high.max(delta + 4),
        }
        probes[id] = { anchor: p, delta, low: 0, high: 0, }
        shared = true
        break
      }
    }
    if !shared {
      groups.push((id, row))
      probes[id] = { anchor: id, delta: 0, low: 0, high: 4, }
    }
  }
  probes
}

///|
/// Consecutive stores in the same checked interval can share one
/// collision check. Preserve their SSA order for later loads and
/// for the actual writes. Distinct virtual pages may still alias.
fn trip_hazards(
  s : @ir.Step,
  probes : Map[Int32, TripProbe],
) -> Map[Int32, Array[@ir.Store]] {
  let hazards : Map[Int32, Array[@ir.Store]] = Map([])
  for node in s.nodes {
    guard node is Load(ptr, _, _) else { continue }
    let prior : Array[@ir.Store] = []
    for w in s.stores {
      if w.address >= ptr {
        break
      }
      if probes.get(w.address) is Some(write) {
        if probes.get(ptr) is Some(read) &&
          read.anchor == write.anchor &&
          (write.delta + 4 <= read.delta || read.delta + 4 <= write.delta) {
          continue
        }
        if prior.last() is Some(last) &&
          probes.get(last.address) is Some(base) &&
          write.anchor == base.anchor &&
          write.delta == base.delta + last.bytes {
          prior[prior.length() - 1] = { ..last, bytes: last.bytes + 4, }
          continue
        }
      }
      prior.push(w)
    }
    hazards[ptr] = prior
  }
  hazards
}
