// SPDX-License-Identifier: MIT

///|
/// A private trace has no unguarded side entries. A constant may
/// reach an inlined continuation even if the intervening blocks
/// never read that register. Keep the original fragments for replay.
pub(all) struct RegionSchedule {
  parts : Array[Array[Fragment]]
  targets : FixedArray[UInt64?]
  reachable : FixedArray[Bool]
  eliminated : Int32
  reused : Int32
  branches : Int32
}

///|
/// The value numbers name scalar expressions, independently of a
/// particular consumer. Only substitute a live architectural register
/// when every incoming edge still carries the same version or number.
fn RegionGraph::numbers(
  g : RegionGraph,
  unchanged~ : Map[Int32, Int32]? = None,
) -> ValueNumbers? {
  let v : ValueNumbers = {
    names: Map([]),
    expressions: Map([]),
    unchanged,
    first: g.count,
  }
  for block in g.order {
    if block == g.code.length() {
      continue
    }
    let body = g.code[block]
    v.enter(g, body[0].before)
    for item in body {
      let s = item.step
      if s.nodes.any(n => {
          n is SkipIfZero(_, _) ||
          (n is CommitIf(_, writes) && writes.any(w => w.0 < @ir.PC))
        }) {
        return None
      }
      if s.barrier ||
        s.event is Some(_) ||
        s.nodes.any(n => n is Assist(_, _, _, _, _, _, _)) {
        continue
      }
      for (slot, id) in s.writes {
        if slot < @ir.PC || (unchanged is Some(_) && arithmetic_flag(slot)) {
          v.names[item.after.slots[slot]] = v.number(
            item,
            id,
            5,
            flag=arithmetic_flag(slot),
          )
        }
      }
    }
  }
  Some(v)
}

///|
/// Input roots are not available for substitution. A previous
/// calculation may provide its result, never its storage location
/// before another write to that register. Keep all architectural
/// assignments, including ones used only at a recovery point.
fn ValueNumbers::substitute(
  v : ValueNumbers,
  item : RegionStep,
) -> (@ir.Step, Int32) {
  let s = item.step
  let entry = item.before.slots
  let mut aliases : Map[Int32, Int32]? = None
  let mut count = 0
  let mut nodes : Array[@ir.Node]? = None
  for i, n in s.nodes {
    if n is Bin(op, a, b) &&
      op is (Eq | Sub | Xor | Lt) &&
      a < @ir.PC &&
      b < @ir.PC &&
      a != b &&
      v.name(entry[a]) == v.name(entry[b]) {
      let next = match nodes {
        Some(row) => row
        None => s.nodes.copy()
      }
      next[i] = Literal(if op is Eq { 1UL } else { 0UL })
      nodes = Some(next)
      count += 1
      continue
    }
    guard n is (Bin(_, _, _) | SignExtend(_, _)) else { continue }
    let id = i + @ir.SLOTS
    let number = v.number(item, id, 5)
    if number < v.first {
      continue
    }
    for slot in 0..<@ir.PC {
      if v.name(entry[slot]) == number {
        let map = match aliases {
          Some(m) => m
          None => Map([])
        }
        map[id] = slot
        aliases = Some(map)
        count += 1
        break
      }
    }
  }
  guard count != 0 else { return (s, 0) }
  let body = nodes.unwrap_or(s.nodes)
  if aliases is Some(map) {
    fn old(id : Int32) -> Int32 {
      map.get(id).unwrap_or(id)
    }
    (
      {
        ..s,
        nodes: body.map(n => map_inputs(n, old)),
        writes: s.writes.map(w => (w.0, old(w.1))),
      },
      count,
    )
  } else {
    ({ ..s, nodes: body, }, count)
  }
}

///|
/// A block with no active predecessor is unreachable. On a live
/// edge a missing fact is overdefined. Once a definition has lost
/// its constant, it can never acquire a different one. Reschedule
/// only consumers of that version, including dependent phis.
priv struct Sparse {
  incoming : FixedArray[UInt64]
  ready : FixedArray[Bool]
  work : Array[Int32]
  known : Map[Int32, UInt64]
  users : Map[Int32, Array[Int32]]
}

///|
fn Sparse::schedule(f : Sparse, block : Int32) -> Unit {
  if f.incoming[block] != 0UL && !f.ready[block] {
    f.work.push(block)
    f.ready[block] = true
  }
}

///|
fn Sparse::use_value(f : Sparse, value : Int32, block : Int32) -> Unit {
  if value < @ir.SLOTS {
    return
  }
  if f.users.get(value) is Some(list) {
    if list.last() != Some(block) {
      list.push(block)
    }
  } else {
    f.users[value] = [block]
  }
}

///|
fn Sparse::update(
  f : Sparse,
  value : Int32,
  literal : UInt64?,
  first : Bool,
) -> Unit {
  if first {
    if literal is Some(x) {
      f.known[value] = x
    }
  } else if f.known.get(value) is Some(x) && literal != Some(x) {
    f.known.remove(value)
    if f.users.get(value) is Some(rows) {
      for user in rows {
        f.schedule(user)
      }
    }
  }
}

///|
fn Sparse::join(f : Sparse, phi : Phi, pred : Array[Int32]) -> UInt64? {
  let mut value = None
  for i, parent in pred {
    guard (f.incoming[phi.block] & (1UL << parent)) != 0UL else { continue }
    guard f.known.get(phi.args[i]) is Some(word) &&
      (value is None || value == Some(word)) else {
      return None
    }
    value = Some(word)
  }
  value
}

///|
fn scalar_slot(id : Int32) -> Bool {
  id < @ir.PC || arithmetic_flag(id)
}

///|
fn RegionStep::simple(item : RegionStep) -> Bool {
  !item.raw_inputs &&
  item.effects.is_empty() &&
  item.step.nodes.all(pure_integer)
}

///|
/// Reuse the existing fragment folder and its post-fold DCE. Do not
/// materialize a new instruction stream or speculate through an
/// effect. Faults, stores, partial assignments and short budgets still
/// commit at the same boundary with the same architectural outputs.
fn Sparse::fold(
  f : Sparse,
  item : RegionStep,
  s : @ir.Step,
  substitutions : Int32,
  first : Bool,
) -> @ir.Step {
  let mut named = false
  s.each_input(id => {
    if scalar_slot(id) && f.known.contains(item.value(id)) {
      named = true
    }
  })
  let reduced = if substitutions > 0 || named {
    let facts = FixedArray::make(@ir.SLOTS, any_bits)
    for slot in 0..<(@ir.OF + 1) {
      if f.known.get(item.value(slot)) is Some(k) {
        facts[slot] = exact(k)
      }
    }
    fuse([s], 0, 1, facts, None).0.step
  } else {
    s
  }
  for (slot, _) in item.step.writes {
    guard scalar_slot(slot) else { continue }
    let mut id = slot
    for (dst, value) in reduced.writes {
      if dst == slot {
        id = value
        break
      }
    }
    let constant = if id < @ir.SLOTS {
      f.known.get(item.value(id))
    } else if reduced.nodes[id - @ir.SLOTS] is Literal(k) {
      Some(k)
    } else {
      None
    }
    f.update(item.after.slots[slot], constant, first)
  }
  reduced
}

///|
fn RegionGraph::sparse(
  g : RegionGraph,
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  v : ValueNumbers,
  checked~ : Bool = false,
) -> RegionSchedule? {
  let n = blocks.length()
  guard n >= 2 && n <= 63 && g.count <= 8192 else { return None }
  let f : Sparse = {
    incoming: FixedArray::make(n, 0UL),
    ready: FixedArray::make(n, false),
    work: [],
    known: Map([]),
    users: Map([]),
  }
  let succ = Array::makei(n + 1, _ => [])
  let reads : Map[(Int32, Int32), (Fragment, Int32)]? = if checked {
    Some(Map([]))
  } else {
    None
  }
  let mut reuse = 0
  let mut possible = false
  let mut budget = 4096
  // Renamed pure operands are independent of the constant lattice.
  // Keep the substitutions across revisits. A loop can lose an
  // initial constant as soon as its latch becomes executable.
  let source : Array[Array[(@ir.Step, Int32)?]] = []
  for b, body in g.code {
    for parent in g.pred[b] {
      succ[parent].push(b)
    }
    let row = []
    for index, item in body {
      let s = item.step
      if s.nodes.any(node => {
          node is CommitIf(_, writes) && writes.any(w => arithmetic_flag(w.0))
        }) {
        return None
      }
      if item.simple() {
        budget -= s.nodes.length()
        guard budget >= 0 else { return None }
        let (folded, copies) = v.substitute(item)
        let (folded, same) = if checked {
          v.same_flags(item, folded)
        } else {
          (folded, 0)
        }
        let copies = copies + same
        reuse += copies
        row.push(Some((folded, copies)))
        if same > 0 {
          // fold() forwards the incoming value when a write has gone
          // away. A backedge can invalidate that implicit operand.
          for (slot, _) in s.writes {
            if arithmetic_flag(slot) && !folded.writes.any(w => w.0 == slot) {
              f.use_value(item.value(slot), b)
            }
          }
        }
        folded.each_input(id => {
          if scalar_slot(id) {
            f.use_value(item.value(id), b)
          }
        })
        for (slot, id) in folded.writes {
          if scalar_slot(slot) &&
            id >= @ir.SLOTS &&
            folded.nodes[id - @ir.SLOTS] is Literal(_) {
            possible = true
          }
        }
      } else {
        if reads is Some(projections) {
          budget -= s.nodes.length()
          guard budget >= 0 else { return None }
          if v.checked_read(item, parts[b][index]) is Some((part, copies)) {
            projections[(b, index)] = (part, copies)
            reuse += copies
          }
        }
        row.push(None)
      }
    }
    source.push(row)
  }
  guard possible || reuse != 0 else { return None }
  for _, phi in g.phis {
    if scalar_slot(phi.slot) {
      for arg in phi.args {
        f.use_value(arg, phi.block)
      }
    }
  }
  let visited = FixedArray::make(n, false)
  let targets : FixedArray[UInt64?] = FixedArray::make(n, None)
  let updated = parts.copy()
  for b in succ[n] {
    f.incoming[b] = 1UL << n
    f.schedule(b)
  }
  for pos = 0; pos < f.work.length(); pos = pos + 1 {
    guard pos < 4 * n else { return None }
    let b = f.work[pos]
    f.ready[b] = false
    let first = !visited[b]
    visited[b] = true
    let body = g.code[b]
    for slot in 0..<(@ir.OF + 1) {
      let id = body[0].before.slots[slot]
      if scalar_slot(slot) && g.phis.get(id) is Some(phi) && phi.block == b {
        f.update(id, f.join(phi, g.pred[b]), first)
      }
    }
    let row = parts[b].copy()
    for i, item in body {
      guard source[b][i] is Some((s, copies)) else {
        if reads is Some(projections) &&
          projections.get((b, i)) is Some((part, _)) {
          row[i] = part
        }
        continue
      }
      budget -= s.nodes.length()
      guard budget >= 0 else { return None }
      let step = f.fold(item, s, copies, first)
      row[i] = { ..row[i], step, }
    }
    updated[b] = row
    let end = row.length() - 1
    if @cfg.two_targets(blocks[b]) && source[b][end] is Some(_) {
      targets[b] = @cfg.fixed_target(row[end].step)
    }
    for dst in succ[b] {
      if targets[b] is Some(pc) && pc != blocks[dst].pc {
        continue
      }
      let bit = 1UL << b
      if (f.incoming[dst] & bit) == 0UL {
        f.incoming[dst] = f.incoming[dst] | bit
        f.schedule(dst)
      }
    }
  }
  let mut eliminated = 0
  let mut branches = 0
  let mut reused = 0
  for b, row in updated {
    guard visited[b] else { continue }
    for i, fragment in row {
      let source = match source[b][i] {
        Some((_, count)) => Some(count)
        None =>
          if reads is Some(projections) {
            projections.get((b, i)).map(found => found.1)
          } else {
            None
          }
      }
      if source is Some(count) {
        eliminated += parts[b][i].step.nodes.length() -
          fragment.step.nodes.length()
        reused += count
      }
    }
    if targets[b] is Some(_) &&
      @cfg.fixed_target(parts[b][row.length() - 1].step) is None {
      branches += 1
    }
  }
  guard eliminated >= 0 && eliminated + reused + branches > 0 else {
    return None
  }
  Some({
    parts: updated,
    targets,
    reachable: visited,
    eliminated,
    reused,
    branches,
  })
}

///|
/// Keep all layout labels and their original fallback fragments. A
/// proven branch changes the set of live SSA predecessors. Rebuild
/// only on a useful change and validate the new uses and recovery
/// maps before making any of them available to code generation.
fn RegionSchedule::verify(
  plan : RegionSchedule,
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
) -> RegionGraph? {
  let reduced = Array::makei(blocks.length(), i => {
    let b = blocks[i]
    if !plan.reachable[i] {
      { ..b, successors: [], }
    } else if plan.targets[i] is Some(pc) {
      { ..b, successors: [pc], }
    } else {
      b
    }
  })
  let direct = Array::makei(edges.length(), i => {
    let e = edges[i]
    if !plan.reachable[i] || (plan.targets[i] is Some(pc) && pc != e.expected) {
      { ..e, transfer: Exit, }
    } else {
      e
    }
  })
  region_graph(reduced, plan.parts, direct)
}
