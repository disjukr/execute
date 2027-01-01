// SPDX-License-Identifier: MIT

///|
/// Keep the first entry first. For an observed baseline containing
/// calls, lay out the callee and its observed return path before the
/// rest of the roots. Forward edges reach Wasm labels directly. This
/// only changes the order of labels, never the set of accepted PCs.
fn call_layout(
  blocks : Array[@cfg.Block],
  preferred : Map[UInt64, UInt64]?,
) -> Array[@cfg.Block] {
  if preferred is None &&
    (
      blocks.length() < 4 ||
      !blocks.any(b => {
        let last = b.steps[b.steps.length() - 1]
        last.branches && !last.stores.is_empty()
      })
    ) {
    return blocks
  }
  let remaining = Map([])
  for block in blocks {
    remaining[block.pc] = block
  }
  let result = []
  for root in blocks {
    for block = root {
      guard remaining.contains(block.pc) else { break }
      remaining.remove(block.pc)
      result.push(block)
      let last = block.steps[block.steps.length() - 1]
      if preferred is Some(paths) &&
        paths.get(block.pc) is Some(to) &&
        remaining.get(to) is Some(fwd) {
        continue fwd
      }
      let mut next = None
      for to in block.successors {
        if last.branches && to == last.next && !last.stores.is_empty() {
          continue
        }
        if remaining.get(to) is Some(fwd) {
          next = Some(fwd)
          if to == last.next {
            break
          }
        }
      }
      guard next is Some(chosen) else { break }
      continue chosen
    }
  }
  result
}

///|
/// Unknown entries (including indirect calls and returns) enter through
/// a balanced search. When the labels already surround the search, jump
/// directly to the matching arm instead of materializing a table index.
fn Code::lookup(
  c : Code,
  ordered : Array[(UInt64, Int32)],
  lo : Int32,
  hi : Int32,
  depth : Int32,
  plans : Array[@specialize.Plan]?,
  origin : UInt64?,
  direct : Bool,
) -> Unit {
  // A PE32 relocation can rotate the unsigned sort order. A DLL at a
  // high address may call code below it, while the same negative delta
  // wraps above the DLL at the compiler's synthetic base. Search the
  // entire tree in the original coordinate system, including a separate
  // set of entries outside a folded series. A linear scan only needs ==.
  let origin = if origin is None &&
    hi - lo > 3 &&
    c.relocate is Some((_, false)) {
    let first = ordered[lo].0
    c.value(@ir.PC)
    c.address(first)
    c.raw(b"\x7d\xa7\xad")
    c.set(TARGET)
    Some(first)
  } else {
    origin
  }
  fn compare(pc : UInt64) -> Unit {
    if origin is Some(first) {
      c.get(TARGET)
      c.lit(pc - first)
    } else {
      c.value(@ir.PC)
      c.address(pc)
    }
  }
  if hi - lo <= 3 {
    for k = lo; k < hi; k = k + 1 {
      let (pc, index) = ordered[k]
      if !direct {
        c.lit(index.to_uint64())
        c.set(DISPATCH)
      }
      compare(pc)
      c.op(0x51)
      if direct {
        c.with_index(0x0d, depth + index)
      } else if plans is Some(flow) && !flow[index].guards.is_empty() {
        // Direct links bypass lookup entirely. Independently entered
        // blocks must prove the same assumptions or resume at this PC.
        c.raw(b"\x04\x40")
        // A register fact is exclusive to the specializing tier. Give
        // its independent caller a conservative entry cost. A baseline
        // can split this straight line earlier but cannot cross the
        // terminating guest branch. Otherwise allow an entire page.
        let parts = flow[index].parts
        let last = parts[parts.length() - 1]
        let bound = if last.step.branches && last.end <= 4096 {
          last.end
        } else {
          4096
        }
        for fact in flow[index].guards {
          c.value(fact.slot)
          if fact.mask != 0xffffffffffffffffUL {
            c.lit(fact.mask)
            c.op(0x83)
          }
          c.lit(fact.expected)
          c.raw(b"\x52\x04\x40")
          c.lit(25UL)
          c.set(STOP)
          // GUARD has no guest fault address. Zero remains the generic
          // segment or mapping guard, including older compiled modules.
          c.lit(0x10000UL + bound.to_uint64())
          c.set(FAULT)
          c.with_index(0x0c, depth + 4)
          c.op(0x0b)
        }
        c.with_index(0x0c, depth + 1)
        c.op(0x0b)
      } else {
        c.with_index(0x0d, depth)
      }
    }
  } else {
    let mid = (lo + hi) / 2
    compare(ordered[mid].0)
    c.raw(b"\x54\x04\x40")
    c.lookup(ordered, lo, mid, depth + 1, plans, origin, direct)
    c.op(0x05)
    c.lookup(ordered, mid, hi, depth + 1, plans, origin, direct)
    c.op(0x0b)
  }
}

///|
fn Code::dispatch(
  c : Code,
  blocks : Array[@cfg.Block],
  plans : Array[@specialize.Plan]?,
  series : @optimize.Series?,
  measure : ((Int32, Int32) -> Unit)?,
  indexed~ : Bool,
  track_inputs~ : Bool,
) -> (Map[UInt64, Int32], Bool, FixedArray[Int32]?, Bool) {
  let labels = Map([])
  let ordered = []
  let foreign = []
  for index, block in blocks {
    labels[block.pc] = index
    if series is Some(plan) && index >= plan.period {
      foreign.push((block.pc, index))
    } else {
      ordered.push((block.pc, index))
    }
  }
  ordered.sort_by((a, b) => a.0.compare(b.0))
  // Only repeated backward jumps need the index table. A cold arm of
  // a diamond can point back to a join without forming a cycle. Share
  // the cycle analysis with batched stores when both paths need it.
  let guarded = plans is Some(flow) && flow.any(p => !p.guards.is_empty())
  let check = c.short_access &&
    series is None &&
    !guarded &&
    (
      track_inputs ||
      blocks.any(b => {
        let index = labels[b.pc]
        b.successors.any(pc => labels.get(pc) is Some(dst) && dst < index)
      })
    )
  let incoming = if track_inputs || check {
    @cfg.loop_inputs(blocks, labels)
  } else {
    None
  }
  let backward = check && !(incoming is Some(counts) && counts.all(n => n == 0))
  let inputs = if track_inputs { incoming } else { None }
  let direct = c.short_access && series is None && !guarded && !backward
  // Reuse the loop table. An extra indirect jump on a forward-only
  // graph is more expensive than the direct search it would replace.
  let indexed = indexed && backward
  if measure is Some(mark) {
    mark(39, direct.to_int())
    mark(40, guarded.to_int())
    mark(41, backward.to_int())
    mark(42, (!direct && !guarded && !backward).to_int())
  }
  fn open_labels() -> Unit {
    c.raw(b"\x03\x40")
    c.release_if_due()
    for _ in blocks {
      c.raw(b"\x02\x40")
    }
  }
  if direct {
    open_labels()
  } else {
    c.raw(b"\x02\x40")
    if indexed {
      // Consume the 1-based label exactly once. A zero label, an
      // unbound call through f, or a new indirect PC must run lookup.
      c.get(PARAM)
      c.lit(1UL)
      c.op(0x7d)
      c.tee(DISPATCH)
      c.lit(0UL)
      c.set(PARAM)
      c.lit(blocks.length().to_uint64())
      c.raw(b"\x54\x0d\x00")
    }
  }
  // A linked loop enters by label and usually runs lookup only to
  // leave the region. Forward PE32 blocks still enter by PC, so keep
  // their existing offset search without an extra range branch.
  let bound = indexed || !(c.relocate is Some((_, false)))
  if series is Some(_) || (c.short_access && blocks.length() >= 4 && bound) {
    // A return often leaves the region altogether. Reject an address
    // outside its span before walking the dispatch tree. Normalize the
    // guest PC once so the tree only compares small offsets.
    let first = ordered[0].0
    c.raw(b"\x02\x40")
    c.value(@ir.PC)
    c.address(first)
    c.op(0x7d)
    if c.relocate is Some((_, false)) {
      c.raw(b"\xa7\xad")
    }
    c.tee(TARGET)
    let last = match series {
      Some(plan) => plan.last
      None => ordered[ordered.length() - 1].0
    }
    c.lit(last - first)
    c.raw(b"\x56\x0d\x00")
    if series is Some(plan) {
      c.get(TARGET)
      c.lit(plan.stride - 1UL)
      c.op(0x83)
      c.set(TARGET)
    }
    c.lookup(ordered, 0, ordered.length(), 1, plans, Some(first), direct)
    c.op(0x0b)
    if !foreign.is_empty() {
      foreign.sort_by((a, b) => a.0.compare(b.0))
      c.lookup(foreign, 0, foreign.length(), 0, plans, None, direct)
    }
  } else {
    c.lookup(ordered, 0, blocks.length(), 0, plans, None, direct)
  }
  c.lit(1UL)
  c.set(STOP)
  if direct {
    c.with_index(0x0c, blocks.length() + 2)
    return (labels, true, inputs, indexed)
  }
  c.raw(b"\x0c\x02\x0b")
  open_labels()
  c.resume_labels(blocks.length())
  (labels, false, inputs, indexed)
}

///|
/// Only a statically resolved backedge can supply this index.
fn Code::resume_labels(c : Code, count : Int32) -> Unit {
  c.get(DISPATCH)
  c.op(0xa7)
  c.with_index(0x0e, count)
  for i = 0; i < count; i = i + 1 {
    c.uint(i)
  }
  c.uint(count + 1)
}

///|
/// A multi-block proof never crosses a page internally. Its final PC
/// can still select a different snapshot, including via a return. Use
/// the same epoch check as an ordinary edge before re-entering dispatch.
fn Code::path_exit(
  c : Code,
  pc : UInt64,
  depth : Int32,
  epoch : UInt64?,
) -> Unit {
  if epoch is Some(address) {
    c.yield_if_spent(depth)
    c.check_transition(pc & 0xfffffffffffff000UL, None, address, depth)
  }
  c.with_index(0x0c, depth - 1)
}

///|
fn Code::check_transition(
  c : Code,
  base : UInt64,
  fixed : UInt64?,
  epoch_address : UInt64,
  depth : Int32,
) -> Unit {
  let indirect = fixed is None
  if indirect {
    c.value(@ir.PC)
    c.address(base)
    c.op(0x7d)
    c.lit(4096UL)
    c.raw(b"\x5a\x04\x40")
  }
  if indirect || (fixed is Some(goal) && goal - base >= 4096UL) {
    c.verify_epoch(epoch_address, depth + indirect.to_int())
  }
  if indirect {
    c.op(0x0b)
  }
}

///|
fn Code::verify_epoch(c : Code, epoch_address : UInt64, depth : Int32) -> Unit {
  if c.epoch_global || epoch_address != 0UL {
    // Both forms read the CPU's reserved epoch word without
    // entering the host or waiting for another lock.
    if c.epoch_global {
      c.raw(b"\x23\x00")
    } else {
      c.lit(epoch_address)
    }
    c.raw(b"\xfe\x11\x03\x00")
  } else {
    c.publish_word()
    c.op(0x10)
    c.version_calls.push(c.bytes.length())
    c.op(0)
  }
  c.get(EPOCH)
  c.raw(b"\x52\x04\x40")
  c.lit(9UL)
  c.set(STOP)
  c.with_index(0x0c, depth + 1)
  c.op(0x0b)
}

///|
/// A forward edge branches straight to its label. A back edge only
/// needs the table index. Keep the committed PC for faults and exits.
fn Code::link(
  c : Code,
  block : @cfg.Block,
  last : @ir.Step,
  labels : Map[UInt64, Int32],
  index : Int32,
  depth : Int32,
  cycle : Bool,
  across : Bool,
  epoch_address : UInt64,
  checked : FixedArray[Bool]?,
  direct~ : Bool,
  repeating~ : Bool,
  local_batch~ : Bool,
  publish_on_lookup~ : Bool,
  closed_region~ : Bool = false,
  prepaid_suffix~ : Bool = false,
  branch~ : @optimize.BranchFlag? = None,
  vote~ : (Int32, UInt64)? = None,
) -> Unit {
  let fixed = if repeating { None } else { @cfg.fixed_target(last) }
  let closed = c.short_access && fixed is None && @cfg.two_targets(block)
  fn test_target(pc : UInt64, flags : @optimize.BranchFlag?) -> Unit {
    if closed && vote is Some((saved, zero)) {
      c.with_index(0x20, saved)
      if pc == zero {
        c.op(0x45)
      }
    } else {
      c.compare_pc(pc, flags, true)
    }
  }
  // A known successor with a whole-block guard already checks zero.
  // Do not enter a new page, an unguarded single instruction or an
  // unknown dispatch with an empty budget.
  let defer_budget = !across &&
    !repeating &&
    checked is Some(guards) &&
    (match fixed {
      Some(to) =>
        labels.get(to) is Some(dst) &&
        guards[dst] &&
        block.successors.contains(to)
      None =>
        closed &&
        block.successors.all(to => labels.get(to) is Some(dst) && guards[dst])
    })
  // On a prepaid DAG the incoming lower bound leaves at least one
  // step on *every* internal arm. A side exit, dynamic return or
  // unexpected label may have used the last step. Keep its check.
  let paid = prepaid_suffix &&
    !cycle &&
    !repeating &&
    (fixed is Some(_) || closed) &&
    !block.successors.is_empty() &&
    block.successors.all(to => labels.contains(to))
  if !defer_budget && !paid {
    c.yield_if_spent(depth)
  }
  // Only a local self edge can repeat without crossing dispatch.
  if cycle {
    c.release_if_due()
  }
  // A fixed jump to the same PC already gets an unconditional link.
  let test_self = local_batch && fixed != Some(block.pc)
  if test_self {
    // Only the self edge may retain the stripe. Publish before any
    // other label, even when the next block is a direct fallthrough.
    test_target(block.pc, None)
    c.with_index(0x0d, 0)
    c.publish_word()
  }
  let base = block.pc & 0xfffffffffffff000UL
  let stays = !repeating &&
    closed &&
    block.successors.all(target => target - base < 4096UL)
  if across && !stays {
    c.check_transition(base, fixed, epoch_address, depth)
  }
  // For an ordinary conditional jump, the second arm is implied by
  // missing the first. A known external destination cannot match any
  // dispatch label, including interior entries on this page.
  let mut tested = test_self
  // Leave the adjacent hot label as the implicit second arm. Both
  // destinations must be in this module for that fallthrough to work.
  let targets = if closed &&
    !cycle &&
    block.successors is [first, second] &&
    labels.get(first) == Some(index + 1) &&
    labels.contains(second) {
    [second, first]
  } else {
    block.successors
  }
  for target in targets {
    if test_self && target == block.pc {
      continue
    }
    // CALL puts its continuation in the graph for discovery. Test
    // observed callees here. Even a call to the next instruction
    // still reaches its exact PC through the ordinary lookup below.
    if c.short_access &&
      fixed is None &&
      !repeating &&
      !closed &&
      last.branches &&
      !last.stores.is_empty() &&
      target == last.next {
      continue
    }
    if fixed is Some(goal) && target != goal {
      continue
    }
    guard labels.get(target) is Some(dst) else { continue }
    let label = if dst == index {
      0
    } else if dst < index {
      // A synthesized return site may be absent from the CFG. In a
      // direct region recheck the committed PC at the loop head.
      if !direct {
        c.lit(dst.to_uint64())
        c.set(DISPATCH)
      }
      depth - 2
    } else {
      dst - index - 1 + cycle.to_int()
    }
    if fixed == Some(target) || (closed && tested) {
      if label != 0 || dst <= index {
        c.with_index(0x0c, label)
      }
      return
    }
    test_target(target, branch)
    c.with_index(0x0d, label)
    tested = true
  }
  // A private call loop has no arbitrary-PC entry. Even a RET into
  // another label must leave if it was not a proved successor.
  if fixed is Some(_) || closed || closed_region {
    c.lit(1UL)
    c.set(STOP)
    c.with_index(0x0c, depth)
  } else {
    // A target absent from the observed edges can select an independent
    // label whose memory helpers require all stripes to be available.
    if publish_on_lookup {
      c.publish_word()
    }
    c.with_index(0x0c, depth - 1)
  }
}
