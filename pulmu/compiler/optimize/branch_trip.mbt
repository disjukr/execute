// SPDX-License-Identifier: MIT

///|
/// A complete, repeatable diamond. The scalar entry remains responsible
/// for a short budget, a page miss, and the terminating iteration.
pub(all) struct BranchTrip {
  step : @ir.Step
  flags : DeferredFlags?
  segments : Int32
  budget : Int32
  debit : Int32
  repeat : Int32
  votes : Array[(Int32, Int32)]
}

///|
priv struct TripBuilder {
  blocks : Array[@cfg.Block]
  labels : Map[UInt64, Int32]
  observe : Bool
  scratch : FixedArray[Int32]
  header : Int32
  latch : Int32
  v : Values
  stores : Array[@ir.Store]
  votes : Array[(Int32, UInt64)]
  mut mask : Int32
  mut steps : Int32
  mut forks : Int32
  mut loads : Int32
}

///|
/// Every speculative access belongs to a dominating block. Arms may
/// contain only total integer operations. In particular neither a
/// speculative load nor a division may execute on an untaken arm.
fn TripBuilder::lift(
  g : TripBuilder,
  index : Int32,
  slots : FixedArray[Int32],
  active : Int32,
) -> Int32? {
  let (b, mask) = flat_block(g.blocks[index], true)
  g.mask = g.mask | mask
  let v = g.v
  let mut condition = -1
  let last = b.steps.length() - 1
  let ids = g.scratch
  for i, s in b.steps {
    guard !s.barrier &&
      s.event is None &&
      (!s.branches || i == last) &&
      s.nodes.length() + @ir.SLOTS <= ids.length() else {
      return None
    }
    for slot in 0..<@ir.SLOTS {
      ids[slot] = slots[slot]
    }
    for j, node in s.nodes {
      match node {
        Check(_, 1 | 2 | 4, false, write) => {
          guard (index == g.header && !write) || (index == g.latch && write) else {
            return None
          }
        }
        Load(pointer, 0, width) => {
          guard index == g.header &&
            pointer >= @ir.SLOTS &&
            s.nodes[pointer - @ir.SLOTS] is Check(_, w, false, false) &&
            w == width &&
            g.loads < 4 else {
            return None
          }
          g.loads += 1
        }
        _ => if !pure_integer(node) { return None }
      }
      ids[@ir.SLOTS + j] = v.fold(map_inputs(node, x => ids[x]))
    }
    for store in s.stores {
      guard index == g.latch &&
        g.stores.is_empty() &&
        store.offset == 0 &&
        store.address >= @ir.SLOTS &&
        s.nodes[store.address - @ir.SLOTS] is Check(_, w, false, true) &&
        w == store.bytes else {
        return None
      }
      g.stores.push({
        ..store,
        address: ids[store.address],
        value: ids[store.value],
      })
    }
    for (slot, id) in s.writes {
      if slot == @ir.PC {
        if id >= @ir.SLOTS && s.nodes[id - @ir.SLOTS] is Select(c, _, _) {
          condition = ids[c]
        }
      } else {
        guard slot < 8 || (slot >= @ir.CF && slot <= @ir.OF) else {
          return None
        }
        slots[slot] = ids[id]
      }
    }
  }
  let terminal = b.steps[last]
  let one = v.add(Literal(1UL))
  // A conditional transfer records one visit in the low word
  // and one plus its taken bit in the high word. A skipped arm must
  // contribute zero, even when its arithmetic has been speculated.
  let vote = if @cfg.two_targets(b) {
    guard condition >= 0 else { return None }
    fn amount(pc : UInt64) -> Int32 {
      v.add(
        Literal(if pc == terminal.next { 0x100000001UL } else { 0x200000001UL }),
      )
    }
    guard b.successors.contains(terminal.next) else { return None }
    v.fold(Select(condition, amount(b.successors[0]), amount(b.successors[1])))
  } else {
    guard b.successors is [pc] && @cfg.fixed_target(terminal) == Some(pc) else {
      return None
    }
    one
  }
  let zero = v.add(Literal(0UL))
  g.votes.push(
    (
      if g.observe {
        v.fold(Select(active, vote, zero))
      } else {
        zero
      },
      index.to_uint64(),
    ),
  )
  Some(condition)
}

///|
/// Stop both arms *before* the shared latch. A second visit to another
/// block would require a join or an inner loop, neither is a diamond.
fn TripBuilder::arm(
  g : TripBuilder,
  pc : UInt64,
  slots : FixedArray[Int32],
  active : Int32,
) -> (Int32, Int32)? {
  let v = g.v
  let zero = v.add(Literal(0UL))
  guard g.labels.get(pc) is Some(index) else { return None }
  if index == g.latch {
    return Some((zero, 0))
  }
  let b = g.blocks[index]
  g.steps += b.steps.length()
  guard g.votes.length() < 6 &&
    g.steps <= 32 &&
    !g.votes.any(p => p.1.to_int() == index) &&
    g.lift(index, slots, active) is Some(cond) else {
    return None
  }
  let count = b.steps.length()
  let work = v.add(Literal(count.to_uint64()))
  if b.successors is [next] {
    guard g.arm(next, slots, active) is Some((cost, limit)) else { return None }
    return Some((v.fold(Bin(Add, work, cost)), count + limit))
  }
  g.forks += 1
  guard g.forks <= 2 && b.successors is [yes, no] else { return None }
  let other = FixedArray::makei(@ir.SLOTS, i => slots[i])
  guard g.arm(yes, slots, v.fold(Select(cond, active, zero))) is Some((a, x)) &&
    g.arm(no, other, v.fold(Select(cond, zero, active))) is Some((b, y)) else {
    return None
  }
  for i in 0..<(@ir.OF + 1) {
    if slots[i] != other[i] {
      slots[i] = v.fold(Select(cond, slots[i], other[i]))
    }
  }
  Some((v.fold(Bin(Add, work, v.fold(Select(cond, a, b)))), count + x.max(y)))
}

///|
fn TripBuilder::finish(g : TripBuilder) -> BranchTrip? {
  let v = g.v
  let one = v.add(Literal(1UL))
  let first = g.blocks[g.header]
  let end = g.blocks[g.latch]
  let len = end.steps.length()
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  guard g.arm(first.pc, args, one) is Some((work, hi)) &&
    g.loads > 0 &&
    g.lift(g.latch, args, one) is Some(cond) &&
    cond >= 0 else {
    return None
  }
  let again = if end.successors[0] == first.pc {
    cond
  } else {
    v.fold(Bin(Eq, cond, v.add(Literal(0UL))))
  }
  let writes = []
  for i in 0..<(@ir.OF + 1) {
    if args[i] != i {
      writes.push((i, args[i]))
    }
  }
  let roots = g.votes
  roots.push((v.fold(Bin(Add, work, v.add(Literal(len.to_uint64())))), 0UL))
  roots.push((again, 0UL))
  let step = compact(
    { ..end.steps[len - 1], nodes: v.nodes, writes, stores: g.stores, },
    Some(v),
    [],
    None,
    guards=Some(roots),
  )
  // Incoming flags may still be represented by a recovery program.
  let mut valid = true
  fn check(id : Int32) -> Unit {
    if id >= 8 && id < @ir.SLOTS {
      valid = false
    }
  }
  for n in step.nodes {
    n.each_input(check)
  }
  for (_, id) in step.writes {
    check(id)
  }
  for store in step.stores {
    check(store.value)
  }
  for (id, _) in roots {
    check(id)
  }
  guard valid && step.nodes.length() <= 144 else { return None }
  let repeat = roots.pop().unwrap().0
  let debit = roots.pop().unwrap().0
  // The recovery graph must leave control, feedback and budget
  // expressions available until the successful backedge commits.
  let extra = Some([debit, repeat] + roots.map(p => p.0))
  let flags = match split_flags(step, _ => true, covered=true, extra~) {
    Some(_) as plan => plan
    // INC and DEC can leave a carry from an unrelated expression.
    // Materialize that bit if it would overflow the capture bank.
    None => split_flags(step, slot => slot != @ir.CF, covered=true, extra~)
  }
  let votes = if g.observe { roots.map(p => (p.1.to_int(), p.0)) } else { [] }
  Some({
    step,
    flags,
    segments: g.mask,
    budget: hi + len,
    debit,
    repeat,
    votes,
  })
}

///|
/// Bound cloning in the baseline compiler. Each attempt covers a
/// single shared latch, up to two binary decisions and 32 instructions.
pub fn private_branches32(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  observe : Bool,
) -> Map[Int32, BranchTrip] {
  let trips = Map([])
  if blocks.length() < 3 || blocks.length() > 40 {
    return trips
  }
  let mut attempted = 0
  for latch, b in blocks {
    guard @cfg.two_targets(b) &&
      !b.successors.contains(b.pc) &&
      b.steps.length() <= 12 else {
      continue
    }
    for pc in b.successors {
      guard labels.get(pc) is Some(header) &&
        !trips.contains(header) &&
        blocks[header].steps.length() <= 24 &&
        @cfg.two_targets(blocks[header]) &&
        !blocks[header].successors.contains(pc) &&
        blocks[header].steps.any(s => s.nodes.any(n => n is Load(_, _, _))) else {
        continue
      }
      attempted += 1
      if attempted > 4 {
        return trips
      }
      let g : TripBuilder = {
        blocks,
        labels,
        observe,
        header,
        latch,
        scratch: FixedArray::make(@ir.SLOTS + 96, 0),
        v: {
          nodes: [],
          seen: Map([]),
          facts: [],
          inputs: FixedArray::make(@ir.SLOTS, any_bits),
        },
        stores: [],
        votes: [],
        mask: 0,
        steps: b.steps.length(),
        forks: 0,
        loads: 0,
      }
      if g.finish() is Some(plan) {
        trips[header] = plan
      }
    }
  }
  trips
}
