// SPDX-License-Identifier: MIT

///|
const COMPILING = -2

///|
const INSTALLED = -1

///|
const PREPARE_AFTER = 5

///|
const FIRST_CHECK = 64

///|
const HEAT_READY = 0

///|
/// A borrowed pointer returned to Wasm is pinned by its owning block
/// until finishBlock. No pointer can outlive its source snapshot.
priv struct Plan {
  mut current : Block?
  mut remaining : UInt64
  mut visits : Int32
  mut tracked : Bool
  mut batching : Bool
  mut credit : UInt64
  mut trace : Bool
  mut shared_heat : Bool
  mut sweep_after : Int32
  mut pc : UInt64
  mut stop : UInt64
}

///|
let plan : Plan = {
  current: None,
  remaining: 0UL,
  visits: 0,
  tracked: false,
  batching: false,
  credit: 0UL,
  trace: false,
  shared_heat: false,
  sweep_after: -1,
  pc: 0UL,
  stop: 0UL,
}

///|
let direct : FixedArray[UInt64] = FixedArray::make(10, 0UL)

///|
let counters : FixedArray[UInt64] = FixedArray::make(58, 0UL)

///|
extern "wasm" fn charge(
  pc : UInt64,
  count : Int32,
  work : Int32,
  limit : Int32,
  extra : Int32,
) -> Int32 = "env" "heat"

///|
#export_name("configure")
pub fn configure(trace : Bool, heat : Bool, sweep_after : Int32) -> Unit {
  plan.trace = trace
  plan.shared_heat = heat
  plan.sweep_after = sweep_after
}

///|
#export_name("directMetric")
pub fn direct_metric(index : Int32) -> UInt64 {
  direct[index]
}

///|
#export_name("jitCounter")
pub fn jit_counter(index : Int32) -> UInt64 {
  counters[index]
}

///|
fn finish(pc : UInt64, left : UInt64, reason : UInt64) -> Unit {
  guard plan.current is Some(block) else { return }
  let n = plan.remaining - left
  if plan.batching {
    if n > block.size {
      let extra = (n - 1UL) / block.size
      block.count.val += extra.min(plan.credit).to_int()
      if block.exit is Branch(_, _) {
        let observed = extra.min((255 - block.samples).to_uint64()).to_int()
        block.samples += observed
        block.taken += observed
      }
    }
    if plan.trace {
      counters[14] += block.batch.unwrap().words[3]
    }
    plan.batching = false
  }
  if plan.tracked &&
    reason <= 1UL &&
    (n == block.size || (n > block.size && n % block.size == 0UL)) {
    block.observe(pc, plan.visits == 0)
  }
  if plan.trace && plan.tracked {
    block.record(n, pc, plan.visits)
  }
  plan.current = None
}

///|
#export_name("finishBlock")
pub fn finish_block(pc : UInt64, left : UInt64, reason : UInt64) -> Unit {
  if plan.current is Some(_) {
    finish(pc, left, reason)
  }
  plan.pc = pc
  plan.stop = reason
}

///|
/// Zero words signal a boundary. The low word then contains the stop
/// reason. Otherwise it contains the first private tape address.
#export_name("planBlock")
pub fn plan_block(
  frame : UInt64,
  pc : UInt64,
  left : UInt64,
  threshold : Int32,
) -> UInt64 {
  if plan.current is Some(_) {
    finish(pc, left, 0UL)
  }
  guard selected.val is Some(page) else { abort("missing code page") }
  guard page.image is Some(image) else { abort("missing code window") }
  page.interpreted = true
  // Fast entries belong to this snapshot. A PC match proves the page
  // range, and installing an entry always invalidates its slot.
  if threshold >= 0 &&
    !plan.trace &&
    image.ready[ready_slot(pc.to_int())] is Some(block) &&
    block.pc == pc {
    let tries = block.count.val
    if tries == COMPILING ||
      (
        tries >= 2 &&
        (
          threshold == 0 ||
          (tries < threshold && (!plan.shared_heat || tries < block.check_at))
        )
      ) {
      if tries != COMPILING && (threshold > 0 || tries < PREPARE_AFTER) {
        block.count.val = tries + 1
      }
      // Mirror replay's observation rule here to keep the hot hit
      // free of calls. Pending compilations freeze the visit counter,
      // but still need branch and indirect target feedback.
      if block.exit is (Return | Indirect(_)) ||
        (block.samples < 255 && block.exit is Branch(_, _)) {
        plan.current = Some(block)
        plan.tracked = true
        plan.remaining = left
        plan.visits = tries
      }
      return block.stream
    }
  }
  guard pc - page.base < 4096UL else { return 1UL }
  let tracked = threshold >= 0
  if tracked && page.dense is Some(d) && d.contains(pc) {
    return 22UL
  }
  let offset = (pc - page.base).to_int()
  if tracked {
    let stream = image.replay(offset, left, threshold)
    if stream != 0UL {
      return stream
    }
  }
  plan_visit(page, image, frame, pc, offset, left, threshold)
}

///|
/// Most visits only charge a counter and borrow the already bound
/// stream. Keep allocation, decoding, sweep detection and promotion
/// outside this path so it borrows the snapshot across all reads.
#borrow(image)
fn Snapshot::replay(
  image : Snapshot,
  offset : Int32,
  left : UInt64,
  threshold : Int32,
) -> UInt64 {
  guard image.block(offset) is Some(b) && b.stream != 0UL else { return 0UL }
  let count = b.count.val
  if count == INSTALLED ||
    (
      threshold > 0 &&
      (
        count == 1 ||
        count >= threshold ||
        (plan.shared_heat && count >= b.check_at)
      )
    ) {
    return 0UL
  }
  if count != COMPILING && (threshold > 0 || count < PREPARE_AFTER) {
    b.count.val = count + 1
  }
  if plan.trace ||
    b.exit is (Return | Indirect(_)) ||
    (b.samples < 255 && b.exit is Branch(_, _)) {
    plan.current = Some(b)
    plan.tracked = true
    plan.remaining = left
    plan.visits = count
  }
  // Leave the incumbent in place on a hash collision. The stream
  // is reusable even when the exit still needs observation.
  let slot = ready_slot(offset)
  if image.ready[slot] is None {
    image.ready[slot] = Some(b)
  }
  b.stream
}

///|
#borrow(page, image)
fn plan_visit(
  page : Page,
  image : Snapshot,
  frame : UInt64,
  pc : UInt64,
  offset : Int32,
  left : UInt64,
  threshold : Int32,
) -> UInt64 {
  let tracked = threshold >= 0
  let regular = image.block(offset)
  let existing = if !tracked && !(regular is Some(b) && b.words.length() > 0) {
    image.retry_at(pc)
  } else {
    regular
  }
  let cell = match existing {
    Some(b) => b.count
    None =>
      match page.visits.get(pc) {
        Some(v) => v
        None => {
          let v = Ref(0)
          if tracked {
            page.visits[pc] = v
          }
          v
        }
      }
  }
  let count = cell.val
  if tracked &&
    (
      count == INSTALLED ||
      (
        threshold > 0 &&
        (
          count >= threshold ||
          (
            count == 1 &&
            plan.sweep_after >= 0 &&
            page.visits.length() >= plan.sweep_after &&
            image.history.first_sweep(page.visits)
          )
        )
      )
    ) {
    return 22UL
  }
  let block = match existing {
    Some(b) if b.words.length() > 0 => b
    _ => {
      let b = image.build(pc, cell, frame, threshold > 0, tracked)
      if tracked {
        image.remember(offset, b)
      } else {
        image.remember_retry(b)
      }
      if plan.trace {
        direct[3] += 1UL
        direct[4] += b.size
        if !tracked {
          direct[5] += 1UL
        } else {
          if count == 0 {
            direct[6] += 1UL
          }
          direct[7] += 1UL
        }
      }
      b
    }
  }
  if threshold > 0 && plan.shared_heat && count >= block.check_at {
    // A linked visit hands the same PC back to runPage. Its visit
    // count has not changed, so a rate estimate there would see zero
    // progress. Keep the decision through that handoff.
    if block.check_at == HEAT_READY {
      return 22UL
    }
    // Wait for a second sample on the longer warmup ramp. Work is
    // estimated at existing heat checks, never on a normal replay.
    let extra = if threshold >= 1024 && count >= 128 {
      image.path_work(block) + block.extra_work()
    } else {
      0
    }
    let next = charge(pc, count, block.work, threshold, extra)
    if next <= count {
      block.check_at = HEAT_READY
      return 22UL
    }
    block.check_at = next
  }
  if tracked && count != COMPILING && (threshold > 0 || count < PREPARE_AFTER) {
    cell.val = count + 1
  }
  plan.current = Some(block)
  plan.remaining = left
  plan.visits = count
  plan.tracked = tracked
  let words = block.window(frame, left, threshold)
  (words.length().to_uint64() << 32) |
  @frame.words_pointer(words).reinterpret_as_uint().to_uint64()
}

///|
#export_name("blockWeight")
pub fn block_weight(base : UInt64, offset : Int32) -> UInt64 {
  guard pages.get(base) is Some({ image: Some(image), .. }) &&
    image.block(offset) is Some(b) else {
    return 0UL
  }
  b.weight(image)
}

///|
#export_name("warmSuccessor")
pub fn warm_successor(base : UInt64, offset : Int32) -> UInt64 {
  let pc = base + offset.to_uint64()
  guard pages.get(base) is Some(page) &&
    page.image is Some(image) &&
    image.block(offset) is Some(b) &&
    b.successor(image) is Some(target) &&
    target != pc &&
    pages.get(target & 0xfffffffffffff000UL) is Some(peer) &&
    peer.epoch == page.epoch &&
    peer.image is Some(_) &&
    peer.visits.get(target) is Some(v) &&
    v.val >= 16 &&
    v.val.to_int64() * 8L >= b.count.val.to_int64() else {
    return pc
  }
  target
}

///|
#export_name("indirectSite")
pub fn indirect_site(base : UInt64, offset : Int32) -> Int32 {
  guard pages.get(base) is Some({ image: Some(image), .. }) &&
    image.block(offset) is Some(b) &&
    b.exit is (Return | Indirect(_)) else {
    return -1
  }
  (b.tail - base).to_int()
}

///|
#export_name("deferJit")
pub fn defer_jit(base : UInt64, pc : UInt64, pending : Bool) -> Unit {
  guard pages.get(base) is Some(page) &&
    pc - base < 4096UL &&
    page.lookup(pc) is None else {
    return
  }
  if page.visits.get(pc) is Some(cell) {
    if cell.val == INSTALLED {
      return
    }
    if pending {
      cell.val = COMPILING
    } else if cell.val == COMPILING {
      // A cancelled cold request must pass through first-use discovery
      // again, even when it populated a dispatch line while pending.
      unlink(pc)
      cell.val = 0
      if page.image is Some(image) &&
        image.block((pc - base).to_int()) is Some(b) {
        b.check_at = FIRST_CHECK
      }
    }
  } else if pending {
    page.visits[pc] = Ref(COMPILING)
  }
}

///|
/// Estimate the work eliminated by one compilation using only observed
/// successors which can join the same page-local request. Limit the walk
/// so a short cycle cannot multiply one block's contribution.
fn Snapshot::path_work(image : Snapshot, root : Block) -> Int32 {
  let mut current = root
  let visited = [root.pc]
  let mut extra = 0
  let heat = root.count.val
  for _ in 0..<3 {
    let next = match current.exit {
      Jump(target) | Call(target) => target
      Branch(fall, target) if current.samples >= 16 =>
        if current.taken * 4 >= current.samples * 3 {
          target
        } else if current.taken * 4 <= current.samples {
          fall
        } else {
          break
        }
      _ => break
    }
    guard next - image.base < 4096UL &&
      !visited.contains(next) &&
      image.block((next - image.base).to_int()) is Some(other) else {
      break
    }
    let count = other.count.val
    guard count >= heat / 2 && other.words.length() > 0 else { break }
    extra += if count < heat { other.work / 2 } else { other.work }
    if extra >= 64 {
      break
    }
    visited.push(next)
    current = other
  }
  extra
}

///|
/// Use the decoded work at an existing heat check. Charge a grouped
/// transfer once and preserve the original per-block profile weight.
fn Block::extra_work(self : Block) -> Int32 {
  // Extra instruction equivalents for Tier 0 dispatch and arithmetic.
  // Keep the weights independent of the compact slow-operation flag.
  let mut extra = 0
  for i = 0; i < self.words.length(); i = i + 3 {
    let word = self.words[i]
    match @tape.kind(word) {
      @tape.TRANSFER | @tape.TRANSFER32 => {
        let n = ((word >> 16).to_int() & 255) + 1
        extra += 1
        continue i + n * 3
      }
      @tape.HANDLER
      | @tape.CONTROL_LOAD
      | @tape.CONTROL_STORE
      | @tape.FWAIT
      | @tape.UPDATE32
      | @tape.FLD32
      | @tape.FIST
      | @tape.FST32
      | @tape.FLD64
      | @tape.FST64
      | @tape.FILD32
      | @tape.X87_REG
      | @tape.X87_ARITH => extra += 6
      @tape.PUSH_MEM32 | @tape.CALL_MEM32 => extra += 2
      @tape.ALU | @tape.TEST_REG | @tape.FIELD | @tape.SHIFT | @tape.PRODUCT =>
        extra += 2
      @tape.FLOAT | @tape.FLOAT4 | @tape.COMPARE_FLOAT => extra += 4
      @tape.LOAD
      | @tape.STORE
      | @tape.STORE_IMM
      | @tape.CALL32
      | @tape.RETURN32
      | @tape.PUSH_IP32
      | @tape.PUSH_IMM32
      | @tape.INDIRECT_MEM32
      | @tape.PUSH32
      | @tape.POP32
      | @tape.CALL
      | @tape.PUSH
      | @tape.RETURN
      | @tape.POP
      | @tape.WIDE_LOAD
      | @tape.WIDE_STORE => extra += 1
      _ => ()
    }
  }
  extra
}
