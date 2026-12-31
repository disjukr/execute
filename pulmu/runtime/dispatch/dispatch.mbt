// SPDX-License-Identifier: MIT

///|
let frame : Ref[UInt64] = Ref(0UL)

///|
let pending : Ref[Bool] = Ref(false)

///|
let edge : FixedArray[UInt64] = FixedArray::make(3, 0UL)

///|
extern "wasm" fn reset_dispatch() -> Unit = "dispatch" "resetDispatch"

///|
extern "wasm" fn shared_code() -> Bool = "dispatch" "sharedEpoch"

///|
extern "wasm" fn mapping_epoch() -> UInt64 = "env" "mappingEpoch"

///|
extern "wasm" fn poll_budget(budget : UInt64, immutable_at : UInt64) -> UInt64 = "dispatch" "pollBudget"

///|
extern "wasm" fn tier0_entry(
  frame : UInt64,
  origin : UInt64,
  epoch : UInt64,
  arg : UInt64,
  budget : UInt64,
) -> UInt64 = "tier0" "f"

///|
extern "wasm" fn chain(
  frame : UInt64,
  budget : UInt64,
  epoch : UInt64,
  start : UInt64,
) -> UInt64 = "dispatch" "runChain"

///|
extern "wasm" fn next_pc(frame : UInt64, epoch : UInt64) -> UInt64 = "dispatch" "next"

///|
#export_name("bindFrame")
pub fn bind_frame(address : UInt64) -> Unit {
  frame.val = address
}

///|
#export_name("pendingLinks")
pub fn pending_links(value : Bool) -> Unit {
  pending.val = value
}

///|
#export_name("mayEnter")
pub fn may_enter(address : UInt64) -> Bool {
  address == frame.val &&
  !pending.val &&
  !plan.trace &&
  assessed.is_empty() &&
  ready.is_empty() &&
  graphs.ready.is_empty() &&
  pairs.is_empty()
}

///|
#export_name("miss")
pub fn miss(previous : UInt64, pc : UInt64, epoch : UInt64) -> Unit {
  edge[0] = previous
  edge[1] = pc
  edge[2] = epoch
}

///|
/// A linked Tier 0 entry must have executed on this snapshot already.
/// The first call goes through the host to look for AOT or host blocks.
/// Refill checks the visit cell. Cancellation, installation and eviction
/// unlink that PC. The planner reads the live threshold on entry and
/// returns a zero-length promotion without changing the previous frame.
#export_name("selectWarm")
pub fn select_warm(slot : Int32) -> Int32 {
  guard warmup.val >= 0 && warm[slot] is Some(page) && page.image is Some(_) else {
    return -1
  }
  selected.val = Some(page)
  if timing.timer is Some(timer) {
    timing.sampled = timer.begin(0)
  }
  warmup.val
}

///|
/// Only the caller of the original warm page can schedule its upgrade.
/// A chained promotion returns a committed NEXT or leaves the previous
/// frame untouched if it retired nothing.
fn complete(page : Page, n : UInt64, linked : Bool, sweep : Bool) -> Bool {
  if plan.trace {
    direct[0] += 1UL
    direct[1] += n
    if linked {
      counters[5] += 1UL
      counters[6] += n
    }
  }
  if n != 0UL && sweep && plan.stop == 1UL {
    page.exit_pc = plan.pc
    page.has_exit = true
  }
  if plan.stop == 22UL {
    if n == 0UL {
      return linked
    }
    if linked || (sweep && page.lookup(plan.pc) is Some(_)) {
      @frame.write_slot(frame.val, @ir.SLOTS, 1UL)
      plan.stop = 1UL
    }
  } else if linked {
    check_truncation(page)
  }
  false
}

///|
fn check_truncation(page : Page) -> Unit {
  if plan.stop == 2UL && page.image.unwrap().code.length() == 4096 {
    @frame.write_slot(frame.val, @ir.SLOTS, 10UL)
    @frame.write_slot(frame.val, @ir.SLOTS + 1, page.base + 4096UL)
  }
}

///|
#export_name("completeWarm")
pub fn complete_warm(n : UInt64) -> Bool {
  if timing.sampled >= 0.0 && timing.timer is Some(timer) {
    timer.finish(timing.sampled, 0, n, None)
    timing.sampled = -1.0
  }
  complete(selected.val.unwrap(), n, true, true)
}

///|
/// A retry is a Tier 0 revisit outside the promotion history. Only a
/// temporary link has a remaining count in its argument word.
let skipped : Ref[Int32] = Ref(0)

///|
#export_name("retryVisits")
pub fn retry_visits() -> Int32 {
  skipped.val
}

///|
fn skipped_block(n : UInt64) -> Unit {
  skipped.val += 1
  if plan.trace {
    counters[56] += 1UL
    counters[57] += n
  }
}

///|
#export_name("retryWarm")
pub fn retry_warm(slot : Int32, budget : UInt64) -> UInt64 {
  let i = slot * LINE
  let page = warm[slot].unwrap()
  selected.val = Some(page)
  links[i + 4] -= 1UL
  if links[i + 4] == 0UL {
    unlink(links[i])
  }
  let n = run_page(budget, -2, false)
  skipped_block(n)
  check_truncation(page)
  n
}

///|
/// Shadow one already validated JIT link for this chain only. A hash
/// collision loses the remaining delay. The region's actual entries,
/// their accounting and all other targets stay installed.
#export_name("retryChain")
pub fn retry_chain(
  budget : UInt64,
  epoch : UInt64,
  start : UInt64,
  pc : UInt64,
  visits : Int32,
) -> UInt64 {
  skipped.val = 0
  let slot = link_index(pc)
  let i = slot * LINE
  guard visits > 0 &&
    links[i] == pc &&
    links[i + 1] == epoch &&
    targets[slot] is Some(_) &&
    pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.image is Some(_) else {
    return chain(frame.val, budget, epoch, start)
  }
  targets[slot] = None
  warm[slot] = Some(page)
  links[i + 3] = page.base
  links[i + 4] = visits.to_uint64()
  links[i + 5] = 0xffffffffUL
  let n = chain(frame.val, budget, epoch, start)
  if links[i] == pc && links[i + 5] == 0xffffffffUL {
    unlink(pc)
  }
  n
}

///|
/// Only a repeated guard at the entry itself can request extra
/// attempts. The single-block threshold stops at the first edge.
/// Keep checking that edge and its code epoch before skipping another
/// identical failed entry on this CPU slice.
#export_name("retryBlock")
pub fn retry_block(pc : UInt64, budget : UInt64, extra : Int32) -> UInt64 {
  let page = selected.val.unwrap()
  let mut first = 0UL
  let mut done = 0UL
  for visit in 0..<(extra + 1) {
    let n = run_page(budget - done, -2, false)
    if plan.trace && visit == 0 {
      first = n
    }
    done += n
    if visit == extra ||
      done == budget ||
      n == 0UL ||
      plan.stop != 1UL ||
      plan.pc != pc ||
      next_pc(frame.val, page.epoch) != pc {
      // Do not publish counts between consecutive trips. The first
      // visit is the mandatory replay of the original failure.
      skipped.val = visit
      if plan.trace && visit > 0 {
        counters[56] += visit.to_uint64()
        counters[57] += done - first
      }
      break
    }
  }
  done
}

///|
#export_name("runPage")
pub fn run_page(budget : UInt64, threshold : Int32, sweep : Bool) -> UInt64 {
  let page = selected.val.unwrap()
  if sweep && threshold >= 0 {
    if plan.sweep_after < 0 {
      plan.sweep_after = threshold
    }
    warmup.val = threshold
  }
  if !page.probed && shared_code() {
    page.probe(mapping_epoch())
  }
  let window = poll_budget(budget, page.immutable_at)
  let n = tier0_entry(
    frame.val,
    page.base,
    page.epoch,
    threshold.reinterpret_as_uint().to_uint64(),
    window,
  )
  if n == window && window < budget && plan.stop == 0UL {
    plan.stop = 1UL
    @frame.write_slot(frame.val, @ir.SLOTS, 1UL)
  }
  ignore(complete(page, n, false, sweep))
  if sweep && threshold >= 0 && n > 0UL && n < budget && plan.stop == 1UL {
    let pc = next_pc(frame.val, page.epoch)
    if pc != 0xffffffffffffffffUL {
      return n + chain(frame.val, budget - n, page.epoch, pc)
    }
  }
  n
}

///|
#export_name("continuation")
pub fn continuation(pc : UInt64, sweep : Bool) -> UInt64 {
  guard pages.get(pc & 0xfffffffffffff000UL) is Some(page) else { return pc }
  if sweep && page.has_exit {
    return page.exit_pc
  }
  if edge[1] == pc && edge[2] == page.epoch && edge[0] != pc {
    return edge[0]
  }
  let at = page.exit_pc
  if page.has_exit &&
    pages.get(at & 0xfffffffffffff000UL) is Some(other) &&
    other.epoch == page.epoch &&
    other.visits.get(at) is Some(site) &&
    site.val == COMPILING {
    return at
  }
  pc
}
