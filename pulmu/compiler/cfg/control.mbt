// SPDX-License-Identifier: MIT

///|
/// The last vertex is a synthetic predecessor of every independently
/// requested PC. A jump into a function or into the middle of a loop
/// must not inherit the dominance of an unrelated entry.
priv struct Control {
  succ : Array[Array[Int32]]
  pred : Array[Array[Int32]]
  idom : FixedArray[Int32]
  rank : FixedArray[Int32]
  order : Array[Int32]
  depth : FixedArray[Int32]
}

///|
/// Iterative postorder keeps the compiler stack independent of CFG depth.
/// Visit the least preferred successor first so the preferred one tends
/// to follow its predecessor in reverse postorder.
fn postorder(
  succ : Array[Array[Int32]],
  pred : Array[Array[Int32]],
) -> Array[Int32] {
  let root = succ.length() - 1
  let seen = FixedArray::make(root + 1, false)
  let stack = [root]
  let cursor = FixedArray::makei(root + 1, i => succ[i].length())
  let after = []
  seen[root] = true
  let mut orphan = 0
  while !stack.is_empty() {
    let i = stack[stack.length() - 1]
    if cursor[i] > 0 {
      cursor[i] -= 1
      let child = succ[i][cursor[i]]
      if !seen[child] {
        seen[child] = true
        stack.push(child)
      }
      continue
    }
    if i == root {
      while orphan < root && seen[orphan] {
        orphan += 1
      }
      if orphan < root {
        succ[root].push(orphan)
        pred[orphan].push(root)
        seen[orphan] = true
        stack.push(orphan)
        continue
      }
    }
    after.push(stack.pop().unwrap())
  }
  Array::makei(after.length(), i => after[root - i])
}

///|
/// Meet predecessor chains in reverse postorder. Every assigned parent
/// has a lower rank, even while a back edge is still being resolved.
fn Control::common(self : Control, x : Int32, y : Int32) -> Int32 {
  let mut a = x
  let mut b = y
  while a != b {
    if self.rank[a] > self.rank[b] {
      a = self.idom[a]
    } else {
      b = self.idom[b]
    }
  }
  a
}

///|
/// The same synthetic root and edge ordering feed the layout pass and
/// Tier 2's block arguments, including the synthetic entry.
pub fn flow_order(
  blocks : Array[Block],
) -> (Array[Array[Int32]], Array[Array[Int32]], Array[Int32]) {
  let n = blocks.length()
  let succ = Array::makei(n + 1, _ => [])
  let pred = Array::makei(n + 1, _ => [])
  let labels = Map([])
  for i, block in blocks {
    labels[block.pc] = i
  }
  for i, block in blocks {
    if block.root {
      succ[n].push(i)
      pred[i].push(n)
    }
    for target in block.successors {
      if labels.get(target) is Some(dst) && !succ[i].contains(dst) {
        succ[i].push(dst)
        pred[dst].push(i)
      }
    }
  }
  let order = postorder(succ, pred)
  (succ, pred, order)
}

///|
fn dominators(blocks : Array[Block]) -> Control {
  let n = blocks.length()
  let (succ, pred, order) = flow_order(blocks)
  let rank = FixedArray::make(n + 1, 0)
  for i, index in order {
    rank[index] = i
  }
  let idom = FixedArray::make(n + 1, -1)
  idom[n] = n
  let depth = FixedArray::make(n + 1, 0)
  let g : Control = { succ, pred, order, rank, idom, depth, }
  let mut changed = true
  while changed {
    changed = false
    for i in order {
      if i == n {
        continue
      }
      let mut parent = -1
      for p in pred[i] {
        if idom[p] >= 0 {
          parent = if parent < 0 { p } else { g.common(parent, p) }
        }
      }
      if idom[i] != parent {
        changed = true
        idom[i] = parent
      }
    }
  }
  g
}

///|
/// Where a definition may meet another one. Stop at the immediate
/// dominator of the join. Different predecessors can share a suffix
/// of this walk, so traverse each suffix just once per join.
pub fn merge_order(
  blocks : Array[Block],
) -> (Array[Array[Int32]], Array[Int32], FixedArray[Int32], Array[Array[Int32]]) {
  let g = dominators(blocks)
  let n = blocks.length()
  let frontier = Array::makei(n, _ => [])
  let marked = FixedArray::make(n, -1)
  for join in 0..<n {
    if g.pred[join].length() < 2 {
      continue
    }
    for parent in g.pred[join] {
      let mut at = parent
      while at != g.idom[join] && marked[at] != join {
        marked[at] = join
        frontier[at].push(join)
        at = g.idom[at]
      }
    }
  }
  (g.pred, g.order, g.idom, frontier)
}

///|
fn control(blocks : Array[Block]) -> Control {
  let g = dominators(blocks)
  let n = blocks.length()
  // Join all latches of a header before counting its natural loop.
  // Irreducible cycles have no single dominating header and stay generic.
  let marked = FixedArray::make(n + 1, -1)
  let stack = []
  for h in 0..<n {
    marked[h] = h
    for p in g.pred[h] {
      if g.rank[p] >= g.rank[h] && g.common(h, p) == h {
        stack.push(p)
      }
    }
    if stack.is_empty() {
      continue
    }
    g.depth[h] += 1
    while stack.pop() is Some(vertex) {
      if marked[vertex] == h {
        continue
      }
      marked[vertex] = h
      g.depth[vertex] += 1
      for p in g.pred[vertex] {
        if marked[p] != h {
          stack.push(p)
        }
      }
    }
  }
  g
}

///|
/// Forward Wasm branches select a label directly. A backwards branch
/// goes through the dispatch table, except for a self-loop. Lay out the
/// hot loop body before a cold exit without changing any guest targets.
pub fn layout(
  blocks : Array[Block],
  preferred~ : Map[UInt64, UInt64]? = None,
) -> Array[Block] {
  let n = blocks.length()
  if n < 2 {
    return blocks
  }
  let g = control(blocks)
  let mut changed = false
  for i in 0..<n {
    let edges = g.succ[i]
    if edges.length() == 2 &&
      (
        g.depth[edges[0]] < g.depth[edges[1]] ||
        (
          g.depth[edges[0]] == g.depth[edges[1]] &&
          preferred is Some(paths) &&
          paths.get(blocks[i].pc) == Some(blocks[edges[1]].pc)
        )
      ) {
      let first = edges[0]
      edges[0] = edges[1]
      edges[1] = first
      changed = true
    }
  }
  let order = if changed { postorder(g.succ, g.pred) } else { g.order }
  Array::makei(n, i => blocks[order[i + 1]])
}

///|
/// Remove entries with no incoming edge, ignoring self edges. A
/// remaining block is reachable from a multi-block cycle or a possible
/// indirect callee. No direct edge can lead from this set into a removed
/// block. A zero count marks a removed block. None means none were removed.
pub fn loop_inputs(
  blocks : Array[Block],
  labels : Map[UInt64, Int32],
) -> FixedArray[Int32]? {
  let incoming = FixedArray::make(blocks.length(), 0)
  let continuations = Map([])
  for block in blocks {
    let last = block.steps[block.steps.length() - 1]
    if call(last) && fixed_target(last) is None {
      continuations[last.next] = true
    }
    for target in block.successors {
      if target != block.pc && labels.get(target) is Some(dst) {
        incoming[dst] += 1
      }
    }
  }
  let work = []
  for i, n in incoming {
    // The caller remembers only two indirect targets. A third callee
    // may still return to the caller's continuation. Keep this possible
    // input without adding a prediction to the actual dispatch graph.
    let block = blocks[i]
    if !continuations.is_empty() &&
      block.successors.any(pc => continuations.contains(pc)) &&
      returns(block.steps[block.steps.length() - 1]) {
      incoming[i] += 1
    } else if n == 0 {
      work.push(i)
    }
  }
  if work.is_empty() {
    return None
  }
  for i = 0; i < work.length(); i = i + 1 {
    let block = blocks[work[i]]
    for target in block.successors {
      if target != block.pc && labels.get(target) is Some(dst) {
        incoming[dst] -= 1
        if incoming[dst] == 0 {
          work.push(dst)
        }
      }
    }
  }
  Some(incoming)
}
