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
  let floats = Some({ inputs, limits: trip_range.input_limits(), images, })
  Some({
    step,
    segments: mask,
    pages: Map([]),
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
