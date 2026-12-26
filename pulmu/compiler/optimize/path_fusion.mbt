// SPDX-License-Identifier: MIT

///|
pub fn safe_path_steps(b : @cfg.Block) -> Bool {
  for i, s in b.steps {
    guard !s.barrier &&
      s.event is None &&
      s.stores.is_empty() &&
      (!s.branches || i + 1 == b.steps.length()) else {
      return false
    }
    for n in s.nodes {
      guard pure_integer(n) ||
        n is (Count(_, _) | ByteSwap(_, _) | TrapIf(_, 18)) else {
        return false
      }
    }
  }
  true
}

///|
/// Combine the selected blocks, preserving each speculative edge as
/// a guard until the complete instruction prefix can commit at once.
pub fn fuse_path(
  blocks : Array[@cfg.Block],
  path : Array[Int32],
  scratch : Int32,
) -> (@ir.Step, Array[(Int32, UInt64)])? {
  let head = blocks[path[0]]
  let tail = blocks[path[path.length() - 1]]
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  let ids = FixedArray::make(@ir.SLOTS + scratch, 0)
  let v : Values = {
    nodes: [],
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let guards = []
  fn resolve(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      args[id]
    } else {
      ids[id]
    }
  }
  for pos, k in path {
    let b = blocks[k]
    for s in b.steps {
      for j, node in s.nodes {
        ids[@ir.SLOTS + j] = v.fold(map_inputs(node, resolve))
      }
      commit_versions(args, s, resolve)
    }
    if pos + 1 < path.length() {
      let to = blocks[path[pos + 1]].pc
      let pc = args[@ir.PC]
      if pc >= @ir.SLOTS && v.nodes[pc - @ir.SLOTS] is CodeAddress(actual) {
        // An earlier constant may prove the predicted arm impossible.
        guard actual == to else { return None }
      } else {
        guards.push((pc, to))
        args[@ir.PC] = v.add(CodeAddress(to))
      }
    }
  }
  let step = compact(
    {
      ..tail.steps[tail.steps.length() - 1],
      pc: head.pc,
      nodes: v.nodes,
      writes: changed_versions(args),
    },
    None,
    [],
    None,
    guards=Some(guards),
  )
  Some((step, guards))
}
