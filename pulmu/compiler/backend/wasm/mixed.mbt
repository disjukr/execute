// SPDX-License-Identifier: MIT

///|
/// The probed stripe path and the leased private stack path use the
/// same renamed operands. A stack span needs no second translation.
fn Code::record_values(
  c : Code,
  s : @ir.Step,
  alignment : Int32,
  reduced : Bool,
  stream : Bool,
  direct~ : Bool = false,
  offset~ : Int32? = None,
  deferred~ : @optimize.DeferredFlags? = None,
) -> Unit {
  c.constants = Some(s.nodes)
  // All nodes before the single Check compute its guest address.
  // We already have the host page and the checked byte offset.
  let mut checked = false
  for i, node in s.nodes {
    let id = @ir.SLOTS + i
    if deferred is Some(flags) && !flags.early[id] {
      continue
    }
    match node {
      Literal(_) | CodeAddress(_) => continue
      Check(_, _, _, _) => {
        checked = true
        if direct {
          c.get(TARGET)
        } else if offset is Some(at) {
          c.field_pointer()
          if at != 0 {
            c.lit(at.to_uint64())
            c.op(0x7c)
          }
        } else {
          c.get(FIRST)
          c.get(SAVED_PTR)
          c.op(0x7c)
        }
      }
      _ if !checked => continue
      TrapIf(cond, 18) => {
        // Record paths have not published this trip's stores or
        // registers. Release their stripe and retry the original head.
        c.value(cond)
        c.raw(b"\x50\x45\x04\x40")
        c.unlock(LOCK_LOW)
        c.with_index(0x0c, if stream { 3 } else { 1 })
        c.op(0x0b)
        continue
      }
      Load(_, _, _) if reduced => c.get(CARRY_OUT)
      Load(ptr, offset, bytes) =>
        c.scalar_load(ptr, offset, bytes, aligned=alignment >= bytes)
      _ => c.node(node, 0, id)
    }
    c.set(c.slot(id))
  }
}

///|
/// One entry guard covers each checked scalar access. Nothing may call
/// the host until every load, write and register assignment commits.
/// Leave an open label around the original fully checked block.
fn Code::stack_span(
  c : Code,
  span : @optimize.StackSpan,
  count : Int32,
) -> Unit {
  c.raw(b"\x02\x40\x02\x40")
  c.record_values(
    span.step,
    1,
    false,
    false,
    offset=Some(span.offset),
    deferred=span.flags,
  )
  for store in span.step.stores {
    c.store(store)
  }
  if span.flags is Some(flags) {
    c.delay_flags(flags)
  } else {
    c.assign(span.step.writes)
  }
  c.retire(count)
  c.constants = None
  c.raw(b"\x0c\x01\x0b")
}

///|
/// The low-page entry proves the complete range is resident, private
/// and writable under the live lease. From that point until commit,
/// all operands are plain Wasm accesses with no calls or traps. A
/// miss resumes the original checked fragments before any change.
fn Code::private_record(
  c : Code,
  plan : @optimize.Mixed,
  count : Int32,
  repeat~ : Bool = false,
) -> Unit {
  let s = plan.step
  c.raw(b"\x02\x40\x02\x40")
  c.value(plan.base)
  if plan.low != 0UL {
    c.lit(plan.low)
    c.op(0x7c)
  }
  c.raw(b"\xa7\xad")
  c.set(MOVE_ADDRESS)
  c.indexed_span(plan.extent, TARGET)
  c.set(TARGET)
  if repeat {
    // Enter only with the initial block budget paid. Publish any
    // stripes inherited from the checked arm before reusing this
    // pointer. The inner loop cannot call out or revoke the lease.
    c.publish_word()
    c.get(FUEL)
    c.set(ACQUIRED_FUEL)
    c.loop_limit(count)
    c.raw(b"\x03\x40")
  }
  c.record_values(s, 1, false, false, direct=true)
  for store in s.stores {
    c.store(store)
  }
  c.assign(s.writes)
  c.retire(count)
  c.constants = None
  if repeat {
    // Charge full trips. The outer link records all votes from the
    // fuel delta, polls at the usual interval and handles a short tail.
    c.value(@ir.PC)
    c.address(s.pc)
    c.op(0x51)
    c.get(FUEL)
    c.get(LOOP_LIMIT)
    c.raw(b"\x5a\x71\x0d\x00\x0b")
  }
  c.raw(b"\x0c\x01\x0b")
}

///|
/// Enter the regular block on a miss, a split span or an executable
/// alias. No callback after taking the stripe. The caller has reserved
/// the budget for every instruction, including the terminal transfer.
/// Leave one open label around the slow path.
fn Code::mixed(
  c : Code,
  plan : @optimize.Mixed,
  count : Int32,
  reduction : @optimize.Reduction?,
  path_depth~ : (Int32, UInt64?)? = None,
) -> Unit {
  let s = plan.step
  c.raw(b"\x02\x40\x02\x40")
  let stream = plan.stride != 0 || plan.repeats
  let sampled = plan.rights == 1
  if path_depth is Some(_) {
    c.get(FUEL)
    c.lit(count.to_uint64())
    c.raw(b"\x54\x0d\x00")
  }
  c.value(plan.base)
  if plan.low != 0UL {
    c.lit(plan.low)
    c.op(0x7c)
  }
  c.tee(TARGET)
  c.lit(4095UL)
  c.op(0x83)
  c.tee(SAVED_PTR)
  c.lit((4096 - plan.extent).to_uint64())
  c.raw(b"\x56\x0d\x00")
  // Non-atomic Wasm alignment is a hint. The range above, plus a
  // generation check or one exclusive stripe, covers every byte even
  // when the first record is unaligned. Only the lock itself is atomic.
  c.get(FRAME)
  c.get(TARGET)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.lit(plan.rights.to_uint64())
  c.raw(b"\x84\x10")
  c.probe_calls.push(c.bytes.length())
  c.op(0)
  c.tee(FIRST)
  c.lit(4095UL)
  c.raw(b"\x83\x50\x45\x0d\x00")
  if stream || c.batch {
    // A parent block may still own several stripes. Never attempt
    // a blocking acquisition with that set held. The probe above
    // cannot fill a translation, notify a writer or enter the host.
    c.publish_word()
  }
  if stream {
    c.get(FUEL)
    c.set(ACQUIRED_FUEL)
    c.loop_limit(count)
  }
  c.stripe(FRAME, FIRST)
  if sampled {
    c.start_generation(LOCK_LOW, STAMP)
  } else {
    c.set(LOCK_LOW)
    c.spin(LOCK_LOW)
  }
  if reduction is Some(red) {
    c.reduce_array(plan, red)
  } else if stream {
    c.raw(b"\x02\x40\x03\x40")
  }
  c.record_values(s, plan.alignment, reduction is Some(_), stream)
  if sampled && reduction is None {
    // Speculative values stay in scratch locals until the generation
    // agrees. Re-enter the scalar path for this trip on a conflict.
    c.end_sample(word=LOCK_LOW, generation=STAMP)
    c.op(0x45)
    c.with_index(0x0d, if stream { 2 } else { 0 })
  }
  for store in s.stores {
    c.store(store, aligned=plan.alignment >= store.bytes)
  }
  if !stream && !sampled {
    c.unlock(LOCK_LOW)
  }
  c.assign(s.writes)
  c.retire(count)
  c.constants = None
  if stream && reduction is None {
    // Each next offset is an unsigned displacement inside the original
    // page. A negative stride that underflows is also out of range.
    c.value(@ir.PC)
    c.address(s.pc)
    c.raw(b"\x52\x0d\x01")
    c.get(FUEL)
    c.get(LOOP_LIMIT)
    c.raw(b"\x54\x0d\x01")
    if plan.repeats {
      // SSA proved the next trip uses the same record, including
      // the stack pointer restored by an inlined return.
      c.raw(b"\x0c\x00\x0b\x0b")
    } else {
      c.get(SAVED_PTR)
      c.lit(plan.stride.to_int64().reinterpret_as_uint64())
      c.op(0x7c)
      c.tee(SAVED_PTR)
      c.lit((4096 - plan.extent).to_uint64())
      c.raw(b"\x58\x0d\x00\x0b\x0b")
    }
    if !sampled {
      c.unlock(LOCK_LOW)
    }
  }
  if path_depth is Some((depth, epoch)) {
    // Continue through dispatch with the actual final PC. An independent
    // entry into any inlined block still executes its original code.
    c.path_exit(s.pc, depth + 2, epoch)
    c.raw(b"\x0b\x0b")
  } else {
    c.raw(b"\x0c\x01\x0b")
  }
}
