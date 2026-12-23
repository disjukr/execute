// SPDX-License-Identifier: MIT

///|
/// Each fragment takes the current architectural slots as block arguments.
/// At most its first instruction can fault. Later instructions have no
/// memory effects. This keeps the entry state valid on every fault edge.
pub(all) struct Fragment {
  start : Int32
  end : Int32
  step : @ir.Step
}

///|
fn effects(s : @ir.Step) -> Bool {
  if s.barrier {
    return true
  }
  for n in s.nodes {
    if n
      is (Check(_, _, _, _) | Load(_, _, _) | SkipIfZero(_, _) | TrapIf(_, _)) {
      return true
    }
  }
  !s.stores.is_empty()
}

///|
fn compact(s : @ir.Step) -> @ir.Step {
  let size = @ir.SLOTS + s.nodes.length()
  let live = FixedArray::make(size, false)
  fn mark(id : Int32) -> Int32 {
    live[id] = true
    id
  }
  for (_, v) in s.writes {
    live[v] = true
  }
  for store in s.stores {
    live[store.address] = true
    live[store.value] = true
  }
  for i = s.nodes.length() - 1; i >= 0; i = i - 1 {
    let n = s.nodes[i]
    if n
      is (Check(_, _, _, _) | Load(_, _, _) | SkipIfZero(_, _) | TrapIf(_, _)) {
      live[@ir.SLOTS + i] = true
    }
    if live[@ir.SLOTS + i] {
      ignore(map_inputs(n, mark))
    }
  }
  let mapping = FixedArray::make(size, 0)
  fn rename(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      id
    } else {
      mapping[id]
    }
  }
  let nodes = []
  for i, n in s.nodes {
    if live[@ir.SLOTS + i] {
      mapping[@ir.SLOTS + i] = @ir.SLOTS + nodes.length()
      nodes.push(map_inputs(n, rename))
    }
  }
  let writes = s.writes.map(fn(pair) { (pair.0, rename(pair.1)) })
  let stores = s.stores.map(fn(store) {
    { ..store, address: rename(store.address), value: rename(store.value), }
  })
  { ..s, nodes, writes, stores, }
}

///|
fn fuse(steps : Array[@ir.Step], start : Int32, end : Int32) -> @ir.Step {
  let v : Values = { nodes: [], seen: Map([]), facts: [], }
  let mut scratch = 0
  for i = start; i < end; i = i + 1 {
    if steps[i].nodes.length() > scratch {
      scratch = steps[i].nodes.length()
    }
  }
  let ids = FixedArray::make(@ir.SLOTS + scratch, 0)
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  let stores = []
  fn resolve(id : Int32) -> Int32 {
    ids[id]
  }
  for i = start; i < end; i = i + 1 {
    let s = steps[i]
    for slot in 0..<@ir.SLOTS {
      ids[slot] = args[slot]
    }
    for k, node in s.nodes {
      ids[@ir.SLOTS + k] = v.fold(map_inputs(node, resolve))
    }
    for store in s.stores {
      stores.push({
        ..store,
        address: resolve(store.address),
        value: resolve(store.value),
      })
    }
    for (slot, id) in s.writes {
      args[slot] = ids[id]
    }
  }
  let writes = []
  for slot, value in args {
    if slot != value {
      writes.push((slot, value))
    }
  }
  compact({
    ..steps[end - 1],
    barrier: steps[start].barrier,
    pc: steps[start].pc,
    nodes: v.nodes,
    writes,
    stores,
  })
}

///|
pub fn optimize(
  steps : Array[@ir.Step],
  split_stores~ : Bool = false,
) -> Array[Fragment] {
  let fragments = []
  let mut start = 0
  for i = 1; i <= steps.length(); i = i + 1 {
    if i == steps.length() ||
      steps[i - 1].branches ||
      (split_stores && !steps[i - 1].stores.is_empty()) ||
      effects(steps[i]) {
      fragments.push({ start, end: i, step: fuse(steps, start, i), })
      start = i
    }
  }
  fragments
}
