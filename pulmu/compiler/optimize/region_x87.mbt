// SPDX-License-Identifier: MIT

///|
/// Keep the image of each ST cell in the same pair of locals across
/// instruction, block and call boundaries. Height is relative to the
/// independent entry, not to the (dynamic) TOP in the status word.
pub(all) struct FloatSite {
  height : Int32
  until : Int32
  plan : SingleExpression
}

///|
/// Use exactly the same single-operation groups for the proof and for
/// lowering. A helper, raw operation or unrecognised use of the physical
/// cells must keep the ordinary full-width representation.
fn touches_cells(s : @ir.Step) -> Bool {
  fn cell(id : Int32) -> Bool {
    id >= @ir.ST && id < @ir.ST + 16
  }
  let mut raw = s.writes.any(w => cell(w.0))
  s.each_input(id => if cell(id) { raw = true })
  raw
}

///|
/// Solve the congruence on each incoming edge, including checked RETs,
/// independently requested entries and backedges. A disagreement means
/// this region needs an edge shuffle, which we do not speculate on.
fn RegionGraph::float_frame(
  g : RegionGraph,
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  evidence : Map[UInt64, Int32]?,
) -> Array[Map[Int32, FloatSite]]? {
  let n = blocks.length()
  let entry = FixedArray::make(n, -1)
  let out = FixedArray::make(n + 1, -1)
  out[n] = 0
  let sites = Array::makei(n, _ => Map([]))
  let mut shifts = 0
  for b in g.order {
    if b == n {
      continue
    }
    for p in g.pred[b] {
      if out[p] >= 0 {
        entry[b] = out[p]
        break
      }
    }
    guard entry[b] >= 0 else { return None }
    let block = blocks[b]
    let body = parts[b]
    let mut height = entry[b]
    let mut end = 0
    for i, part in body {
      if i < end {
        continue
      }
      if block.steps[part.start].x87 is Some(_) &&
        single_x87(
          block.steps,
          body,
          i,
          x87=evidence,
          comparison_tail=true,
          fixed_cells=true,
        )
        is Some((until, plan)) {
        // Self loops can have a separate invariant preheader and a
        // store cycle. Do not bypass either representation here.
        guard !block.successors.contains(block.pc) else { return None }
        sites[b][i] = { height, until, plan, }
        let delta = plan.stages[plan.stages.length() - 1].height
        height = (height + delta) & 7
        shifts += ((delta & 7) != 0).to_int()
        end = until
      } else {
        guard !touches_cells(part.step) else { return None }
        for k in part.start..<part.end {
          // An unsupported x87 group might be consumed by a masked
          // helper later. Only planned groups can observe this stack.
          guard block.steps[k].x87 is None && !touches_cells(block.steps[k]) else {
            return None
          }
        }
      }
    }
    out[b] = height
  }
  guard shifts > 0 else { return None }
  for b in 0..<n {
    guard g.pred[b].all(p => out[p] == entry[b]) else { return None }
  }
  Some(sites)
}
