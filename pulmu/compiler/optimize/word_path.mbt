// SPDX-License-Identifier: MIT

///|
/// A mispredicted branch or return can leave before the caller. Keep
/// exactly the register versions and the ordered prefix of stores that
/// belong to this edge. A failed memory probe never takes this exit.
pub(all) struct WordExit {
  pc : UInt64
  retired : Int32
  stores : Int32
  writes : Array[(Int32, Int32)]
}

///|
pub(all) struct WordPath {
  step : @ir.Step
  count : Int32
  last : UInt64
  exits : Map[Int32, WordExit]
  probes : Map[Int32, TripProbe]
  fixed : FixedArray[Bool]
  reads : Map[Int32, WordRead]
}

///|
priv struct WordBuilder {
  v : Values
  stores : Array[@ir.Store]
  slots : FixedArray[Int32]
  ids : Array[Int32]
}

///|
/// Keep checks in instruction order. A memory PUSH can read one
/// operand before checking the stack destination. The sole writable
/// check is always last, so its ID orders the store against every read.
/// An unlocked update reads the old value through that same check.
fn WordBuilder::lift(g : WordBuilder, s : @ir.Step) -> Bool {
  guard s.event is None &&
    !s.barrier &&
    s.x87 is None &&
    s.stores.length() <= 1 &&
    s.writes.all(w => {
      w.0 < 8 || w.0 == @ir.PC || (w.0 >= @ir.CF && w.0 <= @ir.OF)
    }) else {
    return false
  }
  fn resolve(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      g.slots[id]
    } else {
      g.ids[id - @ir.SLOTS]
    }
  }
  g.ids.clear()
  let mut reading = false
  let mut writing = false
  for node in s.nodes {
    match node {
      Check(_, 1 | 2 | 4, false, write) => {
        guard !writing && (write || !reading) else { return false }
        writing = write
        reading = !write
      }
      Load(p, 0, w) => {
        guard p >= @ir.SLOTS &&
          s.nodes[p - @ir.SLOTS] is Check(_, width, false, write) &&
          w == width &&
          (if write { s.single_update() } else { reading }) else {
          return false
        }
      }
      _ => if !pure_integer(node) { return false }
    }
    g.ids.push(g.v.fold(map_inputs(node, resolve)))
  }
  for w in s.stores {
    guard w.offset == 0 &&
      w.address >= @ir.SLOTS &&
      s.nodes[w.address - @ir.SLOTS] is Check(_, bytes, false, true) &&
      bytes == w.bytes else {
      return false
    }
    g.stores.push({ ..w, address: resolve(w.address), value: resolve(w.value), })
  }
  commit_versions(g.slots, s, resolve)
  true
}

///|
/// The deferred flag tag can describe the incoming bank or a complete
/// replacement. Do not leave a partial bank on a side exit.
fn complete_word_flags(writes : Array[(Int32, Int32)]) -> Bool {
  let mut flags = 0
  for (id, _) in writes {
    if id >= @ir.CF && id <= @ir.OF {
      flags += 1
    }
  }
  flags == 0 || flags == 6
}

///|
/// A known conditional needs only its predicate and the cold PC.
/// Every other transfer compares the actual computed PC. TrapIf is
/// internal to this plan and cannot be confused with a guest trap:
/// lift rejected every source trap before this point.
fn WordBuilder::transfer(g : WordBuilder, target : Int32) -> Int32? {
  let v = g.v
  let pc = g.slots[@ir.PC]
  let zero = v.add(Literal(0UL))
  if pc >= @ir.SLOTS &&
    v.nodes[pc - @ir.SLOTS] is Select(cond, yes, no) &&
    (yes == target || no == target) {
    let other = if yes == target { no } else { yes }
    if other != target &&
      other >= @ir.SLOTS &&
      v.nodes[other - @ir.SLOTS] is CodeAddress(cold) &&
      v.nodes[target - @ir.SLOTS] is CodeAddress(hot) &&
      ((cold ^ hot) & 0xffffffffUL) != 0UL {
      g.slots[@ir.PC] = other
      let fail = if yes == target { v.binary(Eq, cond, zero) } else { cond }
      return Some(v.add(TrapIf(fail, 18)))
    }
  }
  let matches = v.binary(Eq, pc, target)
  if v.constant(matches) == Some(0UL) {
    return None
  }
  Some(v.add(TrapIf(v.binary(Eq, matches, zero), 18)))
}

///|
priv enum WordRoute {
  Profiled(Int32)
  Calls
  Continuation
}

///|
/// Use the original instructions, independently of any facts inferred
/// for an interior label. The next block is reached only after its
/// predecessor has proved the actual destination.
fn word_path32(
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
  route : WordRoute,
) -> WordPath? {
  let n = edges.length()
  guard n == blocks.length() &&
    n >= 3 &&
    n <= 16 &&
    edges[n - 1].transfer is Exit &&
    edges[n - 1].retired >= 9 &&
    edges[n - 1].retired <= 68 &&
    (route is Continuation || edges.any(e => e.transfer is Return)) else {
    return None
  }
  let v : Values = {
    nodes: [],
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let slots = FixedArray::makei(@ir.SLOTS, i => i)
  let g : WordBuilder = { v, slots, stores: [], ids: [], }
  let roots : Array[(Int32, UInt64)] = []
  let prefix = []
  let mut count = 0
  for i, b in blocks {
    let edge = edges[i]
    guard !b.steps.is_empty() else { return None }
    for j, s in b.steps {
      guard (!s.branches || j + 1 == b.steps.length()) && g.lift(s) else {
        return None
      }
      count += 1
    }
    guard count == edge.retired else { return None }
    if i + 1 == n {
      break
    }
    guard edge.expected == blocks[i + 1].pc else { return None }
    let target = v.add(CodeAddress(edge.expected))
    if slots[@ir.PC] == target {
      continue
    }
    guard g.transfer(target) is Some(check) else { return None }
    // A baseline can redispatch even to an interior label. A profiled
    // route only leaves early at its outer return or an independent
    // branch outside the selected blocks.
    let side_exit = match route {
      Calls => edge.transfer is Conditional
      Continuation => false
      Profiled(suffix) =>
        i + 1 <= suffix &&
        (
          (i + 1 == suffix && edge.transfer is Return) ||
          (
            edge.transfer is Conditional &&
            !b.successors.any(pc => {
              pc != edge.expected && blocks.any(bb => bb.pc == pc)
            })
          )
        )
    }
    if side_exit && prefix.length() < 4 {
      let writes = changed_versions(slots)
      if complete_word_flags(writes) {
        prefix.push(
          (roots.length(), b.pc, count, g.stores.length(), writes.length()),
        )
        roots.push((check, 0UL))
        for (slot, id) in writes {
          roots.push((id, slot.to_uint64()))
        }
      }
    }
    slots[@ir.PC] = target
  }
  guard !g.stores.is_empty() && g.stores.length() <= 20 else { return None }
  let last = blocks[n - 1]
  let step = compact(
    {
      ..last.steps.last().unwrap(),
      pc: blocks[0].pc,
      nodes: v.nodes,
      writes: changed_versions(slots),
      stores: g.stores,
    },
    Some(v),
    [],
    None,
    guards=Some(roots),
  )
  let mut valid = true
  fn check(id : Int32) -> Unit {
    if id >= 8 && id < @ir.SLOTS {
      valid = false
    }
  }
  step.each_input(check)
  for (id, _) in roots {
    check(id)
  }
  guard valid && step.nodes.length() <= 320 && complete_word_flags(step.writes) else {
    return None
  }
  let exits : Map[Int32, WordExit] = Map([])
  for (start, pc, retired, stores, size) in prefix {
    let writes = Array::makei(size, i => {
      (roots[start + i + 1].1.to_int(), roots[start + i + 1].0)
    })
    exits[roots[start].0] = { pc, retired, stores, writes, }
  }
  let fixed = trip_constants(step)
  let probes = trip_probes(step, fixed)
  let reads : Map[Int32, WordRead] = Map([])
  let mut cost = 0
  for node in step.nodes {
    guard node is Load(ptr, _, _) else { continue }
    let read = word_read(step, ptr, probes)
    cost += read.hazards.length() + 2 * read.select.length()
    if cost > 80 {
      return None
    }
    reads[ptr] = read
  }
  Some({ step, count, last: last.pc, exits, probes, reads, fixed, })
}

///|
/// An ordinary baseline can receive control at any label, including
/// either caller of the same function. Keep the original block indices
/// in dynamic order for the visit counts and return candidates.
pub(all) struct CallChain {
  path : WordPath
  order : Array[Int32]
  repeat : Bool
}

///|
/// Follow only balanced, statically named calls within this dispatch.
/// Every popped target is still checked by the generated word path.
/// Inside a helper, follow forward edges and prefer the fallthrough
/// arm of a read-only test. After the final matching return, stop at
/// an outer RET or a conditional latch back to the original header.
fn call_chain(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  used : FixedArray[Bool],
  head : UInt64,
) -> CallChain? {
  let chain = []
  let route : Array[@ir.LoopEdge] = []
  let order = []
  let stack : Array[UInt64] = []
  let mut pc = head
  let mut count = 0
  while chain.length() < 9 {
    guard labels.get(pc) is Some(i) && !used[i] else { return None }
    let b = blocks[i]
    count += b.steps.length()
    guard count <= 68 &&
      !b.successors.contains(pc) &&
      b.steps.last() is Some(last) else {
      return None
    }
    order.push(i)
    chain.push(b)
    if @cfg.call(last) && @cfg.fixed_target(last) is Some(dest) {
      // A sibling can call the same helper after the first RET.
      guard dest != head && !stack.contains(last.next) else { return None }
      stack.push(last.next)
      pc = dest
      route.push({ transfer: Direct, expected: pc, retired: count, })
    } else if @cfg.returns(last) && stack.pop() is Some(site) {
      pc = site
      route.push({ transfer: Return, expected: pc, retired: count, })
    } else if !stack.is_empty() && @cfg.two_targets(b) {
      // Keep update-heavy branches in the original graph. A PUSH
      // to the newly assigned ESP is common in helper prologues.
      guard b.steps.all(s => {
        s.stores.is_empty() ||
        (
          s.stores is [w] &&
          w.address >= @ir.SLOTS &&
          s.nodes[w.address - @ir.SLOTS] is Check(sp, 4, false, true) &&
          s.writes.contains((@ir.SP, sp))
        )
      }) else {
        return None
      }
      let dest = if labels.contains(last.next) {
        last.next
      } else if b.successors[0] == last.next {
        b.successors[1]
      } else {
        b.successors[0]
      }
      guard dest != head && dest > pc && b.successors.contains(dest) else {
        return None
      }
      pc = dest
      route.push({ transfer: Conditional, expected: pc, retired: count, })
    } else if !stack.is_empty() &&
      @cfg.fixed_target(last) is Some(dest) &&
      dest > pc &&
      dest != head {
      pc = dest
      route.push({ transfer: Direct, expected: pc, retired: count, })
    } else {
      let repeat = @cfg.two_targets(b) && b.successors.contains(head)
      guard stack.is_empty() && (repeat || @cfg.returns(last)) else {
        return None
      }
      route.push({ transfer: Exit, expected: 0UL, retired: count, })
      guard word_path32(chain, route, Calls) is Some(path) else { return None }
      return Some({ path, order, repeat, })
    }
  }
  None
}

///|
/// An external CALL often ends a loop whose next trip begins at the
/// return address. Follow a bounded path from there to that very CALL.
/// Its callee and the eventual RET stay outside the plan.
fn call_continuation(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  used : FixedArray[Bool],
  head : Int32,
  stop : Int32,
) -> CallChain? {
  let chain = []
  let route : Array[@ir.LoopEdge] = []
  let order = []
  let mut index = head
  let mut count = 0
  let mut conditional = false
  while order.length() < 8 {
    guard !used[index] && !order.contains(index) else { return None }
    let b = blocks[index]
    count += b.steps.length()
    guard count <= 40 &&
      !b.successors.contains(b.pc) &&
      b.steps.last() is Some(last) else {
      return None
    }
    order.push(index)
    chain.push(b)
    if index == stop {
      guard conditional else { return None }
      route.push({ transfer: Exit, expected: 0UL, retired: count, })
      guard word_path32(chain, route, Continuation) is Some(path) else {
        return None
      }
      return Some({ path, order, repeat: false, })
    }
    let branch = @cfg.two_targets(b)
    guard !@cfg.call(last) && (branch || @cfg.fixed_target(last) is Some(_)) else {
      return None
    }
    let mut next = -1
    for dest in b.successors {
      if labels.get(dest) is Some(i) &&
        !used[i] &&
        !blocks[i].steps.any(s => {
          s.x87 is Some(_) || s.barrier || s.event is Some(_)
        }) {
        next = i
        if dest == last.next {
          break
        }
      }
    }
    guard next >= 0 else { return None }
    conditional = conditional || branch
    route.push({
      transfer: if branch {
        Conditional
      } else {
        Direct
      },
      expected: blocks[next].pc,
      retired: count,
    })
    index = next
  }
  None
}

///|
/// A hot helper is often the first public entry in the page. Prefer the
/// enclosing loop before spending the same blocks on an inner chain.
/// Limit code growth to one selected chain per source block.
pub fn private_calls32(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
) -> Map[Int32, CallChain] {
  let result = Map([])
  guard blocks.length() >= 3 &&
    blocks.any(b => b.steps.last() is Some(s) && @cfg.call(s)) else {
    return result
  }
  let used = FixedArray::make(blocks.length(), false)
  let targets = FixedArray::make(blocks.length(), false)
  for b in blocks {
    if @cfg.two_targets(b) {
      for dest in b.successors {
        if labels.get(dest) is Some(i) {
          targets[i] = true
        }
      }
    }
  }
  for first in [true, false] {
    for i, b in blocks {
      guard targets[i] == first &&
        !used[i] &&
        b.steps.last() is Some(s) &&
        @cfg.call(s) &&
        @cfg.fixed_target(s) is Some(_) &&
        call_chain(blocks, labels, used, b.pc) is Some(plan) else {
        continue
      }
      result[i] = plan
      for j in plan.order {
        used[j] = true
      }
    }
  }
  for j, b in blocks {
    guard !used[j] &&
      b.steps.last() is Some(last) &&
      @cfg.call(last) &&
      @cfg.fixed_target(last) is Some(dest) &&
      !labels.contains(dest) &&
      labels.get(last.next) is Some(i) &&
      !used[i] &&
      call_continuation(blocks, labels, used, i, j) is Some(plan) else {
      continue
    }
    result[i] = plan
    for k in plan.order {
      used[k] = true
    }
  }
  result
}

///|
/// A callee returns to an outer caller, which can end in another
/// indirect CALL with exactly that continuation. A sampled trace can
/// stop at a direct CALL in between. In that case follow only bounded,
/// balanced calls within the same verified pages. Reject any new segment
/// assumption, extra page dependency, branch or incomplete callee.
/// The precise fallback always retains its original boundary.
pub fn return_cycle32(
  selected : Array[@cfg.Block],
  route : Array[@ir.LoopEdge],
  suffix : Int32,
  pages : Map[UInt64, @ir.Image],
  mask : Int32,
) -> WordPath? {
  let n = selected.length()
  guard suffix > 0 &&
    suffix < n &&
    n >= 3 &&
    n <= 16 &&
    n == route.length() &&
    route[n - 1].transfer is Exit &&
    (mask & CS_LIMIT_GUARD) != 0 &&
    selected[n - 1].steps.last() is Some(last) &&
    @cfg.call(last) else {
    return None
  }
  if @cfg.fixed_target(last) is None {
    if last.next != selected[suffix].pc {
      return None
    }
    return word_path32(selected, route, Profiled(suffix))
  }
  let blocks = selected.copy()
  let edges = route.copy()
  let mut next = last
  let mut count = route[n - 1].retired
  let stack = []
  while blocks.length() < 16 && count < 68 {
    let mut kind : @ir.LoopTransfer = Direct
    let pc = if @cfg.fixed_target(next) is Some(to) && @cfg.call(next) {
      guard stack.length() < 3 else { return None }
      stack.push(next.next)
      to
    } else if @cfg.returns(next) && stack.pop() is Some(site) {
      kind = Return
      site
    } else {
      return None
    }
    let base = pc & 0xfffffffffffff000UL
    guard !blocks.any(b => b.pc == pc) &&
      selected.any(b => b.pc - base < 4096UL) &&
      pages.get(base) is Some(source) &&
      !source.long_mode else {
      return None
    }
    edges[edges.length() - 1] = {
      transfer: kind,
      expected: pc,
      retired: count,
    }
    let steps = []
    let mut at = pc
    while count < 68 && steps.length() < 18 {
      guard at - base < 4096UL else { return None }
      let s = source.step(at) catch { _ => return None }
      guard s.event is None &&
        !s.barrier &&
        s.x87 is None &&
        s.next > at &&
        s.next - base <= 4096UL else {
        return None
      }
      steps.push(s)
      count += 1
      at = s.next
      if s.branches {
        break
      }
    }
    guard steps.last() is Some(terminal) && terminal.branches else {
      return None
    }
    next = terminal
    let (b, used) = flat_block(
      { pc, steps, root: false, successors: @cfg.targets(next), },
      true,
    )
    guard (used & mask) == used else { return None }
    blocks.push(b)
    edges.push({ transfer: Exit, expected: 0UL, retired: count, })
    if stack.is_empty() {
      guard @cfg.call(next) &&
        @cfg.fixed_target(next) is None &&
        next.next == selected[suffix].pc else {
        return None
      }
      return word_path32(blocks, edges, Profiled(suffix))
    }
  }
  None
}
