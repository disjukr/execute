// SPDX-License-Identifier: MIT

///|
/// A complete branch path or a balanced self loop. The scalar entry
/// handles a short budget, a page miss and the terminating iteration.
pub(all) struct BranchTrip {
  step : @ir.Step
  flags : DeferredFlags?
  segments : Int32
  // Fixed-length walks can aggregate observations by elapsed fuel.
  // An empty array still describes such a walk when sampling is off.
  fixed : Array[(Int32, UInt64)]?
  budget : Int32
  debit : Int32
  repeat : Int32
  votes : Array[(Int32, Int32)]
  updates : TripUpdates?
  // Dynamic reads confined to one known virtual page, by check ID.
  pages : Map[Int32, UInt64]
  floats : TripFloats?
}

///|
/// The early-exit predicate must hold before reading any data in
/// the latch. Only invariant arithmetic and private translation
/// probes are movable. In particular the field values are mutable.
pub(all) struct TripUpdates {
  keep : Int32
  // A self loop has no early exit and uses -1 for this position.
  first : Int32
  fixed : FixedArray[Bool]
  probes : Map[Int32, TripProbe]
  reads : Map[Int32, WordRead]
}

///|
fn trip_updates(
  s : @ir.Step,
  keep : Int32,
  first : Int32,
  separate~ : Bool = false,
) -> TripUpdates {
  let fixed = trip_constants(s)
  let probes = trip_probes(s, fixed, separate~)
  let reads = Map([])
  for node in s.nodes {
    if node is Load(ptr, _, _) {
      reads[ptr] = word_read(s, ptr, probes)
    }
  }
  { keep, first, fixed, probes, reads, }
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
/// Each speculative read belongs to a dominating block. Arms may
/// contain only total integer operations. In particular neither a
/// speculative load nor a division may execute on an untaken arm.
fn TripBuilder::lift(
  g : TripBuilder,
  index : Int32,
  slots : FixedArray[Int32],
  active : Int32,
  updates~ : Bool = false,
) -> Int32? {
  let (b, mask) = flat_block(g.blocks[index], true)
  g.mask = g.mask | mask
  let v = g.v
  let mut condition = -1
  let last = b.steps.length() - 1
  let limit = if g.header == g.latch { 8 } else if updates { 3 } else { 1 }
  let ids = g.scratch
  for i, s in b.steps {
    guard !s.barrier &&
      s.x87 is None &&
      s.event is None &&
      (!s.branches || i == last) &&
      s.nodes.length() + @ir.SLOTS <= ids.length() else {
      return None
    }
    for slot in 0..<@ir.SLOTS {
      ids[slot] = slots[slot]
    }
    // Record at most one checked operand per latch instruction.
    // Its check ID orders it relative to every earlier store, even
    // if an invariant translation is hoisted in the backend.
    if updates && s.stores.length() > 1 {
      return None
    }
    let mut checked = false
    for j, node in s.nodes {
      match node {
        Check(_, 1 | 2 | 4, false, write) => {
          if updates && checked {
            return None
          }
          checked = true
          guard (!write && (index == g.header || updates)) ||
            (index == g.latch && write) else {
            return None
          }
        }
        Load(pointer, 0, width) => {
          guard (index == g.header || updates) &&
            pointer >= @ir.SLOTS &&
            s.nodes[pointer - @ir.SLOTS] is Check(_, w, false, modified) &&
            (!modified || (updates && s.single_update())) &&
            w == width &&
            g.loads < (if updates { 8 } else { 4 }) else {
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
        g.stores.length() < limit &&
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
/// A loaded cursor can be tested for null before a second comparison
/// decides the backedge. Some CFGs also enter the null test directly
/// and split off the load. Keep that public entry intact. Only a trip
/// through both tests may consume fuel or publish any result.
fn TripBuilder::exit_test(g : TripBuilder) -> Int32? {
  let first = g.blocks[g.header]
  let gate = if first.successors is [pc] {
    guard g.labels.get(pc) is Some(next) && next != g.latch else { return None }
    next
  } else {
    g.header
  }
  let b = g.blocks[gate]
  let end = g.blocks[g.latch].pc
  guard @cfg.two_targets(b) && b.successors.contains(end) else { return None }
  // Preserve a diamond whose other arm rejoins the latch.
  for pc in b.successors {
    if pc != end &&
      g.labels.get(pc) is Some(i) &&
      (i == g.header || g.blocks[i].successors.contains(end)) {
      return None
    }
  }
  Some(gate)
}

///|
fn TripBuilder::guarded(
  g : TripBuilder,
  gate : Int32,
  args : FixedArray[Int32],
  one : Int32,
) -> (Int32, Int32, Int32)? {
  let b = g.blocks[gate]
  let mut count = b.steps.length()
  if gate != g.header {
    count += g.blocks[g.header].steps.length()
    guard g.lift(g.header, args, one) is Some(_) else { return None }
  }
  guard count + g.steps <= 32 &&
    g.lift(gate, args, one) is Some(cond) &&
    cond >= 0 else {
    return None
  }
  let keep = if b.successors[0] == g.blocks[g.latch].pc {
    cond
  } else {
    g.v.fold(Bin(Eq, cond, g.v.add(Literal(0UL))))
  }
  Some((g.v.add(Literal(count.to_uint64())), count, keep))
}

///|
/// An early exit falls back before committing any part of the trip.
/// All committed trips therefore vote for the same ordered edges.
fn TripBuilder::fixed_votes(g : TripBuilder) -> Array[(Int32, UInt64)] {
  let amounts = []
  if g.observe {
    for k, (_, raw) in g.votes {
      let index = raw.to_int()
      let b = g.blocks[index]
      let next = g.votes[(k + 1) % g.votes.length()].1.to_int()
      let word = if !@cfg.two_targets(b) {
        1UL
      } else if g.blocks[next].pc == b.steps[b.steps.length() - 1].next {
        0x100000001UL
      } else {
        0x200000001UL
      }
      amounts.push((index, word))
    }
  }
  amounts
}

///|
fn TripBuilder::finish(g : TripBuilder) -> BranchTrip? {
  let v = g.v
  let one = v.add(Literal(1UL))
  let first = g.blocks[g.header]
  let end = g.blocks[g.latch]
  let len = end.steps.length()
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  let single = g.header == g.latch
  let gate = if single { None } else { g.exit_test() }
  let (work, hi, keep) = match gate {
    Some(gate) => {
      guard g.guarded(gate, args, one) is Some(result) else { return None }
      result
    }
    None if single => (v.add(Literal(0UL)), 0, one)
    None => {
      guard @cfg.two_targets(first) &&
        g.arm(first.pc, args, one) is Some((work, hi)) else {
        return None
      }
      (work, hi, one)
    }
  }
  let start = v.nodes.length()
  // A single block can have its first load in the latch itself.
  // In a branch path we require a dominating read in the header.
  let updates = single ||
    (gate is Some(_) && end.steps.any(s => s.single_update()))
  guard g.lift(g.latch, args, one, updates~) is Some(cond) &&
    g.loads > 0 &&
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
  let (roots, fixed) = if single || gate is Some(_) {
    ([], Some(g.fixed_votes()))
  } else {
    (g.votes, None)
  }
  if updates && !single {
    let mut first = start
    while first < v.nodes.length() && !(v.nodes[first] is Check(_, _, _, _)) {
      first += 1
    }
    guard first < v.nodes.length() else { return None }
    roots.push((keep, 0UL))
    roots.push((@ir.SLOTS + first, 0UL))
  }
  roots.push((v.fold(Bin(Add, work, v.add(Literal(len.to_uint64())))), 0UL))
  roots.push(
    (
      if updates {
        again
      } else {
        v.fold(Select(keep, again, v.add(Literal(0UL))))
      },
      0UL,
    ),
  )
  let pages = Map([])
  let step = compact(
    { ..end.steps[len - 1], nodes: v.nodes, writes, stores: g.stores, },
    Some(v),
    [],
    None,
    guards=Some(roots),
    read_pages=Some(pages),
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
  let updates = if single {
    Some(trip_updates(step, repeat, -1, separate=true))
  } else if updates {
    let first = roots.pop().unwrap().0
    Some(trip_updates(step, roots.pop().unwrap().0, first))
  } else {
    None
  }
  let votes = if g.observe { roots.map(p => (p.1.to_int(), p.0)) } else { [] }
  // An invariant pointer already has a preheader check. Keep each
  // larger span with its original translation, especially if another
  // operand needs to write through it.
  let chosen = Map([])
  for id, base in pages {
    if updates is Some(u) {
      if u.fixed[id] {
        continue
      }
      if u.probes.get(id) is Some(group) &&
        (
          group.anchor != id ||
          group.writes ||
          group.low != 0 ||
          group.high != 4
        ) {
        continue
      }
    }
    chosen[id] = base
  }
  Some({
    step,
    flags,
    segments: g.mask,
    pages: chosen,
    fixed,
    budget: hi + len,
    debit,
    floats: None,
    updates,
    repeat,
    votes,
  })
}

///|
fn TripBuilder::new(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  observe : Bool,
  header : Int32,
  latch : Int32,
) -> TripBuilder {
  {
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
    steps: blocks[latch].steps.length(),
    forks: 0,
    loads: 0,
  }
}

///|
/// A load-dependent address can be checked after the read that
/// produces it. The original header still owns the final iteration.
pub fn indexed_trip32(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  index : Int32,
  observe : Bool,
) -> BranchTrip? {
  let b = blocks[index]
  guard b.steps.length() >= 4 &&
    b.steps.length() <= 32 &&
    @cfg.two_targets(b) &&
    b.successors.contains(b.pc) &&
    b.steps.any(s => !s.stores.is_empty()) else {
    return None
  }
  TripBuilder::new(blocks, labels, observe, index, index).finish()
}

///|
/// Bound cloning in the baseline compiler. Each attempt covers a
/// single latch, up to two binary decisions and 32 instructions.
pub fn private_branches32(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  observe : Bool,
) -> Map[Int32, BranchTrip] {
  let trips = Map([])
  if blocks.length() < 2 || blocks.length() > 40 {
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
        (
          blocks[header].successors.length() == 1 ||
          @cfg.two_targets(blocks[header])
        ) &&
        !blocks[header].successors.contains(pc) &&
        blocks[header].steps.any(s => s.nodes.any(n => n is Load(_, _, _))) else {
        continue
      }
      attempted += 1
      if attempted > 4 {
        return trips
      }
      let g = TripBuilder::new(blocks, labels, observe, header, latch)
      if g.finish() is Some(plan) {
        trips[header] = plan
      }
    }
  }
  trips
}
