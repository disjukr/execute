// SPDX-License-Identifier: MIT

///|
/// Reconstruct a common integer flag calculation once the committed
/// trip leaves the graph. Each column is an SSA value per return arm.
/// Equal operations can be shared even if the operands on the arms use
/// different SSA numbers. Captures are *values*, never load addresses.
pub fn leaf_recovery(plan : FloatLeaf) -> (FlagRecovery, Array[LeafOutput])? {
  // Several flags may reduce to the same input even when the loop
  // needs a derived value for a branch. Try capturing the shared
  // operand first. Fall back to saving computed words if rebuilding
  // their integer expressions would exceed the exit budget.
  if plan.hold_stack && recover_leaf_flags(plan, true) is Some(recipe) {
    return Some(recipe)
  }
  recover_leaf_flags(plan, false)
}

///|
fn recover_leaf_flags(
  plan : FloatLeaf,
  rematerialize : Bool,
) -> (FlagRecovery, Array[LeafOutput])? {
  guard plan.prefix is Some(prefix) && !plan.counts.is_empty() else {
    return None
  }
  let live = []
  let flags : Map[Int32, Array[Int32]] = Map([])
  for out in plan.outputs {
    if out.target is Register(slot) && arithmetic_flag(slot) {
      flags[slot] = out.values
    } else {
      live.push(out)
    }
  }
  // Every arm must produce the six flag values without reading the
  // flags left by an earlier trip. Otherwise keep the original path,
  // including partial updates and live carry chains.
  guard flags.length() == 6 && flags.contains(@ir.PF) else { return None }
  let mut reads_flags = false
  let early = FixedArray::make(@ir.SLOTS + plan.nodes.length(), false)
  fn mark(id : Int32) -> Unit {
    if id >= 0 {
      early[id] = true
    }
  }
  fn observe(node : LeafFlow) -> Unit {
    match node {
      Fork(id, a, b) => {
        mark(id)
        observe(a)
        observe(b)
      }
      Guarded(checks, after) => {
        for (id, _) in checks {
          mark(id)
        }
        observe(after)
      }
      Return(_) => ()
    }
  }
  mark(prefix.extra)
  for (id, _) in prefix.guards {
    mark(id)
  }
  observe(plan.flow)
  for span in plan.spans {
    for (id, _) in span.terms {
      mark(id)
    }
  }
  for _, id in plan.reals {
    mark(id)
  }
  for out in live {
    for id in out.values {
      mark(id)
    }
  }
  for _, ids in flags {
    if ids.any(arithmetic_flag) {
      return None
    }
  }
  for i = plan.nodes.length() - 1; i >= 0; i = i - 1 {
    let n = plan.nodes[i]
    if early[@ir.SLOTS + i] || !pure_integer(n) {
      n.each_input(mark)
    }
    n.each_input(id => if arithmetic_flag(id) { reads_flags = true })
  }
  guard !reads_flags else { return None }
  for r = @ir.CF; r <= @ir.OF; r = r + 1 {
    if early[r] {
      return None
    }
  }

  let nodes : Array[@ir.Node] = []
  let columns : Array[Array[Int32]] = []
  let saved : Array[Array[Int32]] = []
  let mut budget = 96
  // On a mismatch freeze the word at commit instead. The plan is
  // discarded as a whole if it overflows.
  fn recover(ids : Array[Int32], depth : Int32) -> Int32 {
    if budget <= 0 || depth >= 12 {
      budget = 0
      return 0
    }
    budget -= 1
    for i, old in columns {
      if old == ids {
        return @ir.SLOTS + i
      }
    }
    fn split(node : @ir.Node) -> (@ir.Node, Array[Int32]) {
      let terms = []
      let shape = map_inputs(node, id => {
        terms.push(id)
        terms.length() - 1
      })
      (shape, terms)
    }
    fn operation() -> @ir.Node? {
      guard ids.all(id => {
        id >= @ir.SLOTS && pure_integer(plan.nodes[id - @ir.SLOTS])
      }) else {
        return None
      }
      let (shape, args) = split(plan.nodes[ids[0] - @ir.SLOTS])
      let inputs = args.map(v => [v])
      for j = 1; j < ids.length(); j = j + 1 {
        let (key, fields) = split(plan.nodes[ids[j] - @ir.SLOTS])
        guard key == shape else { return None }
        for k, v in fields {
          inputs[k].push(v)
        }
      }
      if !rematerialize && !args.is_empty() && ids.any(id => early[id]) {
        return None
      }
      Some(map_inputs(shape, k => recover(inputs[k], depth + 1)))
    }
    let op = match operation() {
      Some(n) => n
      None => {
        let arg = saved.length()
        if arg >= 4 {
          budget = 0
          return 0
        }
        saved.push(ids)
        @ir.Parameter(arg)
      }
    }
    let id = @ir.SLOTS + nodes.length()
    nodes.push(op)
    columns.push(ids)
    id
  }
  let writes = []
  for r = @ir.CF; r <= @ir.OF; r = r + 1 {
    writes.push((r, recover(flags[r], 0)))
  }
  guard budget > 0 &&
    nodes.length() <= 28 &&
    nodes.any(n => {
      n is (EvenParity(_) | Auxiliary(_, _, _) | Overflow(_, _, _, _, _))
    }) else {
    return None
  }
  // Reuse the outgoing flag slots as logical destinations. The emitter
  // keeps these operands separate from the precise path's registers.
  for i, ids in saved {
    live.push({
      target: Register(@ir.CF + i),
      values: ids,
      arms: 0UL,
      common: ids.all(id => id == ids[0]),
    })
  }
  Some(({ nodes, writes, }, live))
}
