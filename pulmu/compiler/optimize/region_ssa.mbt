// SPDX-License-Identifier: MIT

///|
/// The instruction IR numbers its inputs by architectural slot. In the
/// region the initial values are 0..SLOTS, including a memory token in
/// the last slot. All other definitions have unique, dense numbers.
/// A point is also a recovery map. Fuel counts from block entry and
/// the PC is a value (in particular after an indirect RET).
priv struct Point {
  slots : FixedArray[Int32]
  retired : Int32
}

///|
/// Each effect consumes the preceding token and produces another.
/// Version every read as well as every store, so even two equal shared
/// reads cannot be interchanged. A guarded operation exits with its
/// input point or uses the original instruction's explicit commit list.
priv enum Ordered {
  Barrier
  Access(Int32)
  Store(Int32)
  Event
}

///|
/// Keep the original instruction DAG. Give the nodes a contiguous
/// interval starting at first, followed by one copy definition per
/// simultaneous destination, then the memory versions in program order.
priv struct RegionStep {
  before : Point
  after : Point
  first : Int32
  step : @ir.Step
  effects : Array[Ordered]
  raw_inputs : Bool
}

///|
fn RegionStep::value(self : RegionStep, id : Int32) -> Int32 {
  if id < @ir.SLOTS {
    self.before.slots[id]
  } else {
    self.first + id - @ir.SLOTS
  }
}

///|
fn RegionStep::effect_input(self : RegionStep, i : Int32) -> Int32 {
  if i == 0 {
    self.before.slots[@ir.SLOTS]
  } else {
    self.first + self.step.nodes.length() + self.step.writes.length() + i - 1
  }
}

///|
/// A parameter's inputs are keyed by predecessor, including the
/// synthetic entry edge on a loop header. All arms have the same
/// architectural home, so no edge moves are needed at a join.
priv struct Phi {
  block : Int32
  slot : Int32
  args : Array[Int32]
}

///|
priv struct RegionGraph {
  pred : Array[Array[Int32]]
  order : Array[Int32]
  code : Array[Array[RegionStep]]
  out : FixedArray[FixedArray[Int32]]
  phis : Map[Int32, Phi]
  count : Int32
}

///|
fn ordered(s : @ir.Step) -> Array[Ordered] {
  let result : Array[Ordered] = []
  if s.barrier {
    result.push(Barrier)
  }
  for i, n in s.nodes {
    if n is (Check(_, _, _, _) | Load(_, _, _) | Assist(_, _, _, _, _, _, _)) {
      result.push(Access(i))
    }
  }
  for i in 0..<s.stores.length() {
    result.push(Store(i))
  }
  if s.event is Some(_) {
    result.push(Event)
  }
  result
}

///|
/// A proved inlined transfer can have no original static successor.
/// Include every destination emitted by the private linker. Keep all
/// checked returns of shared leaves, even when layout clones the leaf.
fn region_graph(
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  edges : Array[@ir.LoopEdge],
) -> RegionGraph? {
  let n = blocks.length()
  guard n > 0 && blocks[0].root && parts.length() == n && edges.length() <= n else {
    return None
  }
  let graph = Array::makei(n, i => {
    let b = blocks[i]
    if i < edges.length() &&
      !(edges[i].transfer is Exit) &&
      !b.successors.contains(edges[i].expected) {
      { ..b, successors: b.successors + [edges[i].expected], }
    } else {
      b
    }
  })
  let (pred, order, idom, frontier) = @cfg.merge_order(graph)
  let input = FixedArray::makei(@ir.SLOTS + 1, i => i)
  // A definition reaches the joins in its dominance frontier. Each
  // new block parameter is a definition in turn. Propagate to a fixed
  // point, including values live solely for a precise exit.
  let joins = Array::makei(n, i => {
    FixedArray::make(
      if pred[i].length() > 1 {
        @ir.SLOTS + 1
      } else {
        0
      },
      false,
    )
  })
  let work = []
  fn place_phis(block : Int32, slot : Int32) -> Unit {
    for dst in frontier[block] {
      if !joins[dst][slot] {
        joins[dst][slot] = true
        work.push((dst, slot))
      }
    }
  }
  let ordered_steps = parts.map(group => group.map(p => ordered(p.step)))
  for block, group in parts {
    guard !group.is_empty() else { return None }
    for i, part in group {
      for (slot, _) in part.step.writes {
        guard slot >= 0 && slot < @ir.SLOTS else { return None }
        place_phis(block, slot)
      }
      if !ordered_steps[block][i].is_empty() {
        place_phis(block, @ir.SLOTS)
      }
    }
  }
  for i = 0; i < work.length(); i = i + 1 {
    let (block, slot) = work[i]
    place_phis(block, slot)
  }
  let mut next = @ir.SLOTS + 1
  let out = FixedArray::make(n + 1, input)
  let code : Array[Array[RegionStep]] = Array::makei(n, _ => [])
  let phis : Map[Int32, Phi] = Map([])
  for index in order {
    if index == n {
      continue
    }
    let incoming = match pred[index] {
      [p] => out[p]
      _ => {
        // The immediate dominator has already been numbered. A back
        // edge can supply an argument, never the default definition.
        let args = out[idom[index]].copy()
        for slot, changed in joins[index] {
          if changed {
            args[slot] = next
            phis[next] = { block: index, slot, args: [], }
            next += 1
          }
        }
        args
      }
    }
    let mut point : Point = { slots: incoming, retired: 0, }
    for k, part in parts[index] {
      let step = part.step
      let first = next
      next += step.nodes.length()
      let slots = point.slots.copy()
      for (slot, _) in step.writes {
        slots[slot] = next
        next += 1
      }
      let effects = ordered_steps[index][k]
      if !effects.is_empty() {
        next += effects.length()
        slots[@ir.SLOTS] = next - 1
      }
      let after : Point = { slots, retired: part.end, }
      let raw_inputs = part.grouped_reads ||
        part.grouped_stores ||
        step.x87 is Some(_)
      code[index].push({
        first,
        step,
        before: point,
        after,
        effects,
        raw_inputs,
      })
      point = after
    }
    out[index] = point.slots
  }
  for _, phi in phis {
    for p in pred[phi.block] {
      phi.args.push(out[p][phi.slot])
    }
  }
  let result : RegionGraph = { pred, order, code, out, phis, count: next, }
  if result.valid(blocks, parts) {
    Some(result)
  } else {
    None
  }
}

///|
/// Check dominance by replaying the numbering in reverse postorder.
/// Only a phi may refer to a later definition. A failed proof leaves
/// the existing checked fragment lowering intact.
fn RegionGraph::valid(
  self : RegionGraph,
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
) -> Bool {
  let n = blocks.length()
  let mut next = @ir.SLOTS + 1
  for block in self.order {
    if block == n {
      continue
    }
    let pred = self.pred[block]
    let code = self.code[block]
    guard !pred.is_empty() && !code.is_empty() else { return false }
    let entry = code[0].before
    guard entry.retired == 0 else { return false }
    for slot, value in entry.slots {
      if pred.length() > 1 && value >= next {
        guard value == next &&
          self.phis.get(value) is Some(phi) &&
          phi.block == block &&
          phi.slot == slot &&
          phi.args.length() == pred.length() else {
          return false
        }
        for i, p in pred {
          guard phi.args[i] == self.out[p][slot] else { return false }
        }
        next += 1
      } else {
        for p in pred {
          guard value == self.out[p][slot] else { return false }
        }
      }
    }
    let reaching = entry.slots.copy()
    let mut retired = 0
    for k, item in code {
      let part = parts[block][k]
      let s = item.step
      guard item.first == next &&
        item.before.retired == retired &&
        retired == part.start &&
        part.end > retired &&
        part.end <= blocks[block].steps.length() &&
        s.pc == blocks[block].steps[retired].pc &&
        item.after.retired == part.end else {
        return false
      }
      for slot, value in reaching {
        guard item.before.slots[slot] == value else { return false }
      }
      let mut valid = true
      fn observe(id : Int32) -> Unit {
        if id < 0 || item.value(id) >= next {
          valid = false
        }
      }
      let mut effect = 0
      if s.barrier {
        guard effect < item.effects.length() && item.effects[effect] is Barrier else {
          return false
        }
        effect += 1
      }
      for i, node in s.nodes {
        node.each_input(observe)
        if node
          is (Check(_, _, _, _) | Load(_, _, _) | Assist(_, _, _, _, _, _, _)) {
          guard effect < item.effects.length() &&
            item.effects[effect] is Access(j) &&
            j == i else {
            return false
          }
          effect += 1
        }
        next += 1
      }
      for i, store in s.stores {
        observe(store.address)
        observe(store.value)
        guard effect < item.effects.length() &&
          item.effects[effect] is Store(j) &&
          j == i else {
          return false
        }
        effect += 1
      }
      if s.event is Some(_) {
        guard effect < item.effects.length() && item.effects[effect] is Event else {
          return false
        }
        effect += 1
      }
      for (_, id) in s.writes {
        observe(id)
      }
      guard valid && effect == item.effects.length() else { return false }
      for (slot, _) in s.writes {
        reaching[slot] = next
        next += 1
      }
      for i in 0..<effect {
        guard item.effect_input(i) == reaching[@ir.SLOTS] else { return false }
        reaching[@ir.SLOTS] = next
        next += 1
      }
      retired = part.end
      for slot, value in reaching {
        guard item.after.slots[slot] == value else { return false }
      }
    }
    guard retired == blocks[block].steps.length() else { return false }
    for slot, value in reaching {
      guard self.out[block][slot] == value else { return false }
    }
  }
  next == self.count
}
