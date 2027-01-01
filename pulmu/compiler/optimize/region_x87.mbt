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
fn touches_cells(s : @ir.Step, defer_tags : Bool) -> Bool {
  fn cell(id : Int32) -> Bool {
    id >= @ir.ST && id < @ir.ST + 16
  }
  let mut raw = s.writes.any(w => {
    cell(w.0) || (defer_tags && (w.0 == @ir.FTW || w.0 == @ir.FSW))
  })
  s.each_input(id => if cell(id) || (defer_tags && id == @ir.FTW) { raw = true })
  raw
}

///|
/// Keep the incoming physical tags unchanged while this region owns a
/// dense stack of additional cells. Every new cell must have passed a
/// push's empty-tag guard. A write through FST ST(i) can create a hole
/// or overwrite a register from the caller without such a check.
/// A baseline may read a caller operand after a dynamic tag check.
/// Neither a write nor a pop can touch that operand, even temporarily.
///
/// A stage is relative to the start of the group, even after several
/// stores. Check all partial exits, not just the final pop. Depth eight
/// would alias the balanced exit in the three-bit rotation counter.
fn SingleExpression::owns_top(
  plan : SingleExpression,
  depth : Int32,
  borrow~ : Bool = false,
) -> Bool {
  fn prefix(n : Int32) -> Int32 {
    ((1 << (2 * n)) - 1) & 0x5555
  }
  let incoming = prefix(depth)
  for stage in plan.stages {
    let after = depth + stage.height
    guard after >= 0 &&
      after <= 7 &&
      (borrow || (stage.occupied & incoming.lnot()) == 0) &&
      (stage.empty & incoming) == 0 else {
      return false
    }
    let mut changed = 0
    for i, id in stage.slots {
      if id >= 0 {
        changed = changed | (1 << (2 * i))
      }
    }
    let touched = changed | stage.vacant
    guard (touched & (incoming | stage.empty).lnot()) == 0 else { return false }
    let live = (incoming | changed) & stage.vacant.lnot()
    let rotated = ((live * 65537) >> ((-2 * stage.height) & 14)) & 65535
    guard rotated == prefix(after) else { return false }
  }
  true
}

///|
/// Use the exact groups that the emitter will commit. Every stage,
/// including a partial exit after a store, is relative to this header.
fn float_sites(
  block : @cfg.Block,
  body : Array[Fragment],
  evidence : Map[UInt64, Int32]?,
  sites : Map[Int32, FloatSite],
  incoming : Int32,
  defer_tags : Bool,
  grouping : SingleGrouping,
) -> (Int32, Int32, Bool)? {
  let mut owned = true
  let mut height = incoming
  let mut shifts = 0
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
        grouping~,
        wide_math=grouping is Dense32,
      )
      is Some((until, plan)) {
      // A baseline may repeat the layout on a balanced self edge.
      // Caller updates need a separate proof to defer physical tags.
      guard grouping is Dense32 || !block.successors.contains(block.pc) else {
        return None
      }
      if defer_tags && !plan.owns_top(height, borrow=grouping is Dense32) {
        guard grouping is Dense32 && block.successors.contains(block.pc) else {
          return None
        }
        owned = false
      }
      sites[i] = { height, until, plan, }
      let delta = plan.stages[plan.stages.length() - 1].height
      height = (height + delta) & 7
      shifts += ((delta & 7) != 0).to_int()
      end = until
    } else {
      guard !touches_cells(part.step, defer_tags) else { return None }
      for k in part.start..<part.end {
        // An unsupported x87 group might be consumed by a masked
        // helper later. Only planned groups can observe this stack.
        guard block.steps[k].x87 is None &&
          !touches_cells(block.steps[k], defer_tags) else {
          return None
        }
      }
    }
  }

  Some((height, shifts, owned))
}

///|
pub(all) struct BaselineCells {
  sites : Array[Map[Int32, FloatSite]]
  caller : Bool
  wide : Bool
  accumulators : Int32
  single_guard : Bool
}

///|
/// If every checkpoint keeps TOP and the set of occupied cells,
/// a normal or zero tag may be reconstructed from the final value.
/// All consumers check occupancy alone. Neither a raw tag observer
/// nor a change of TOP can occur between commits.
/// Distinct public entries must not use the same cell as a temporary
/// and as a caller-owned accumulator.
fn fixed_accumulators(groups : Array[Map[Int32, FloatSite]]) -> Int32 {
  let mut live = 0
  let mut empty = 0
  for sites in groups {
    for _, site in sites {
      for stage in site.plan.stages {
        guard stage.height == 0 && (stage.vacant & stage.empty.lnot()) == 0 else {
          return 0
        }
        empty = empty | stage.empty
        for i, id in stage.slots {
          let bit = 1 << (2 * i)
          if id >= 0 && (stage.vacant & bit) == 0 {
            guard (stage.occupied & bit) != 0 else { return 0 }
            live = live | bit
          }
        }
      }
    }
  }
  if (live & empty) == 0 {
    live
  } else {
    0
  }
}

///|
/// A public label needs the same layout for a fresh stack and for
/// every incoming link. All blocks must balance. On a self edge
/// we can amortize a fixed layout even if an accumulator belongs
/// to the caller. Prove which tags can be restored at exit.
/// Raw operations still reject the entire layout.
pub fn baseline_frame32(
  blocks : Array[@cfg.Block],
  fragments : (Int32) -> Array[Fragment],
  evidence : Map[UInt64, Int32]?,
  cycles~ : Bool = false,
) -> BaselineCells? {
  let mut caller = false
  let sites = Array::makei(blocks.length(), _ => Map([]))
  let mut any = false
  for b, block in blocks {
    if block.steps.any(s => s.x87 is Some(_)) {
      guard (cycles || !block.successors.contains(block.pc)) &&
        float_sites(block, fragments(b), evidence, sites[b], 0, true, Dense32)
        is Some((0, _, owned)) else {
        return None
      }
      caller = caller || !owned
      any = any || !sites[b].is_empty()
    } else if block.steps.any(s => touches_cells(s, true)) {
      return None
    }
  }
  guard any else { return None }
  // The pending mask has one interpretation for the entire module.
  // Require every group to agree before storing binary64 images. A
  // mixed module keeps binary32 words and expands wider results eagerly.
  let wide = caller &&
    sites.all(groups => {
      for _, site in groups {
        if !site.plan.uses_binary64() {
          return false
        }
      }
      true
    })
  let accumulators = if caller { fixed_accumulators(sites) } else { 0 }
  // A successful trip through the sole expression sets a pending
  // bit. No other entry, tag mutation or control word write may
  // make that bit a stale proof of the initial guards. Arithmetic
  // can set sticky precision, but cannot clear it.
  let single_guard = accumulators != 0 &&
    blocks.length() == 1 &&
    sites[0].length() == 1 &&
    !blocks[0].steps.any(step => step.writes.any(w => w.0 == @ir.FCW))
  Some({ sites, caller, wide, accumulators, single_guard, })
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
  defer_tags~ : Bool = false,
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
    guard float_sites(
        blocks[b],
        parts[b],
        evidence,
        sites[b],
        entry[b],
        defer_tags,
        FixedCells,
      )
      is Some((height, changes, _)) else {
      return None
    }
    shifts += changes
    out[b] = height
  }
  guard shifts > 0 else { return None }
  for b in 0..<n {
    guard g.pred[b].all(p => out[p] == entry[b]) else { return None }
  }
  Some(sites)
}
