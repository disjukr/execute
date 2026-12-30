// SPDX-License-Identifier: MIT

///|
/// Run the same lattice and value numbers as a trace. After a fold,
/// rebuild the region, keeping the public entries and recovery edges
/// even when a constant branch no longer needs both successors.
fn RegionGraph::inline_schedule(
  graph : RegionGraph,
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  widths~ : Map[(Int32, Int32), WordPlan] = Map([]),
) -> (RegionSchedule, RegionGraph)? {
  let masks = Map([])
  graph.body_words(blocks, widths, unchanged=Some(masks))
  let n = blocks.length()
  guard n >= 2 &&
    n <= 63 &&
    graph.count <= 8192 &&
    graph.numbers(unchanged=Some(masks)) is Some(numbers) else {
    return None
  }
  let schedule = graph.sparse(blocks, parts, numbers, checked=true)
  guard schedule is Some(plan) &&
    region_graph(blocks, plan.parts, []) is Some(verified) else {
    return None
  }
  Some((plan, verified))
}

///|
/// A scalar load must keep its access and precise restart. Substitute
/// only pure expressions feeding it or using its value. No memory
/// node is given an expression number. A new pointer index needs a
/// new single-page proof, so recompute the list after compaction.
fn ValueNumbers::checked_read(
  numbers : ValueNumbers,
  item : RegionStep,
  source : Fragment,
) -> (Fragment, Int32)? {
  let s = item.step
  guard !item.raw_inputs &&
    !s.barrier &&
    s.event is None &&
    s.stores.is_empty() &&
    !item.effects.is_empty() &&
    s.nodes.all(n => {
      pure_integer(n) || n is (Check(_, _, _, false) | Load(_, _, _))
    }) else {
    return None
  }
  let (step, reused) = numbers.substitute(item)
  guard reused > 0 else { return None }
  let single_page = []
  let lowered = compact(step, None, single_page, None)
  guard lowered.nodes.length() < s.nodes.length() else { return None }
  Some(({ ..source, step: lowered, single_page, }, reused))
}

///|
/// A result test often repeats flag definitions in the function
/// returning that result. Neither a RET nor a GPR copy necessarily
/// changes them. Keep the incoming flag only when the numbered
/// *full* expression agrees, even if just one predecessor survives.
/// Do this before DCE, then let normal_uses demand its definition.
fn ValueNumbers::same_flags(
  v : ValueNumbers,
  item : RegionStep,
  folded : @ir.Step,
) -> (@ir.Step, Int32) {
  fn same(slot : Int32) -> Bool {
    arithmetic_flag(slot) &&
    v.name(item.before.slots[slot]) == v.name(item.after.slots[slot])
  }
  guard folded.writes.any(w => same(w.0)) else { return (folded, 0) }
  let flags = Map([])
  for (slot, id) in item.step.writes {
    if same(slot) &&
      id >= @ir.SLOTS &&
      !(item.step.nodes[id - @ir.SLOTS] is Literal(_)) {
      flags[id] = slot
    }
  }
  fn keep(id : Int32) -> Int32 {
    flags.get(id).unwrap_or(id)
  }
  let writes = folded.writes.filter(w => !same(w.0)).map(w => (w.0, keep(w.1)))
  let nodes = if flags.is_empty() {
    folded.nodes
  } else {
    folded.nodes.map(n => map_inputs(n, keep))
  }
  ({ ..folded, nodes, writes, }, folded.writes.length() - writes.length())
}
