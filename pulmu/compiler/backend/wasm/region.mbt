// SPDX-License-Identifier: MIT

///|
fn Code::retire(self : Code, count : Int32) -> Unit {
  self.get(FUEL)
  self.lit(count.to_uint64())
  self.op(0x7d)
  self.set(FUEL)
}

///|
fn Code::block_budget(
  c : Code,
  count : Int32,
  depth : Int32,
  checked : Bool,
) -> Unit {
  c.get(FUEL)
  c.lit(count.to_uint64())
  c.op(0x54)
  if checked {
    c.with_index(0x0d, depth + 1)
  } else {
    c.raw(b"\x04\x40")
    c.lit(24UL)
    c.set(STOP)
    c.with_index(0x0c, depth + 1)
    c.op(0x0b)
  }
}

///|
fn Code::step(
  self : Code,
  step : @ir.Step,
  depth : Int32,
  count : Int32,
  inline_moves~ : Bool = true,
  scan~ : @optimize.Scan? = None,
  single~ : Array[Int32]? = None,
  grouped_reads~ : Bool = false,
  grouped_stores~ : Bool = false,
  private_group~ : Bool = false,
  array_pointer~ : Int32 = -1,
  array_cache~ : Int32 = -1,
  saved~ : Int32 = -1,
  cycle~ : @optimize.Cycle? = None,
  flags~ : @optimize.ExitFlags? = None,
  deferred~ : @optimize.DeferredFlags? = None,
  prefix~ : @optimize.Prefix32? = None,
  widths~ : @optimize.WordPlan? = None,
  returned~ : Bool = false,
  stack_word~ : @optimize.SavedWord? = None,
  activation~ : InlineFrame? = None,
  cursor~ : @optimize.RegionRange? = None,
  remember_store~ : Bool = false,
  owned~ : Bool = false,
  span~ : (Int32, Int32)? = None,
  looping~ : Bool = false,
) -> Unit {
  let outer = depth
  let depth = if prefix is Some(p) && p.count > 0 { 0 } else { outer }
  if self.float_facts is Some(state) {
    // A scalar x87 operation, MMX or a state save may read the raw
    // exponent, or write just one half of a register pair.
    let mut raw = step.writes.any(w => w.0 >= @ir.ST && w.0 < @ir.ST + 16)
    step.each_input(id => if id >= @ir.ST && id < @ir.ST + 16 { raw = true })
    if raw && state.may_defer {
      self.fp_materialize()
    }
    if raw || step.writes.any(w => w.0 >= @ir.FCW && w.0 <= @ir.FTW) {
      self.float_facts = Some({
        ..unknown_float,
        may_defer: !raw && state.may_defer,
      })
    }
  }
  if self.stack_fields is Some((offsets, low, high)) {
    self.fields = offsets.get(step.pc).map(d => (@ir.SP, low - d, high - d))
  }
  self.single_page = single
  self.vector_count = 0
  self.held = owned
  if self.short_access {
    // Materialize literals at use sites. A preheader can still bind
    // the integer expressions that depend on them.
    self.constants = Some(step.nodes)
    if self.aliases is None {
      self.stack = stack_values(step)
      if self.typed is Some(temps) &&
        self.stack is Some(uses) &&
        cycle is None &&
        flags is None &&
        span is None &&
        scan is None &&
        cursor is None &&
        array_pointer < 0 &&
        array_cache < 0 {
        temps.start(step, uses, widths)
      }
    }
  }
  // Translating a page may enter a section lease or the fault handler.
  // Resolve the entire writable operand before taking the memory lock.
  let rmw = self.shared &&
    !step.stores.is_empty() &&
    (
      step.barrier ||
      (
        !owned &&
        !grouped_reads &&
        cycle is None &&
        scan is None &&
        flags is None &&
        span is None &&
        step.single_update()
      )
    )
  // A single_update has exactly one load and one store, with no
  // possible exit, service call or other memory operation in between.
  let private_update = rmw &&
    !step.barrier &&
    self.paged &&
    self.short_access &&
    self.versioned &&
    !self.batch &&
    self.low_index() &&
    self.aliases is None &&
    inline_moves &&
    !grouped_stores &&
    saved < 0 &&
    array_pointer < 0 &&
    array_cache < 0 &&
    cursor is None
  if step.barrier {
    self.publish_word()
  }
  if step.barrier && !rmw {
    self.raw(b"\xfe\x03\x00")
  }
  let repeat_reads = grouped_reads &&
    self.shared &&
    !self.batch &&
    cycle is Some({ header, .. }) &&
    header > 0
  let mut i = 0
  let mut sampled = false
  let mut field_access = false
  let mut move_to = None
  let mut known = saved
  let early = match (cycle, flags, deferred) {
    (Some(plan), _, _) => Some(plan.early)
    (_, Some(plan), _) => Some(plan.early)
    (_, _, Some(plan)) => Some(plan.early)
    _ =>
      match prefix {
        Some({ flags: Some(plan), .. }) => Some(plan.early)
        _ => None
      }
  }
  if cursor is Some(plan) {
    i = self.range_read(step, plan, depth)
  }
  while i < step.nodes.length() {
    if cycle is Some(plan) && i == plan.header {
      if repeat_reads {
        // The header immediately follows the only check. A read-only
        // cycle has no other memory access, trap or callback.
        self.get(FUEL)
        self.set(ACQUIRED_FUEL)
        self.loop_limit(count)
        self.sample_group(step, @ir.SLOTS + i - 1, repeat=true)
        sampled = true
      }
      self.raw(b"\x03\x40")
    }
    if (self.aliases is Some(table) && table[i] != 0) ||
      (self.stack is Some(uses) && uses[i] == 1) {
      i += 1
      continue
    }
    let node = step.nodes[i]
    if grouped_reads && node is TrapIf(cond, 18) {
      // The preceding POPs have not committed. Resolve a bad RET at
      // its own PC by replaying the group as individual instructions.
      self.value(cond)
      self.raw(b"\x50\x45\x04\x40")
      if self.held {
        self.release()
      }
      self.replay(depth + 1)
      self.op(0x0b)
      i += 1
      continue
    }
    // Recheck the address after combining steps. A stack access or
    // any unrelated translation must still run its regular checks.
    if span is Some(field) &&
      node is Check(addr, bytes, false, write) &&
      @optimize.covered_field(step, addr, bytes, field) {
      self.record_operand(
        @ir.SLOTS + i,
        addr,
        bytes,
        write,
        depth,
        if looping {
          span
        } else {
          None
        },
      )
      // Uncached writes in a loop can still notify a code alias.
      field_access = !looping
      i += 1
      continue
    }
    if private_update && node is Check(a, bytes, aligned, true) {
      self.update_pointer(depth, a, bytes, aligned, @ir.SLOTS + i)
      self.held = true
      i += 1
      continue
    }
    if node is Check(_, _, _, _) {
      self.pinned = false
    }
    if early is Some(live) && !live[@ir.SLOTS + i] {
      i += 1
      continue
    }
    if array_cache >= 0 && node is Check(a, bytes, false, false) {
      self.array_read(
        a,
        bytes,
        @ir.SLOTS + i,
        array_pointer,
        array_cache,
        depth,
      )
      i += 2
      continue
    }
    if array_pointer >= 0 && node is Check(a, bytes, false, write) {
      let ptr = @ir.SLOTS + i
      if write {
        move_to = Some(a)
        i += 1
      } else {
        self.get(RANGE_ROOM)
        self.raw(b"\x50\x04\x40")
        // The span probe already failed or ran out of room. Go
        // straight to the adapter, which checks the current mapping.
        self.move_call(a, bytes, None, ptr + 1, depth + 1, retry_lease=false)
        self.op(0x05)
        self.get(self.slot(array_pointer))
        self.set(self.slot(ptr))
        self.scalar_load(ptr, 0, bytes)
        self.set(self.slot(ptr + 1))
        self.op(0x0b)
        i += 2
      }
      continue
    }
    if known >= 0 && node is Check(_, _, _, _) {
      self.get(self.slot(known))
      self.set(self.slot(@ir.SLOTS + i))
      known += 1
      i += 1
      continue
    }
    if cycle is Some(_) && node is Check(_, _, _, true) {
      self.get(SAVED_PTR)
      self.set(self.slot(@ir.SLOTS + i))
      i += 1
      continue
    }
    // A private group has exactly one check before its loads or
    // stores. A failed probe branches to the untouched scalar sequence
    // without publishing any state or replacing the containing module.
    if private_group && node is Check(a, bytes, false, write) {
      let ptr = @ir.SLOTS + i
      if self.field_offset(a, bytes) is Some(offset) {
        self.field_pointer()
        if offset > 0 {
          self.lit(offset.to_uint64())
          self.op(0x7c)
        }
      } else {
        self.value(a)
        self.set(MOVE_ADDRESS)
        self.indexed_span(bytes, TARGET)
      }
      self.set(self.slot(ptr))
      if !write {
        self.read_group(step, ptr)
        sampled = true
      }
      i += 1
      continue
    }
    if grouped_stores && node is Check(a, bytes, false, true) {
      self.bank = translation_bank(step, a)
      let ptr = @ir.SLOTS + i
      self.map_operand(
        depth,
        a,
        bytes,
        true,
        ptr,
        first_offset=step.stores[0].offset,
      )
      self.set(self.slot(ptr))
      // An executable alias must publish the first store before
      // fetching the second instruction. Replay on that rare path.
      self.get(ALIAS)
      self.raw(b"\x50\x45")
      self.replay_if(depth)
      i += 1
      continue
    }
    // Never consume the load that opens a cycle header.
    if self.outline &&
      cycle is None &&
      grouped_reads &&
      !step.barrier &&
      node is Check(a, 16, false, false) &&
      pair_loads(step, @ir.SLOTS + i) is Some((low, high)) {
      self.move_call(a, 16, None, low, depth, high=Some(high))
      sampled = true
      i += 1
      continue
    }
    if cycle is None &&
      !step.barrier &&
      scan is None &&
      !grouped_reads &&
      node is Check(a, bytes, aligned, write) &&
      (
        self.outline ||
        (
          activation is Some(f) &&
          (bytes == 4 || bytes == 8) &&
          f.offset(step, a, bytes) is Some(_)
        )
      ) &&
      bytes is (1 | 2 | 4 | 8 | 16) {
      let ptr = @ir.SLOTS + i
      let wide = bytes == 16
      let width = if wide { 8 } else { bytes }
      let next = i + (if wide { 3 } else { 2 })
      // A vector has two consecutive projections of the same check.
      // Both halves must be available before either can escape.
      // CALL/PUSH through memory read the source before checking the
      // stack destination. The later store has a separate translation.
      if !write &&
        next <= step.nodes.length() &&
        step.stores.all(s => s.address > ptr) &&
        step.nodes[i + 1] is Load(lo, 0, len) &&
        lo == ptr &&
        len == width &&
        (!wide || (step.nodes[i + 2] is Load(hi, 8, 8) && hi == ptr)) &&
        !step.nodes[next:].any(n => n is Load(addr, _, _) && addr == ptr) {
        if aligned {
          self.require_aligned(depth, a, bytes)
        }
        let from_stack = if bytes == 4 &&
          stack_word is Some(saved) &&
          saved.ptr == ptr &&
          self.stack_word_offset(step, a) == Some(saved.offset) {
          stack_word
        } else {
          None
        }
        if !self.pop_word(step.pc, a, bytes, ptr + 1, depth) &&
          !self.inline_move(
            activation,
            step,
            a,
            bytes,
            None,
            ptr + 1,
            depth,
            saved=stack_word,
          ) {
          self.move_call(
            a,
            bytes,
            None,
            ptr + 1,
            depth,
            from_stack~,
            indexed=inline_moves,
          )
        }
        i = next
        continue
      }
      // Delay a plain store only across pure expressions. An RMW,
      // another check or any possible trap keeps the original order.
      if write &&
        step.stores.length() == (if wide { 2 } else { 1 }) &&
        step.stores[0].address == ptr &&
        step.stores[0].offset == 0 &&
        step.stores[0].bytes == width &&
        (
          !wide ||
          (
            step.stores[1] is { address: hi, offset: 8, bytes: 8, .. } &&
            hi == ptr
          )
        ) &&
        step.nodes[i + 1:].all(n => {
          n is (CodeAddress(_) | Literal(_) | Bin(_, _, _) | Select(_, _, _))
        }) {
        if aligned {
          self.require_aligned(depth, a, bytes)
        }
        move_to = Some(a)
        i += 1
        continue
      }
    }
    if self.short_access && node is (Literal(_) | CodeAddress(_)) {
      i += 1
      continue
    }
    if node is Check(a, _, _, _) &&
      (self.stream_banks() || (self.paged && !self.shared)) {
      self.bank = translation_bank(step, a)
    }
    if grouped_reads && self.shared && !self.held && node is Load(ptr, _, _) {
      if !sampled {
        self.sample_group(step, ptr)
        sampled = true
      }
      i += 1
      continue
    }
    let protect = self.shared && !self.held && node is Load(_, _, _)
    if protect &&
      self.versioned &&
      !rmw &&
      (scan is None || self.short_access) &&
      node is Load(ptr, offset, bytes) {
      let wide = offset == 0 &&
        bytes == 8 &&
        i + 1 < step.nodes.length() &&
        step.nodes[i + 1] is Load(other, 8, 8) &&
        other == ptr
      if wide {
        if self.short_access && !step.barrier && scan is None {
          self.sample_load(ptr, 0, 16)
          self.vector_results(i)
          i += 2
          continue
        }
      } else {
        if scan is Some(plan) {
          self.scan(plan, ptr, count)
        }
        self.sample_load(ptr, offset, bytes)
        self.set(self.slot(@ir.SLOTS + i))
        i += 1
        continue
      }
    }
    if protect && node is Load(ptr, _, _) {
      self.acquire(ptr)
      self.held = rmw
    }
    if scan is Some(plan) && node is Load(ptr, _, _) {
      self.scan(plan, ptr, count)
    }
    // Keep scalar reads at their original widths. A wider vector
    // read can stall behind separate, recently issued stores.
    if i + 1 < step.nodes.length() &&
      !(grouped_reads && node is Load(_, _, _)) &&
      self.pair(node, step.nodes[i + 1], i) {
      i += 2
    } else {
      if self.typed is None || !self.save_word(i) {
        self.node(node, depth, @ir.SLOTS + i)
        self.set(self.slot(@ir.SLOTS + i))
      }
      i += 1
    }
    if protect && !rmw {
      self.release()
    }
  }
  let fill = if self.byte_fills &&
    count == 1 &&
    step.branches &&
    self.paged &&
    !field_access &&
    !grouped_stores &&
    saved < 0 &&
    move_to is None &&
    cycle is None &&
    flags is None &&
    deferred is None &&
    !private_group &&
    !owned &&
    !self.held &&
    (!self.shared || self.versioned) &&
    fill_cursor_width(step) is Some(bits) &&
    !(self.aliases is Some(ids) && ids[step.stores[0].address - @ir.SLOTS] != 0) {
    Some(bits)
  } else {
    None
  }
  if remember_store && !step.stores.is_empty() {
    self.value(step.stores[0].address)
    self.set(SAVED_PTR)
  }
  if move_to is Some(a) {
    let store = step.stores[0]
    if step.stores.length() == 2 {
      self.move_call(
        a,
        16,
        Some(store.value),
        ALIAS,
        depth,
        high=Some(step.stores[1].value),
      )
    } else if array_pointer >= 0 {
      self.get(RANGE_ROOM)
      self.raw(b"\x50\x04\x40")
      self.move_call(
        a,
        store.bytes,
        Some(store.value),
        ALIAS,
        depth + 1,
        retry_lease=false,
      )
      self.op(0x05)
      self.get(self.slot(array_pointer))
      self.set(self.slot(store.address))
      if array_cache >= 0 {
        self.array_lock(array_pointer)
      }
      self.store(store)
      if array_cache >= 0 {
        self.array_unlock(array_pointer)
      }
      self.lit(0UL)
      self.set(ALIAS)
      self.op(0x0b)
    } else if !self.push_word(step.pc, a, store, depth) &&
      !self.inline_move(
        activation,
        step,
        a,
        store.bytes,
        Some(store.value),
        ALIAS,
        depth,
      ) {
      self.move_call(
        a,
        store.bytes,
        Some(store.value),
        ALIAS,
        depth,
        indexed=inline_moves,
      )
    }
  } else if self.shared &&
    !self.held &&
    self.paged &&
    step.stores.length() > 1 &&
    step.stores.any(s => s.address != step.stores[0].address) {
    for i, store in step.stores {
      if i == 0 || step.stores[i - 1].address != store.address {
        self.acquire(store.address)
      }
      self.store(store)
      if i + 1 == step.stores.length() ||
        step.stores[i + 1].address != store.address {
        self.release()
      }
    }
  } else {
    if !private_group && self.shared && !self.held && !step.stores.is_empty() {
      self.acquire(step.stores[0].address)
    }
    if !self.store_pair(step.stores) {
      for store in step.stores {
        self.store(store)
      }
    }
    if fill is None &&
      !private_group &&
      self.shared &&
      !step.stores.is_empty() &&
      (!self.batch || step.barrier) {
      if private_update {
        self.get(STAMP)
        self.raw(b"\x42\x01\x52\x04\x40")
      }
      self.release()
      if private_update {
        self.op(0x0b)
      }
    }
  }
  self.held = false
  let count = if prefix is Some(p) && p.count > 0 {
    self.retire_prefix(p, step.pc, outer)
    count + p.count
  } else {
    count
  }
  let depth = outer
  if cycle is Some(plan) {
    // Only skip exit values if a full, non-faulting iteration follows.
    // The committed PC of a back edge is already the loop header.
    self.value(plan.target)
    self.address(step.pc)
    self.op(0x51)
    if repeat_reads {
      // This atomic observation is the next iteration's read. A
      // changed stripe ends the cycle with the current trip committed.
      self.end_sample(word=LOCK_HIGH, generation=CARRY_OUT)
      self.op(0x71)
    }
    if owned || repeat_reads {
      self.get(FUEL)
      self.lit(count.to_uint64())
      self.op(0x7d)
      self.get(LOOP_LIMIT)
      self.op(0x5a)
    } else {
      self.get(FUEL)
      self.lit(count.to_uint64() * 2UL)
      self.op(0x5a)
    }
    self.raw(b"\x71\x04\x40")
    self.assign(plan.carry)
    self.retire(count)
    self.raw(b"\x0c\x01\x0b\x0b")
    self.exit_values(step, plan.early, depth)
  }
  let postpone = prefix is Some({ defer_pc: true, .. })
  if prefix is Some(p) && p.defer_pc {
    self.begin_prefix(p, step)
  } else if flags is Some(plan) {
    // Keep direct register copies live across the optional flag writes.
    self.push_values(plan.live)
    self.get(FUEL)
    self.lit((count + plan.needed).to_uint64())
    self.op(0x54)
    if plan.leased {
      // With no live stack range, preserve the predecessor's flags
      // in case the following access faults or needs scalar replay.
      self.with_index(0x23, self.epoch_global.to_int())
      self.raw(b"\x45\x72")
      self.get(STACK_PTR)
      self.raw(b"\x50\x72")
    }
    if plan.arm is Some(pc) {
      self.value(plan.target)
      self.address(pc)
      self.raw(b"\x52\x72")
    }
    self.raw(b"\x04\x40")
    self.exit_values(step, plan.early, depth + 1)
    self.assign(plan.late)
    self.op(0x0b)
    self.commit_values(plan.live)
    // A prepaid successor can consume CF before replacing PF. The
    // conditional assignment above skips that PF on the internal edge,
    // so the surviving flag locals must mark the bank current here.
    if self.recipes is Some(_) &&
      plan.late.any(p => p.0 == @ir.PF) &&
      plan.live.any(p => p.0 >= @ir.CF && p.0 <= @ir.OF) {
      self.discard_flags(VALUE + @ir.PF)
    }
  } else if deferred is Some(plan) {
    self.delay_flags(plan, returned~)
  } else {
    self.assign(step.writes)
  }
  if !postpone {
    self.retire(count)
  }
  self.constants = None
  self.stack = None
  if self.typed is Some(temps) {
    temps.active = None
  }
  self.vector_count = 0
  if step.event is Some(event) {
    self.lit(event.code().to_uint64())
    self.set(STOP)
    self.with_index(0x0c, depth)
  }
  if self.paged &&
    !field_access &&
    !grouped_stores &&
    saved < 0 &&
    !step.stores.is_empty() {
    // Keep the original writer stripe until all elements are visible.
    // A code alias ends the batch at the first ordinary store.
    if fill is Some(bits) {
      self.fill_tail(step, bits)
      if self.shared && !self.batch {
        self.release()
      }
    }
    self.check_alias(if postpone { 0 } else { depth })
  }
}

///|
fn Code::exit_values(
  self : Code,
  step : @ir.Step,
  early : FixedArray[Bool],
  depth : Int32,
) -> Unit {
  for i, node in step.nodes {
    if !early[@ir.SLOTS + i] &&
      !(node is (Literal(_) | CodeAddress(_))) &&
      !(self.stack is Some(uses) && uses[i] == 1) &&
      !(self.aliases is Some(table) && table[i] != 0) {
      self.node(node, depth, @ir.SLOTS + i)
      self.set(self.slot(@ir.SLOTS + i))
    }
  }
}

///|
/// Keep all right-hand sides on the stack until every source register
/// has been read. This also handles overlapping destinations.
fn Code::assign(self : Code, writes : Array[(Int32, Int32)]) -> Unit {
  self.push_values(writes)
  self.commit_values(writes)
}

///|
/// A frame destination keeps its address below the value until
/// every right-hand side is ready, including overlapping swaps.
fn Code::push_values(self : Code, writes : Array[(Int32, Int32)]) -> Unit {
  for (slot, id) in writes {
    if self.in_frame(slot) {
      self.get(FRAME)
    }
    self.value(id)
  }
}

///|
fn Code::commit_values(self : Code, writes : Array[(Int32, Int32)]) -> Unit {
  for j = writes.length() - 1; j >= 0; j = j - 1 {
    let slot = writes[j].0
    if self.in_frame(slot) {
      // Sparse outputs skip Code::set. A full eager assignment
      // still invalidates any previous recovery definition.
      self.discard_flags(VALUE + slot)
      self.mem(0x37, 3, slot * 8)
    } else {
      self.set(VALUE + slot)
    }
  }
}

///|
fn Code::save(self : Code, slot : Int32, index : Int32) -> Unit {
  self.get(FRAME)
  self.get(index)
  self.mem(0x37, 3, slot * 8)
}

///|
/// A full iteration needs at least count instructions left. For a
/// shared loop, also require that fewer than PUBLISH_INTERVAL have
/// run since acquisition. Ignore a wrapped subtraction on a short slice.
fn Code::loop_limit(c : Code, count : Int32) -> Unit {
  if c.shared {
    c.get(ACQUIRED_FUEL)
    c.lit(@ir.PUBLISH_INTERVAL - 1UL)
    c.op(0x7d)
    c.lit(count.to_uint64())
    c.get(ACQUIRED_FUEL)
    c.lit(@ir.PUBLISH_INTERVAL - 1UL + count.to_uint64())
    c.raw(b"\x56\x1b")
  } else {
    c.lit(count.to_uint64())
  }
  c.set(LOOP_LIMIT)
}

///|
fn Code::yield_if_spent(self : Code, depth : Int32) -> Unit {
  self.get(FUEL)
  self.op(0x50)
  self.with_index(0x0d, depth)
}

///|
/// A frame slot written only on a few arms can stay in the frame.
/// Save common entry and exit traffic without adding a runtime test.
/// Keep the PC and slots written on self edges local. Counts affect
/// placement only. Every write must still be visible on exit.
const FRAME_WRITE_LIMIT = 1

///|
/// Count the frame accesses paid on individual blocks before committing
/// a slot to an unconditional load or store at the body boundary.
/// A self edge can repeat inside a single dispatch. Never use it as
/// evidence that a different block is cold.
fn profiled_slots(
  blocks : Array[@cfg.Block],
  writes : FixedArray[Int32],
  rows : Map[UInt64, @ir.BlockWeight],
) -> FixedArray[Int32] {
  // A 14-bit visit count can never reach this bound. Use it to
  // exclude unknown or excessively frequent operands.
  let unknown = 1 << 14
  let hits = FixedArray::make(@ir.SLOTS, 0)
  let mut busiest = 0
  for block in blocks {
    let loop_head = block.successors.contains(block.pc)
    let visits = if !loop_head &&
      rows.get(block.pc) is Some(row) &&
      row.size == block.steps.length() &&
      row.visits > 0 {
      busiest = busiest.max(row.visits)
      row.visits
    } else {
      unknown
    }
    for step in block.steps {
      step.each_input(slot => {
        if slot >= 0 && slot < @ir.SLOTS {
          hits[slot] = (hits[slot] + visits).min(unknown)
        }
      })
      for (slot, _) in step.writes {
        hits[slot] = (hits[slot] + visits).min(unknown)
      }
    }
  }
  guard busiest >= 32 else { return writes }
  // Reuse the scratch array as the placement table. Keep the original
  // write set intact for the region exit, including partial executions.
  for slot in 0..<@ir.SLOTS {
    hits[slot] = if slot != @ir.PC && hits[slot] > 0 && hits[slot] < busiest {
      FRAME_WRITE_LIMIT
    } else {
      writes[slot]
    }
  }
  hits
}

///|
fn Code::guard_segments(
  c : Code,
  segments : Int32,
  fallback~ : Bool = false,
) -> Unit {
  if segments != 0 {
    let code_limit = (segments & @optimize.CS_LIMIT_GUARD) != 0
    let data_bases = segments & 15
    if code_limit {
      c.get(FRAME)
      c.mem(0x28, 2, @ir.CODE_SELECTORS * 8 + 4)
    }
    if data_bases != 0 {
      let mut seen = false
      for i in 0..<4 {
        if (data_bases & (1 << i)) != 0 {
          c.get(FRAME)
          c.mem(0x29, 3, (@ir.DATA_BASES + i) * 8)
          if seen {
            c.op(0x84)
          }
          seen = true
        }
      }
      c.raw(b"\x50\x45")
      if code_limit {
        c.op(0x72)
      }
    }
    if fallback {
      c.raw(b"\x0d\x00")
      return
    }
    c.raw(b"\x04\x40")
    c.get(BUDGET)
    c.raw(b"\x50\x45\x04\x40")
    if c.returning_stop() {
      c.lit(25UL)
      c.set(STOP)
      c.save_boundary()
    } else {
      c.get(FRAME)
      c.lit(25UL)
      c.mem(0x37, 3, @ir.SLOTS * 8)
    }
    c.raw(b"\x0b\x42\x00")
    c.private_results()
    c.raw(b"\x0f\x0b")
  }
}

///|
/// Large PE32 baselines collect unrelated public entries. With no
/// measured visits yet, keep a slot in the frame when even two direct
/// accesses per mention would be cheaper than one per active block.
/// A self loop can repeat a use arbitrarily often. Trap-only labels
/// and NOP padding cannot make the remaining slots look colder.
fn baseline_slots32(
  blocks : Array[@cfg.Block],
  writes : FixedArray[Int32],
) -> FixedArray[Int32] {
  let hits = FixedArray::make(@ir.SLOTS, 0)
  let mut active = 0
  for block in blocks {
    let cost = if block.successors.contains(block.pc) {
      blocks.length()
    } else {
      1
    }
    let mut touched = false
    fn visit(slot : Int32) -> Unit {
      if slot >= 0 && slot < @ir.SLOTS && slot != @ir.PC {
        touched = true
        hits[slot] += cost
      }
    }
    for step in block.steps {
      step.each_input(visit)
      for (slot, _) in step.writes {
        visit(slot)
      }
    }
    active += touched.to_int()
  }
  guard active >= 8 else { return writes }
  // Leave the shared arithmetic flag bank to the flag analysis.
  // Reuse scratch space and retain the independent dirty set.
  for slot in 0..<@ir.SLOTS {
    hits[slot] = if (slot < 8 || slot > @ir.OF) &&
      hits[slot] > 0 &&
      hits[slot] * 2 < active {
      FRAME_WRITE_LIMIT
    } else {
      writes[slot]
    }
  }
  hits
}

///|
fn Code::plan_slots(
  c : Code,
  blocks : Array[@cfg.Block],
  sparse~ : Bool,
  baseline32~ : Bool = false,
  profile~ : Map[UInt64, @ir.BlockWeight]?,
) -> FixedArray[Int32] {
  let writes = FixedArray::make(@ir.SLOTS, 0)
  for block in blocks {
    let cycle = sparse && block.successors.contains(block.pc)
    for step in block.steps {
      for (slot, _) in step.writes {
        if cycle || slot == @ir.PC {
          writes[slot] = FRAME_WRITE_LIMIT + 1
        } else {
          writes[slot] += 1
        }
      }
    }
  }
  if sparse {
    c.sparse = Some(
      match profile {
        Some(rows) => profiled_slots(blocks, writes, rows)
        None if baseline32 && blocks.length() >= 12 =>
          baseline_slots32(blocks, writes)
        None => writes
      },
    )
  }
  writes
}

///|
/// Compile a linked set of basic blocks. Every taken edge, including a
/// return, uses the actual committed PC. An unknown target exits with
/// that PC and the exact retired count.
pub fn emit(
  blocks : Array[@cfg.Block],
  maximum : UInt64,
  optimize~ : Bool = false,
  weights~ : Map[UInt64, @ir.BlockWeight]? = None,
  advice~ : Map[UInt64, Int32]? = None,
  x87~ : Map[UInt64, Int32]? = None,
  region_order~ : Map[UInt64, Int32]? = None,
  record_returns~ : Bool = false,
  loop_edges~ : Array[@ir.LoopEdge]? = None,
  fold_region~ : Bool = false,
  prune_stores~ : Bool = false,
  array_walks~ : Bool = false,
  byte_fills~ : Bool = false,
  pass_budget~ : Int32 = 0,
  count_passes~ : Bool = false,
  loop_bodies~ : Int32 = 0,
  float_functions~ : Int32 = 0,
  path_pages~ : Map[UInt64, @ir.Image]? = None,
  function_pages~ : Map[UInt64, @ir.Image]? = None,
  call_state~ : Int32 = 0,
  cycle_limit~ : Int32 = 1,
  frame_cells~ : Bool = false,
  defer_tags~ : Bool = false,
  cache~ : @baseline.WorkerCache? = None,
  measure~ : ((Int32, Int32) -> Unit)? = None,
  epoch_address~ : UInt64 = 0UL,
  epoch_global~ : Bool = false,
  outline~ : Bool = false,
  series~ : @optimize.Series? = None,
  parameters~ : Int32 = 0,
  records~ : Bool = false,
  deopt~ : Bool = false,
  split_repair~ : Bool = false,
  entry_layout~ : Bool = false,
  image~ : @ir.Image? = None,
  shared~ : Bool = false,
  versioned~ : Bool = false,
  private_memory~ : Bool = false,
  paged~ : Bool = false,
  relocate~ : (UInt64, Bool)? = None,
  call_group~ : CallGroup? = None,
) -> Bytes {
  // Use the ordinary checked lowering for each caller and continuation.
  // An admitted small leaf extends its caller through the result
  // consumer. The outer invocation still owns all independent entries.
  if call_group is Some(group) && group.current < 0 {
    if group.adaptive() {
      group.choose_abi(blocks)
      if group.requested == 14 {
        group.plan_slice(blocks)
      }
    } else if group.mode >= 5 {
      group.plan_values(blocks)
      if group.mode >= 10 {
        let wide = relocate is Some((_, true))
        group.plan_words(blocks, wide)
        if group.mode >= 11 {
          group.plan_pages(blocks, wide)
          if group.mode >= 12 {
            group.plan_slice(blocks)
          }
        }
      }
    } else if group.mode == 4 {
      group.pick_argument(blocks)
    }
  }
  let preferred = if outline &&
    deopt &&
    series is None &&
    weights is Some(profile) {
    @cfg.preferred_paths(blocks, profile, measure~)
  } else {
    None
  }
  let traced = loop_edges is Some(_)
  let (attempt, pass_facts) = if pass_budget != 0 {
    @specialize.select_pass(
      blocks,
      loop_edges,
      relocate is Some((_, true)),
      pass_budget,
    )
  } else {
    (0, 0)
  }
  // Keep manual comparison modes exact. In automatic jobs the path
  // and the single-entry loop have mutually exclusive recovery layouts.
  let cycle = attempt == 10 || attempt == 18 || attempt == 21
  let call_state = if cycle { 2 } else { call_state }
  // Isolate the return boundary. The arithmetic, range policy and
  // fallback graph are exactly those of the ordinary feasible pass.
  let cycle_limit = if cycle { attempt.min(18) } else { cycle_limit }
  // Count successful completions only in diagnostic builds. A failed
  // proof does not create a counter or select a different path.
  let independent = attempt == 64
  let float_functions = if cycle || independent {
    if count_passes {
      2
    } else {
      1
    }
  } else {
    float_functions
  }
  let loop_bodies = if attempt == 128 {
    if count_passes {
      1 | 2 | 4 | 8
    } else {
      1 | 4 | 8
    }
  } else {
    loop_bodies
  }
  // Inline CALL and RET edges have fixed, forward destination indices.
  let expanding = call_group is Some(group) && group.expanding()
  let blocks = if traced || expanding {
    blocks
  } else if optimize {
    @cfg.layout(blocks, preferred~)
  } else if outline && deopt && series is None {
    call_layout(blocks, preferred)
  } else {
    blocks
  }
  fn has_store(block : @cfg.Block) -> Bool {
    block.steps.any(s => !s.barrier && !s.stores.is_empty())
  }
  // A one-block loop that updates memory can hold its stripe until
  // the publication bound even before branch weights are available.
  // Only opt into replay when the caller has provided a deopt target.
  let updates = optimize &&
    !outline &&
    versioned &&
    series is None &&
    blocks.length() == 1 &&
    blocks[0].successors.contains(blocks[0].pc) &&
    has_store(blocks[0])
  let short_access = paged && deopt && (!optimize || outline || updates)
  // Changes to segment descriptors terminate a region. Check the
  // selected bases and limit once on every entry, including linked
  // labels. A short isolated transfer rarely pays for a base guard.
  // A PE32 page without advice can still close a walk. Use the
  // ordinary guarded segment projection before proving the range.
  let try_arrays = array_walks &&
    paged &&
    deopt &&
    versioned &&
    shared &&
    !traced &&
    series is None &&
    parameters == 0
  let try_leaf = float_functions != 0 &&
    function_pages is None &&
    optimize &&
    paged &&
    versioned &&
    shared &&
    deopt &&
    !traced &&
    relocate is Some((_, false)) &&
    parameters == 0 &&
    series is None &&
    blocks.length() > 1 &&
    blocks[0].root &&
    blocks[0].steps.any(s => s.x87 is Some(_))
  let (blocks, segments, reuse) = if image is Some(source) &&
    (
      short_access ||
      try_leaf ||
      (
        try_arrays &&
        optimize &&
        !source.long_mode &&
        blocks.any(b => {
          @cfg.two_targets(b) && b.successors.any(dst => dst <= b.pc)
        })
      )
    ) {
    @baseline.prepare_region(
      blocks,
      source,
      cache,
      flat_data=!source.long_mode &&
        (
          blocks.length() > 1 ||
          blocks.any(b => b.steps.length() >= 4) ||
          (call_group is Some(g) && (g.passes_words() || g.passes_pages()))
        ),
    )
  } else {
    (blocks, 0, None)
  }
  let looping = !traced &&
    !records &&
    outline &&
    series is None &&
    blocks.length() > 1 &&
    blocks.any(b => b.successors.contains(blocks[0].pc))
  let span = if short_access && (records || looping) && versioned {
    @optimize.record_span(blocks, looping~)
  } else {
    None
  }
  let mapped = span is Some(_)
  // Build a closed trip from the prepared steps, preserving the
  // segment mask. Recompute facts when the original header changed.
  let eligible = try_arrays && !mapped
  let (blocks, closed_walks) = if eligible && optimize && blocks.length() > 1 {
    @optimize.close_array_walks(blocks)
  } else {
    (blocks, Map([]))
  }
  let pe32 = relocate is Some((_, false))
  let try_bodies = loop_bodies != 0 &&
    paged &&
    versioned &&
    shared &&
    deopt &&
    !traced &&
    !mapped &&
    !pe32 &&
    parameters == 0 &&
    series is None
  let fields = (loop_bodies & 16) != 0
  let carry = (loop_bodies & 32) != 0
  let (blocks, closed_bodies) = if try_bodies &&
    (loop_bodies & 8) != 0 &&
    !eligible &&
    optimize &&
    blocks.length() > 1 {
    @optimize.close_loop_bodies(blocks, fields~, carry~)
  } else {
    (blocks, Map([]))
  }
  let reuse = if closed_walks.is_empty() && closed_bodies.is_empty() {
    reuse
  } else {
    None
  }
  let across = paged &&
    image is Some(source) &&
    (traced || blocks.any(b => b.pc - source.base >= 4096UL))
  // A short x87 function can amortize the lease even in a small
  // module. Preserve stripe batching for shared self loops and
  // leave wide shared modules to their ordinary policy.
  let private_float = pe32 &&
    !optimize &&
    !traced &&
    !mapped &&
    outline &&
    short_access &&
    parameters == 0 &&
    series is None &&
    call_group is None &&
    (versioned || !shared) &&
    !@ir.x87_observation() &&
    (
      !shared ||
      (blocks.length() < 4 && !blocks.any(b => b.successors.contains(b.pc)))
    ) &&
    blocks.any(b => many_float_stores(b))
  // Keep a wide baseline compact. The process adapter already has
  // the current tags and the exclusive-reader fast path. Narrow loops
  // and the optimized tiers can still keep their private banks.
  let compact_moves = outline &&
    (!optimize || traced) &&
    !mapped &&
    short_access &&
    versioned &&
    shared &&
    parameters == 0 &&
    series is None &&
    (blocks.length() >= 4 || private_float) &&
    // A multi-page join often enters through a call and leaves through
    // an indirect return. The private mapping lease survives both edges.
    (pe32 || (!across && weights is Some(_))) &&
    !blocks.any(b => {
      b.successors.contains(b.pc) &&
      weights is Some(profile) &&
      profile.get(b.pc) is Some(w) &&
      @cfg.observed_trips(b, w) >= 12
    })
  let batch = mapped ||
    (
      !compact_moves &&
      short_access &&
      versioned &&
      blocks.any(b => {
        b.successors.contains(b.pc) || b.successors.contains(blocks[0].pc)
      }) &&
      (match reuse {
        Some((_, facts)) => facts.any(f => f.stores)
        None => blocks.any(has_store)
      })
    )
  // The checked footprint and the x87 graph come from exactly the
  // same function. A traced path can include the caller and omit
  // some interior labels. Only its verified entry page may fill them.
  let checked_transfer = float_functions != 0 &&
    optimize &&
    paged &&
    pe32 &&
    shared &&
    versioned &&
    deopt &&
    epoch_global &&
    short_access &&
    !mapped &&
    !batch &&
    !frame_cells &&
    !defer_tags &&
    parameters == 0 &&
    series is None &&
    (segments & @optimize.CS_LIMIT_GUARD) != 0
  let open_call = if independent &&
    checked_transfer &&
    across &&
    call_group is None &&
    loop_edges is Some(edges) &&
    path_pages is Some(pages) {
    open_transfer(blocks, edges, pages)
  } else {
    None
  }
  let (leaf, segments) = if open_call is Some((plan, mask)) {
    (Some(plan), segments | mask)
  } else if call_state == 2 && checked_transfer && loop_edges is Some(edges) {
    if attempt == 18 &&
      edges.is_empty() &&
      path_pages is Some(pages) &&
      cycle_callee(blocks, pages) is Some((complete, mask)) &&
      @optimize.float_cycle(complete, edges, limit=cycle_limit, automatic=true)
      is Some(plan) {
      (Some(plan), segments | mask)
    } else {
      (
        @optimize.float_cycle(
          blocks,
          edges,
          limit=cycle_limit,
          commit_at_ret=attempt == 21,
          automatic=cycle,
        ),
        segments,
      )
    }
  } else if try_leaf &&
    !mapped &&
    !batch &&
    !across &&
    (segments & @optimize.CS_LIMIT_GUARD) != 0 {
    (@optimize.float_leaf(blocks, blocks[0].pc), segments)
  } else if float_functions != 0 &&
    function_pages is None &&
    optimize &&
    paged &&
    shared &&
    versioned &&
    deopt &&
    pe32 &&
    parameters == 0 &&
    series is None &&
    !mapped &&
    !batch &&
    image is Some(page) &&
    loop_edges is Some(edges) &&
    edges.last() is Some({ transfer: Exit, .. }) &&
    edges.any(e => e.transfer is Return) &&
    blocks[0].steps.any(s => s.x87 is Some(_)) &&
    @trace.function_blocks(page, blocks[0].pc) is Some(raw) {
    let (flat, mask, _) = @baseline.prepare_region(
      raw,
      page,
      None,
      flat_data=true,
    )
    if (mask & @optimize.CS_LIMIT_GUARD) != 0 &&
      @optimize.float_leaf(flat, blocks[0].pc) is Some(program) {
      (Some(program), segments | mask)
    } else {
      (None, segments)
    }
  } else if function_pages is Some(pages) &&
    optimize &&
    paged &&
    shared &&
    versioned &&
    deopt &&
    pe32 &&
    epoch_global &&
    parameters == 0 &&
    series is None &&
    !mapped &&
    !batch &&
    image is Some(page) &&
    loop_edges is Some(edges) &&
    !(edges.last() is Some({ transfer: Exit, .. })) &&
    @trace.called_function(pages, blocks) is Some(body) {
    let (flat, mask, _) = @baseline.prepare_region(
      body,
      page,
      None,
      flat_data=true,
    )
    if (mask & @optimize.CS_LIMIT_GUARD) != 0 &&
      @optimize.float_leaf(flat, body[0].pc, caller=Some(blocks))
      is Some(program) {
      (Some(program), segments | mask)
    } else {
      (None, segments)
    }
  } else {
    (None, segments)
  }
  // The public entry can precede CALL while a later speculative
  // trip starts at the return site. Expose that second SSA root
  // only inside an unprepaid component. Every block there checks
  // its own budget and the complete state is already committed.
  let rejoin = match (leaf, loop_edges) {
    (Some({ prefix: Some(p), .. }), Some([])) if p.return_pc != blocks[0].pc =>
      Some(p.return_pc)
    _ => None
  }
  let blocks = if rejoin is Some(pc) {
    blocks.map(b => if b.pc == pc { { ..b, root: true, } } else { b })
  } else {
    blocks
  }
  let banks = if batch { memory_loop(blocks) } else { None }
  let stripes = banks.unwrap_or(Single)
  let c = Code::new(
    compact=true,
    role=match call_group {
      Some(group) => group.role()
      None => Ordinary
    },
    epoch_global~,
    leased=private_float ||
      call_group is Some(_) ||
      leaf is Some(_) ||
      (
        shared &&
        versioned &&
        (
          (outline && short_access && blocks.length() >= 4) ||
          (
            split_repair &&
            blocks.any(b => b.steps.any(step => step.x87 is Some(_)))
          )
        )
      ),
    shared~,
    versioned~,
    byte_fills~,
    paged~,
    relocate~,
    short_access~,
    batch~,
    stripes~,
    probe=outline && stripes is (Pair | Window),
  )
  if short_access && call_group is Some(group) && group.requested >= 17 {
    c.typed = Some(TypedLocals::new(reals=group.requested >= 18))
  }
  // Use the PE32 stack group only when its fast arm can probe the
  // private low index. Keep ordinary scalar moves in smaller modules.
  let group_reads = short_access &&
    (versioned || !shared) &&
    (!pe32 || !shared || (c.leased && !batch && series is None))
  let group_stores = group_reads && !mapped && series is None
  fn plan_parts() {
    let result = @specialize.specialize(
      blocks,
      reuse~,
      grouped=short_access,
      group_reads~,
      group_stores~,
    )
    c.role.separate_words(blocks, result)
    result
  }
  // A private signature must cover every result before either
  // endpoint is emitted, including a zero-work guard exit.
  let early = if call_group is Some(group) &&
    group.current < 0 &&
    group.mode >= 6 &&
    optimize &&
    paged &&
    deopt &&
    loop_edges is None {
    let parts = plan_parts()
    group.return_flags(blocks, parts.map(p => p.parts))
    Some(parts)
  } else {
    None
  }
  if call_group is Some(group) && group.current < 0 {
    for i, block in group.members {
      group.current = i
      group.late_epoch = false
      let piece = if i == 0 && group.expanded is Some(plan) {
        plan.blocks
      } else if i == 0 && !group.prefix.is_empty() {
        group.prefix
      } else {
        [block]
      }
      let _ = emit(
        piece,
        maximum,
        optimize=true,
        epoch_global~,
        outline=true,
        deopt=true,
        image~,
        shared~,
        versioned~,
        paged~,
        relocate~,
        call_group~,
      )
      if group.pieces.length() != i + 1 {
        return b""
      }
    }
    group.current = -1
  }
  c.private_inputs()
  c.get(BUDGET)
  c.set(FUEL)
  c.guard_segments(segments)
  if batch {
    c.get(BUDGET)
    c.set(ACQUIRED_FUEL)
    if stripes is Window {
      // The window and all lock addresses must agree in their low
      // six bits, even if the lock base is only eight-byte aligned.
      c.get(FRAME)
      c.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
      c.set(WINDOW_BASE)
    }
  }
  if across || call_group is Some(_) {
    // Paged entry ABI: the third argument carries the validated epoch.
    c.get(DATA)
    c.set(EPOCH)
  }
  if relocate is Some(_) {
    c.get(BASE)
    c.set(ORIGIN)
  }
  if call_group is Some(group) {
    group.capture_sender(c)
  }
  // Bound copies enter with up to two zero-extended immediates.
  // Capture both before SIZE becomes the write cache tag.
  if parameters > 0 {
    c.get(SIZE)
    if parameters == 2 {
      c.raw(b"\xa7\xad")
    }
    c.set(PARAM)
    if parameters == 2 {
      c.get(SIZE)
      c.raw(b"\x42\x20\x88")
      c.set(PARAM + 1)
    }
  }
  // The linked entry receives a 1-based label for this exact body.
  // Parameterized templates, folded series, guarded plans and offline
  // images keep their normal PC dispatch.
  let indexed = call_group is None &&
    entry_layout &&
    short_access &&
    parameters == 0 &&
    series is None &&
    blocks.length() >= 6 &&
    relocate is Some((origin, long_mode)) &&
    // A PE32 label encodes the full modular difference. A 64-bit
    // origin requires every displacement to be sign-extendible.
    (
      !long_mode ||
      blocks.all(b => {
        (b.pc - origin).to_int().to_int64().reinterpret_as_uint64() ==
        b.pc - origin
      })
    )
  if paged {
    c.lit(0UL)
    c.set(BASE)
    c.lit(0UL)
    c.set(SIZE)
  }
  // The graph consumes its own inputs. All register, memory and
  // physical x87 outputs are ready before the first commitment.
  let local_body = if call_state != 0 &&
    !frame_cells &&
    !defer_tags &&
    (call_state == 2 || loop_edges is Some([])) &&
    leaf is Some(plan) &&
    plan.prefix is Some(_) {
    Some((plan, float_functions == 2, (call_state & 2) != 0))
  } else {
    None
  }
  if call_state == 2 && local_body is Some((plan, true, _)) {
    let lengths = plan.completion_lengths(blocks)
    if lengths.length() <= 20 && lengths.all(n => n > 0 && n <= 65535) {
      c.arm_steps = lengths
    }
  } else if independent && count_passes && leaf is Some(plan) {
    // Fixed length per return, including short-circuit exits. Use
    // the existing diagnostic counters without a caller prefix.
    c.arm_steps = plan.counts
  }
  let preface = if split_repair &&
    pe32 &&
    versioned &&
    shared &&
    !batch &&
    !across &&
    parameters == 0 &&
    series is None &&
    @optimize.repair_leaf(blocks[0]) is Some((plan, mask)) {
    // This projection applies only to the speculative return. On
    // failure dispatch the unmodified repair at the original PC.
    c.raw(b"\x02\x40")
    c.guard_segments(mask, fallback=true)
    c.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
    c.typed = Some(TypedLocals::new(reals=true))
    c.float_leaf(plan, blocks[0].pc, false, None)
    c.typed = None
    c.sparse = None
    c.op(0x0b)
    c.bytes.length()
  } else if leaf is Some(plan) && local_body is None {
    c.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
    c.float_leaf(
      plan,
      blocks[0].pc,
      float_functions == 2,
      rejoin,
      check_epoch=open_call is Some(_),
    )
    c.sparse = None
    c.bytes.length()
  } else {
    0
  }
  let dirty = c.plan_slots(
    blocks,
    baseline32=pe32 && !optimize,
    profile=weights,
    sparse=!traced &&
      short_access &&
      outline &&
      !mapped &&
      series is None &&
      entry_layout &&
      blocks.length() >= 4,
  )
  // A complete graph can write slots only seen on a cold arm
  // outside the observed blocks. Include all such architectural
  // outputs in the common exit, even on a zero-iteration miss.
  if local_body is Some((plan, _, _)) {
    for out in plan.outputs {
      match out.target {
        Register(r) => dirty[r] = 1
        Image(cell) => {
          dirty[@ir.ST + 2 * cell] = 1
          dirty[@ir.ST + 2 * cell + 1] = 1
        }
        Word(_, _) => ()
      }
    }
  }
  if compact_moves && pe32 {
    if traced {
      c.stack_fields = stack_layout(blocks)
      // A nonzero bias would anchor the layout to the wrong ESP.
      if rejoin is Some(pc) &&
        c.stack_fields is Some((offsets, _, _)) &&
        offsets.get(pc) != Some(0) {
        c.stack_fields = None
      }
    }
    if c.stack_fields is None {
      c.bind_fields(blocks, dirty)
    }
  }
  // Several checked blocks can share one short-slice exit. Keep it
  // outside both dispatch loops, next to the common register save.
  let checked = if short_access && blocks.length() > 1 {
    c.raw(b"\x02\x40\x02\x40")
    Some(
      FixedArray::makei(blocks.length(), i => {
        optimize || blocks[i].steps.length() > 1
      }),
    )
  } else {
    None
  }
  c.raw(b"\x02\x40\x03\x40")
  let prepaid = call_group is Some(selected) && selected.prepaid()
  c.commit_exit = prepaid && call_group is Some({ current: -1, .. })
  let entry_budget = match call_group {
    Some(g) if g.current < 0 => g.extra_guards
    _ => None
  }
  // Every public probe and linked edge checks a nonzero budget.
  // Only omit the entry test on bodies with no local re-entry.
  if !prepaid &&
    !(call_group is Some({ mode, .. }) &&
    mode >= 12 &&
    blocks is [single] &&
    fixed_call_piece(single, false)) {
    c.yield_if_spent(1)
  }
  if span is Some((base, extent)) {
    c.record_page(base, extent, looping)
  }
  if measure is Some(mark) {
    mark(3, 0)
  }
  let plans = if early is Some(_) {
    early
  } else if optimize && paged && deopt {
    Some(plan_parts())
  } else {
    None
  }
  let region = if short_access &&
    loop_edges is Some(edges) &&
    plans is Some(flow) &&
    series is None {
    @optimize.optimize_region(
      blocks,
      flow.map(p => p.parts),
      edges,
      // A fast trip can read all incoming flags at either root.
      // Demand those values in SSA, just like a guard at the label.
      Array::makei(flow.length(), i => {
        let slots = flow[i].guards.map(g => g.slot)
        if local_body is Some(_) && blocks[i].root {
          for f in @ir.CF..<(@ir.OF + 1) {
            slots.push(f)
          }
        }
        slots
      }),
      scan_range=shared &&
        versioned &&
        outline &&
        !batch &&
        !mapped &&
        parameters == 0,
      fold_region~,
      frame_cells=frame_cells && parameters == 0,
      defer_tags=defer_tags && parameters == 0,
      x87~,
      field_sites=if c.low_index() && c.stack_fields is Some(_) && !batch {
        paired_fields(blocks)
      } else {
        None
      },
      stack_slot=if c.stack_fields is Some(_) && c.low_index() {
        Some((s, id, width) => c.stack_word_offset(s, id, size=width))
      } else {
        None
      },
    )
  } else {
    None
  }
  // Only this combined sender has a closed set of incoming labels.
  // The independent shared leaf can be re-entered by an arbitrary PC.
  let activation = if expanding &&
    c.leased &&
    !mapped &&
    relocate is Some(_) &&
    short_access &&
    versioned &&
    shared &&
    call_group is Some(group) &&
    group.requested >= 21 &&
    group.expanded is Some(site) {
    inline_frame(blocks, site.sender, relocate is Some((_, true)))
  } else {
    None
  }
  let narrow : @optimize.BodyValues? = if expanding &&
    call_group is Some(group) &&
    group.requested >= 20 {
    Some({
      widths: Map([]),
      locate: activation.map(f => (s, a, size) => f.offset(s, a, size)),
      reduce: group.requested >= 22,
      schedule: None,
      stack: None,
    })
  } else {
    None
  }
  let private_flags = if short_access &&
    call_group is Some(group) &&
    group.requested >= 15 &&
    plans is Some(flow) &&
    loop_edges is None &&
    series is None {
    @optimize.body_flags(
      blocks,
      flow.map(p => p.parts),
      flow.map(p => p.guards.map(g => g.slot)),
      values=narrow,
    )
  } else {
    None
  }
  // Avoid a range probe unless it also removes a load.
  let activation = if narrow is Some({ stack: Some(_), .. }) {
    activation
  } else {
    None
  }
  let stack_plan = match region {
    Some(plan) => plan.stack
    None =>
      match narrow {
        Some(plan) => plan.stack
        None => None
      }
  }
  let flag_inputs = if pe32 &&
    short_access &&
    !optimize &&
    !traced &&
    outline &&
    !mapped &&
    parameters == 0 &&
    series is None &&
    call_group is None &&
    blocks.length() >= 2 &&
    region is None &&
    !c.in_frame(@ir.PF) {
    @optimize.input_flags32(blocks)
  } else {
    None
  }
  let lazy_inputs = flag_inputs is Some(_)
  if lazy_inputs ||
    private_flags is Some(_) ||
    (
      region is Some(plan) &&
      (
        plan.flags.any(parts => parts.any(v => v is Some(_))) ||
        plan.spans.any(v => v is Some({ flags: Some(_), .. }))
      )
    ) {
    c.recipes = Some([])
  }
  let reduced = if region is Some(plan) {
    plan.schedule
  } else if narrow is Some(body) {
    body.schedule
  } else {
    None
  }
  let plans = if plans is Some(flow) && reduced is Some(schedule) {
    if expanding && c.typed is Some(temps) {
      temps.reduced = Some(
        (schedule.reused, schedule.eliminated, schedule.branches),
      )
    }
    if measure is Some(mark) {
      mark(108, schedule.reused)
      mark(109, schedule.eliminated)
      mark(110, schedule.branches)
    }
    Some(
      Array::makei(flow.length(), i => { ..flow[i], parts: schedule.parts[i], }),
    )
  } else {
    plans
  }
  let bulk_moves : Map[Int32, (Int32, Int32)] = Map([])
  if pe32 &&
    paged &&
    (short_access || split_repair) &&
    !traced &&
    !mapped &&
    (versioned || !shared) &&
    parameters == 0 &&
    series is None &&
    call_group is None &&
    loop_edges is None &&
    image is Some(snapshot) {
    for i, b in blocks {
      if !(plans is Some(flow) && !flow[i].guards.is_empty()) &&
        repeat_move32(snapshot, b) is Some(pair) {
        bulk_moves[i] = pair
        c.leased = true
      }
    }
  }
  let field_copies = region_values(region)
  // Select before numbering the optional per-block observation globals.
  let arrays : Map[Int32, @optimize.ArrayWalk] = Map([])
  // A paged Tier 2 job can discover several labels before it has
  // weights. A certified loop supplies its own lease in that case.
  if eligible && (optimize || (short_access && (batch || c.leased))) {
    for index, block in blocks {
      if block.successors.contains(block.pc) &&
        !(plans is Some(flow) && !flow[index].guards.is_empty()) &&
        (match closed_walks.get(index) {
          Some(plan) => Some(plan)
          None => @optimize.array_walk(block.steps, partial=optimize)
        })
        is Some(plan) {
        arrays[index] = plan
        c.leased = true
      }
    }
  }
  // The speculative trip has the same entry arguments and link as
  // the original block. Compile its precise arm for all guard failures.
  let bodies : Map[Int32, @optimize.LoopBody] = Map([])
  if try_bodies {
    for index, block in blocks {
      if block.successors.contains(block.pc) &&
        !(plans is Some(flow) && !flow[index].guards.is_empty()) &&
        (match closed_bodies.get(index) {
          Some(body) => Some(body)
          None => @optimize.loop_body(block, fields~, carry~)
        })
        is Some(body) {
        bodies[index] = body
        c.leased = true
      }
    }
  }

  // Whole PE32 blocks may have fewer labels than a compact baseline.
  // Reserve lease imports only after proving a complete trip. Separate
  // the multi-base one-shot blocks from the repeating bodies.
  // Select partial copies here as well. Even a small module with
  // no other candidate needs the lease imports before numbering globals.
  let sections = Map([])
  let private_order : Map[Int32, Bool] = Map([])
  let mut private_spans = 0
  let mut private_checks_saved = 0
  let private_segments = Map([])
  let invariant_records = if pe32 &&
    !optimize &&
    !traced &&
    !mapped &&
    ((outline && short_access) || split_repair) &&
    (versioned || !shared) &&
    parameters == 0 &&
    series is None {
    let result = Map([])
    for i, b in blocks {
      if arrays.contains(i) {
        continue
      }
      let repeats = b.successors.contains(b.pc)
      // The same lease covers synchronous and shared code. Avoid
      // projecting segments for a repair outside the one-shot limits.
      if split_repair &&
        !repeats &&
        (
          b.steps.length() < 4 ||
          b.steps.length() > 20 ||
          b.steps.any(s => s.x87 is Some(_) || s.event is Some(_) || s.barrier)
        ) {
        continue
      }
      if !split_repair &&
        repeats &&
        @optimize.invariant_record32(b.steps) is Some(group) {
        result[i] = group
        c.leased = true
        continue
      }
      // A repair and a three-instruction scan can retain segmented
      // operands. Project them only on the guarded private arm, keeping
      // the original steps available on a miss.
      let (b, mask) = if split_repair || (repeats && b.steps.length() == 3) {
        @optimize.flat_block(b, true)
      } else {
        (b, 0)
      }
      if @optimize.private_body32(b) is Some((plan, saved, ordered)) {
        private_order[i] = ordered
        if !repeats {
          private_spans += 1
          private_checks_saved += saved
        }
        bodies[i] = plan
        if mask != 0 {
          private_segments[i] = mask
        }
        c.leased = true
      } else if !repeats &&
        !split_repair &&
        plans is None &&
        call_group is None &&
        @optimize.private_section32(b) is Some(section) {
        sections[i] = section
        c.leased = true
      }
    }
    Some(result)
  } else {
    None
  }
  let order = match loop_edges {
    Some(edges) => forward_loop(blocks, edges.length())
    None => None
  }
  let (labels, direct, inputs, indexed) = if loop_edges is Some(edges) {
    let cursor = match region {
      Some(plan) => plan.cursor
      None => None
    }
    if cursor is Some(_) {
      c.leased = true
    }
    c.loop_entry(blocks, edges, order, cursor, rejoin, local_body)
  } else {
    c.dispatch(
      blocks,
      plans,
      series,
      measure,
      indexed~,
      track_inputs=batch && outline && !mapped && blocks.length() > 1,
    )
  }
  // Independent baseline roots often include both a direct callee
  // and its continuation before a return edge has been profiled.
  // Keep existing observed destinations ahead of any static prediction.
  let predict = !optimize &&
    pe32 &&
    inputs is None &&
    series is None &&
    !mapped &&
    short_access &&
    blocks.length() >= 3 &&
    blocks.any(b => {
      b.successors.is_empty() && @cfg.returns(b.steps[b.steps.length() - 1])
    })
  let returns = if !traced && !expanding && (optimize || predict) {
    Some(@cfg.return_sites(blocks, labels))
  } else {
    None
  }
  if measure is Some(mark) {
    mark(4, 0)
    describe(blocks, plans, mark)
    mark(5, 0)
  }
  let mut hoisted = 0
  let mut x87_groups = 0
  let mut x87_steps = 0
  let mut single_groups = 0
  let mut wide_groups = 0
  let mut wide_steps = 0
  let mut single_steps = 0
  let mut single_reads = 0
  let mut pointer_loops = 0
  let mut mixed_blocks = 0
  let mut mixed_stack = 0
  let mut profiled_read_groups = 0
  let mut profiled_write_groups = 0
  let mut profiled_sections = 0
  let mut profiled_checks_saved = 0
  let mut private_records = private_spans
  let mixed_skips = if measure is Some(_) {
    Some(FixedArray::make(10, 0))
  } else {
    None
  }
  let mut forwarded_loads = 0
  let mut reused_loads = 0
  let path_epoch = if across { Some(epoch_address) } else { None }
  let paths = if !traced &&
    short_access &&
    outline &&
    !batch &&
    (!across || optimize) &&
    series is None &&
    blocks.length() >= 2 &&
    (optimize || weights is Some(_)) {
    Some(FixedArray::make(blocks.length(), false))
  } else {
    None
  }
  let mut path_count = 0
  let mut path_blocks = 0
  let mut path_guards = 0
  let mut path_loops = 0
  let mut inductions = 0
  let mut affine = 0
  let mut linear_tests = 0
  let mut unrolled = 0
  let mut copies = 0
  let mut omitted = 0
  let mut non_counted = 0
  let mut short_loops = 0
  let mut large_loops = 0
  let mut effect_loops = 0
  let mut changed_counters = 0
  let mut restricted_loops = 0
  let mut array_loops = 0
  let mut aligned_arrays = 0
  let mut sampled_arrays = 0
  let mut skipped_arrays = 0
  let mut vector_reductions = 0
  let mut loop_packs = 0
  let mut later_pc = 0
  let mut later_flags = 0
  let mut record_paths = 0
  let mut record_blocks = 0
  let mut record_calls = 0
  let mut dead_stores = 0
  let mut record_loops = 0
  let summary = if !optimize &&
    advice is Some(_) &&
    short_access &&
    (!across || region_order is Some(_)) &&
    relocate is Some(_) &&
    blocks.length() <= 128 {
    Some([])
  } else {
    None
  }
  let mut vote_local = -1
  let mut advised_blocks = 0
  let mut avoided_mixed = 0
  let mut avoided_arrays = 0
  let mut failed_guards = 0
  let mut avoided_paths = 0
  // Integer loops need neither a recovery mask nor ST inputs.
  // Split repair changes the memory contract, not the per-block x87
  // stack. Retain the exact same grouping and range proofs while
  // leaving each fallback operand on the two-page path.
  let baseline_float = pe32 &&
    !optimize &&
    !traced &&
    (short_access || split_repair) &&
    call_group is None &&
    parameters == 0 &&
    !mapped &&
    series is None
  // A synchronous CPU and a read-only shared loop need no
  // stripe batch. Their relative x87 layout has the same proof.
  let float_cycles = baseline_float &&
    ((batch && shared) || (short_access && invariant_records is Some(_))) &&
    blocks.any(b => b.successors.contains(b.pc) && has_x87(b, 2))
  let pe32_float = float_cycles ||
    (
      baseline_float &&
      !batch &&
      blocks.any(b => {
        b.steps.length() >= 4 && b.steps.any(s => s.x87 is Some(_))
      })
    )
  // Share the baseline fragments between the layout proof and lowering.
  // The persistent memo is not present for every compilation.
  let float_parts : Map[Int32, Array[@optimize.Fragment]]? = if pe32_float &&
    plans is None {
    Some(Map([]))
  } else {
    None
  }
  let baseline_frame = if region is None && float_parts is Some(cached) {
    @optimize.baseline_frame32(
      blocks,
      i => {
        let body = if reuse is Some((memo, facts)) {
          memo.baseline(facts[i], group_reads~, group_stores~)
        } else {
          @optimize.baseline(blocks[i].steps, group_reads~, group_stores~)
        }
        cached[i] = body
        body
      },
      x87,
      cycles=float_cycles,
    )
  } else {
    None
  }
  let cells = match region {
    Some(plan) => plan.cells
    None => baseline_frame.map(frame => frame.sites)
  }
  let caller_cells = baseline_frame is Some({ caller: true, .. })
  let accumulators = match baseline_frame {
    Some(frame) => frame.accumulators
    None => 0
  }
  let guard_once = baseline_frame is Some({ single_guard: true, .. }) &&
    !@ir.x87_observation()
  let baseline_x87 = pe32_float &&
    (cells is Some(_) || (!batch && blocks.any(b => has_x87(b, 12))))
  let prove_single = optimize || baseline_x87
  let check_counts = if prove_single && measure is Some(_) {
    Some(FixedArray::make(5, 0))
  } else {
    None
  }

  if cells is Some(_) {
    if baseline_x87 && c.sparse is Some(sparse) {
      // Pending images and their tags are private until recovery.
      for slot in @ir.ST..<(@ir.ST + 16) {
        sparse[slot] = FRAME_WRITE_LIMIT + 1
      }
    }
    c.cells = Some({
      height: 0,
      inputs: 0,
      written: 0UL,
      accumulators,
      guard_once,
      defer_tags: (!caller_cells || accumulators != 0) &&
      (baseline_x87 || defer_tags),
      wide: baseline_frame is Some({ wide: true, .. }),
      shifted: false,
    })
  }
  // Every committed trip stays in this page. For an observed body
  // require one real transfer row per block in emission order.
  let private_cfg = invariant_records is Some(_) &&
    !across &&
    region_order is None &&
    !split_repair &&
    order is None &&
    call_group is None &&
    (
      summary is None ||
      (
        relocate is Some((base, _)) &&
        blocks.all(b => b.steps.length() < 256 && b.pc - base < 4096UL)
      )
    )
  let branches = if private_cfg {
    let trips = @optimize.private_branches32(blocks, labels, summary is Some(_))
    // Keep the existing span and streaming paths when they apply.
    if invariant_records is Some(records) {
      for i, b in blocks {
        if b.successors.contains(b.pc) &&
          !bodies.contains(i) &&
          !bulk_moves.contains(i) &&
          !arrays.contains(i) &&
          !records.contains(i) &&
          @optimize.indexed_trip32(blocks, labels, i, summary is Some(_))
          is Some(trip) {
          trips[i] = trip
        }
      }
    }
    // Only the public baseline owns this relative stack layout.
    // A diagnostic build must observe each individual operation.
    if float_cycles &&
      cells is Some(_) &&
      !caller_cells &&
      !@ir.x87_observation() {
      for i, b in blocks {
        if b.successors.contains(b.pc) &&
          has_x87(b, 12) &&
          @optimize.float_trip32(b, i, summary is Some(_), x87) is Some(trip) {
          trips[i] = trip
        }
      }
    }
    if !trips.is_empty() {
      c.leased = true
    }
    trips
  } else {
    Map([])
  }
  // Both the caller and every callee must be ordinary entries in
  // this page. Never skip a pending stack capture, stripe or rejoin.
  let direct_calls = if private_cfg &&
    !batch &&
    stack_plan is None &&
    relocate is Some((base, false)) &&
    blocks.all(b => b.pc - base < 4096UL) {
    let calls = @optimize.private_calls32(blocks, labels)
    if !calls.is_empty() {
      c.leased = true
    }
    calls
  } else {
    Map([])
  }
  // A RET may insert an address word before the next branch counter.
  // Plan the exact layout once. Use the same offsets for an accelerated
  // trip and for the scalar transfer that follows it.
  let trip_rows = if (!branches.is_empty() || !direct_calls.is_empty()) &&
    summary is Some(_) &&
    record_returns {
    let rows = FixedArray::make(blocks.length() + 1, 0)
    for i, b in blocks {
      let target = !b.successors.contains(b.pc) &&
        rows[i] + blocks.length() - i < 128 &&
        @cfg.returns(b.steps[b.steps.length() - 1])
      rows[i + 1] = rows[i] + 1 + target.to_int()
    }
    Some(rows)
  } else {
    None
  }
  let float_states = if traced &&
    blocks.any(b => b.steps.any(s => s.x87 is Some(_))) {
    Some(
      (
        float_predecessors(blocks, labels),
        FixedArray::make(blocks.length(), unknown_float),
      ),
    )
  } else {
    None
  }
  let mut measured_loops = 0
  let mut observed_trips = 0
  let mut sustained_loops = 0
  let (count, destinations) = match order {
    Some(o) => (o.sources.length(), o.labels)
    None => (blocks.length(), labels)
  }
  let suffix = if order is None &&
    leaf is None &&
    relocate is Some((_, false)) &&
    loop_edges is Some(route) {
    caller_suffix(blocks, route, labels)
  } else {
    0
  }
  for pos in 0..<count {
    let index = match order {
      Some(o) => o.sources[pos]
      None => pos
    }
    let block = blocks[index]
    if baseline_x87 {
      // A public Tier 1 entry may have an unrelated caller. The local
      // mask, initially zero, tells incoming words from raw pairs on an
      // internal transfer. Only facts proved in this block may be used.
      c.float_facts = Some(unknown_float)
    } else if float_states is Some((parents, states)) {
      let src = parents[index]
      c.float_facts = Some(
        if src < 0 || rejoin == Some(block.pc) {
          unknown_float
        } else {
          states[src]
        },
      )
    }
    c.pinned = false
    let hint = if optimize { matching_advice(block, advice) } else { 0 }
    let failed = hint < 0
    let skip_integer = failed || (hint & (15 << 20)) != 0
    let skip_record = failed || (hint != 0 && (hint & (1 << 28)) == 0)
    let skip_array = failed || (hint & (1 << 30)) != 0
    let mut mixed_result = 0
    let mut array_refused = false
    if hint != 0 {
      advised_blocks += 1
      failed_guards += failed.to_int()
    }
    c.op(0x0b)
    if flag_inputs is Some(incoming) && incoming.load[index] {
      c.open_flags32()
    }
    if direct_calls.get(index) is Some(chain) {
      c.call_chain32(
        chain,
        blocks,
        count - pos + 1,
        summary is Some(_),
        trip_rows,
      )
    }
    if branches.get(index) is Some(trip) {
      c.batch = batch
      c.branch_trip(trip, trip_rows)
    }
    if stack_plan is Some(words) {
      for (reg, capture) in words.save[index] {
        c.value(reg)
        c.set(STACK_COPY + capture)
      }
    }
    // A self edge can stay in its own Wasm loop, bypassing the region
    // dispatch table. Other entries still have their usual labels.
    let (cycle, writes) = match reuse {
      Some((_, facts)) => (facts[index].cycle, facts[index].stores)
      None => (block.successors.contains(block.pc), batch && has_store(block))
    }
    if cycle && summary is Some(_) {
      c.get(FUEL)
      c.set(ROUTE_FUEL)
    }
    let trips = if cycle &&
      weights is Some(profile) &&
      profile.get(block.pc) is Some(w) {
      @cfg.observed_trips(block, w)
    } else {
      0
    }
    if trips != 0 {
      measured_loops += 1
      observed_trips += trips
      sustained_loops += (trips >= 8).to_int()
    }
    // Independent entries can share this function with a hot loop.
    // Keep their memory helpers compact and batch only their own stores.
    let separate = inputs is Some(incoming) && incoming[index] == 0
    c.batch = batch && (!separate || (cycle && writes))
    if separate {
      // Start in the general bank. Never inherit a register-specific
      // choice from the last operand of an unrelated block.
      c.bank = 0
    }
    // A two-block loop can also reuse a translation. In particular
    // the next string comparison can reuse the preceding cursor load.
    // Outside such loops a synchronous transfer can also check the
    // private index for the pointer load that precedes its probes.
    c.outline = compact_moves ||
      (
        outline &&
        short_access &&
        (versioned || sections.contains(index)) &&
        !cycle &&
        (separate || banks is None) &&
        !block.successors.any(pc => {
          labels.get(pc) is Some(partner) &&
          blocks[partner].successors.contains(block.pc)
        })
      )
    // Multi-fragment private and batched loops can use an additional
    // body with its own saved pointer slots. Leave that namespace free.
    let walk = if cycle &&
      short_access &&
      versioned &&
      shared &&
      !batch &&
      series is None {
      @optimize.pointer_cycle(block.steps)
    } else {
      None
    }
    // A failed speculative read can re-enter the ordinary body after
    // several trips. Reserve its scratch locals independently of LICM.
    let stream = if cycle &&
      walk is None &&
      short_access &&
      shared &&
      versioned &&
      !mapped &&
      parameters == 0 &&
      series is None &&
      trips >= (if optimize { 8 } else { 16 }) &&
      !(plans is Some(flow) && !flow[index].guards.is_empty()) &&
      block.steps.any(s => s.nodes.any(n => n is Check(_, _, _, _))) {
      if skip_array {
        avoided_arrays += 1
        None
      } else {
        match @optimize.array_loop(block.steps) {
          Ok(plan) => Some(plan)
          Err(_) => {
            array_refused = true
            skipped_arrays += 1
            None
          }
        }
      }
    } else {
      None
    }
    let body = bodies.get(index)
    let ordered = private_order.get(index)
    let motion = if cycle &&
      body is None &&
      !bulk_moves.contains(index) &&
      !arrays.contains(index) &&
      walk is None &&
      stream is None &&
      plans is Some(flow) &&
      (!short_access || flow[index].parts.length() == 1 || (shared && !c.batch)) {
      @optimize.loop_invariants(flow[index].parts, compact=short_access)
    } else {
      None
    }
    let mut reduction = None
    if cycle &&
      !batch &&
      parameters == 0 &&
      series is None &&
      image is Some(snapshot) {
      let counted = @optimize.countdown(snapshot, block)
      if counted is Some(countdown) &&
        countdown.induction(snapshot) is Some(plan) {
        c.induction(plan, block.steps.length())
        inductions += 1
      } else if optimize &&
        (trips == 0 || (counted is None && trips >= 8)) &&
        !(plans is Some(flow) && !flow[index].guards.is_empty()) &&
        @optimize.affine_loop(snapshot, block) is Some(plan) {
        c.affine(plan, blocks.length() - index + 1)
        affine += plan.folded.to_int()
        linear_tests += (!plan.folded).to_int()
      } else if counted is Some(countdown) {
        if optimize && stream is Some(plan) && trips >= 16 {
          reduction = countdown.reduction(snapshot, plan)
        } else if optimize {
          if plans is Some(flow) && !flow[index].guards.is_empty() {
            restricted_loops += 1
          } else if trips < 8 {
            short_loops += 1
          } else {
            match countdown.unroll(trips) {
              Ok(plan) => {
                c.unroll(countdown, plan)
                unrolled += 1
                copies += plan.factor
                omitted += plan.removed
              }
              Err(Size) => large_loops += 1
              Err(Effect) => effect_loops += 1
              Err(Counter) => changed_counters += 1
            }
          }
        }
      } else {
        non_counted += 1
      }
    } else if cycle && optimize {
      restricted_loops += 1
    }
    // All incoming edges pass through the preheader. Only a direct
    // branch to the current block can skip these initializations.
    if motion is Some(pre) {
      for i, node in pre.initial {
        if !(node is (Literal(_) | CodeAddress(_))) {
          hoisted += 1
        }
        c.node(node, 0, pre.base + i)
        c.set(c.slot(pre.base + i))
      }
    }
    let array = if cycle && motion is None && walk is None && stream is None {
      arrays.get(index)
    } else {
      None
    }
    if array is Some(plan) {
      c.start_array_walk(plan, block.steps.length())
    }
    if cycle {
      c.raw(b"\x03\x40")
    }
    let depth = count - pos + 1 + cycle.to_int()

    // Automatic PE32 paths have exactly one public entry. Compile
    // the call cycle from the original blocks, never from facts
    // valid only at an independently entered interior label.
    if pos == 0 &&
      !cycle &&
      optimize &&
      short_access &&
      shared &&
      versioned &&
      !batch &&
      c.low_index() &&
      c.epoch_global &&
      across &&
      series is None &&
      leaf is None &&
      parameters == 0 &&
      call_group is None &&
      order is None &&
      pass_budget == 3 &&
      path_pages is Some(pages) &&
      loop_edges is Some(edges) &&
      edges.length() == count &&
      plans is Some(flow) &&
      flow[0].guards.is_empty() &&
      @optimize.return_cycle32(blocks, edges, suffix, pages, segments)
      is Some(words) {
      // The verified continuation can define registers outside
      // the original prefix, even on its last indirect transfer.
      for (slot, _) in words.step.writes {
        dirty[slot] = 1
      }
      c.return_cycle32(words, edges[count - 1], depth, epoch_address)
    }
    let mut branch = None
    let mut vote = None
    // At an interior self edge the regular cycle emitter supplies
    // the backedge, local budget guard and loop-invariant motion.
    let independent_return = leaf is Some({ prefix: None, .. }) &&
      loop_edges is Some(route) &&
      route.last() is Some({ transfer: Exit, .. })
    let primary = if !cycle &&
      loop_edges is Some(edges) &&
      index < edges.length() &&
      // An open path with alternate arms can rejoin any interior
      // block after spending more fuel than the sampled path. Use
      // ordinary guarded links on both sides of every such join.
      !(edges.length() < blocks.length() &&
      edges.last() is Some({ transfer: Exit, .. })) {
      if independent_return {
        // The independent function may miss a cold page on a short
        // return. Its ordinary path must be able to reach that RET
        // without precharging the caller or a longer sampled arm.
        c.block_budget(block.steps.length(), depth, checked is Some(_))
      } else {
        c.loop_budget(edges, blocks, index, depth, suffix)
      }
      true
    } else {
      false
    }
    if !cycle &&
      skip_integer &&
      path_count < 4 &&
      paths is Some(_) &&
      !(plans is Some(flow) && !flow[index].guards.is_empty()) {
      avoided_paths += 1
    }
    if !cycle &&
      !skip_integer &&
      path_count < 4 &&
      paths is Some(covered) &&
      !(plans is Some(flow) && !flow[index].guards.is_empty()) &&
      @trace.integer_path(
        blocks, labels, index, covered, preferred, weights, optimize,
      )
      is Some(path) {
      path_count += 1
      path_blocks += path.blocks
      path_guards += path.guards.length()
      path_loops += path.repeats.to_int()
      c.integer_path(path, depth, path_epoch)
    } else if optimize &&
      !traced &&
      !expanding &&
      !cycle &&
      !skip_record &&
      short_access &&
      outline &&
      series is None &&
      !mapped &&
      blocks.length() > 1 &&
      shared &&
      versioned &&
      parameters == 0 &&
      record_paths < 4 &&
      !(plans is Some(flow) && !flow[index].guards.is_empty()) &&
      @trace.record_path(blocks, labels, index, weights) is Some(path) &&
      (!batch || path.plan.repeats) {
      record_paths += 1
      record_blocks += path.blocks
      record_calls += path.calls
      dead_stores += path.plan.removed
      record_loops += path.plan.repeats.to_int()
      forwarded_loads += path.plan.forwarded
      reused_loads += path.plan.reused
      c.mixed(path.plan, path.count, None, path_depth=Some((depth, path_epoch)))
    }
    // A repair retains two-page memory operations. Still form x87
    // expressions behind the ordinary block budget check. Leave the
    // scalar budgeting of every unrelated block intact.
    let repair_fp = split_repair &&
      block.steps.length() > 1 &&
      block.steps.any(step => step.x87 is Some(_))
    let mut terminal = block.steps[block.steps.length() - 1]
    let link_depth = depth
    if body is Some(program) {
      let vectors = if !pe32 && (loop_bodies & 64) != 0 {
        program.vectors(VECTOR_TEMPS)
      } else {
        None
      }
      let (lifted, packs) = c.loop_body(
        program,
        if pe32 {
          0
        } else {
          loop_bodies
        },
        block.pc,
        vectors,
        private32=pe32,
        ordered=ordered.unwrap_or(false),
        segments=private_segments.get(index).unwrap_or(0),
      )
      hoisted += lifted
      loop_packs += packs
      forwarded_loads += program.forwarded
      reused_loads += program.reused
      dead_stores += program.eliminated
    }
    let depth = link_depth + (body is Some(_)).to_int()
    if cycle &&
      bulk_moves.get(index) is Some((width, read)) &&
      body is None &&
      array is None &&
      motion is None {
      // A linked predecessor can defer exhaustion only to a checked
      // block. Other one-step entries already have positive fuel.
      if checked is Some(guards) && guards[index] {
        c.block_budget(1, depth, true)
      }
      c.repeat_move32(terminal, width, read, depth)
    } else if array is Some(plan) {
      array_loops += 1
      c.block_budget(block.steps.length(), depth, checked is Some(_))
      c.renew_array_walk(plan, block.steps.length())
      c.array_trip(plan, depth)
    } else if optimize && !short_access {
      let parts = if plans is Some(flow) {
        flow[index].parts
      } else {
        @optimize.optimize(block.steps, split_stores=paged, private_memory~)
      }
      let compare = if paged && image is Some(snapshot) {
        @optimize.compare_loop(snapshot, blocks, labels, block, parts)
      } else {
        None
      }
      let mut processed = 0
      for k, fragment in parts {
        if k < processed {
          continue
        }
        if motion is Some(pre) {
          c.aliases = Some(pre.remap[k])
        }
        terminal = fragment.step
        let single = Some(fragment.single_page)
        let count = fragment.end - fragment.start
        if fragment.start > 0 {
          c.yield_if_spent(depth)
        }
        // An unprofiled optimized page keeps fragment-level budgeting
        // and its full memory adapter. The x87 stack proof uses only
        // the decoded steps, so it does not depend on observing a path.
        // Pay for the expression exactly where its first step would run.
        if paged &&
          deopt &&
          parameters == 0 &&
          series is None &&
          motion is None &&
          compare is None &&
          block.steps[fragment.start].x87 is Some(_) &&
          @optimize.single_x87(
            block.steps,
            parts,
            k,
            x87~,
            comparison_tail=true,
          )
          is Some((until, plan)) {
          c.get(FUEL)
          c.lit((until - k).to_uint64())
          c.op(0x54)
          c.raw(b"\x04\x40")
          c.lit(24UL)
          c.set(STOP)
          c.with_index(0x0c, depth + 1)
          c.op(0x0b)
          ignore(
            c.fp_expression(
              plan,
              depth,
              block.steps,
              fragment.start,
              None,
              false,
              checks=single_checks(plan, optimize, check_counts),
            ),
          )
          terminal = parts[until - 1].step
          x87_groups += 1
          x87_steps += until - k
          single_groups += 1
          single_steps += until - k
          processed = until
          continue
        }
        if count == 1 {
          c.step(fragment.step, depth, 1, single~)
        } else {
          // A short final slice can end at any intermediate PC.
          c.get(FUEL)
          c.lit(count.to_uint64())
          c.raw(b"\x5a\x04\x40")
          let scan = if cycle && paged && count == block.steps.length() {
            @optimize.scan(fragment.step)
          } else {
            None
          }
          c.step(fragment.step, depth + 1, count, scan~, single~)
          c.op(0x05)
          if deopt {
            // At an intermediate budget the committed PC still names
            // the first instruction. Avoid embedding a second, scalar
            // copy of every fused fragment in the packaged module.
            c.lit(24UL)
            c.set(STOP)
          } else {
            for i = fragment.start; i < fragment.end - 1; i = i + 1 {
              if i != fragment.start {
                c.yield_if_spent(depth + 1)
              }
              c.step(block.steps[i], depth + 1, 1)
            }
          }
          c.with_index(0x0c, depth + 1)
          c.op(0x0b)
        }
        if compare is Some(plan) {
          if fragment.start == 0 && plan.range is Indexed(_, _, left) {
            c.value(left)
            c.set(REMAINDER)
          } else {
            c.compare_tail(plan)
          }
        }
      }
      c.aliases = None
    } else if repair_fp ||
      (deopt && (block.steps.length() > 1 || plans is Some(_))) {
      // A short quantum resumes at this block's committed PC. Direct
      // branches and loop backedges must pass through the same guard.
      if !primary && !prepaid {
        c.block_budget(block.steps.length(), depth, checked is Some(_))
      } else if prepaid &&
        call_group is Some({ current: -1, extra_guards: Some(guards), .. }) &&
        guards.get(block.pc) is Some(needed) {
        c.block_budget(needed, depth, checked is Some(_))
      }
      if activation is Some(f) && index == f.sender {
        c.open_inline_frame(f)
      }
      let parts = if sections.get(index) is Some(section) {
        section.parts
      } else if plans is Some(flow) {
        flow[index].parts
      } else if float_parts is Some(cached) && cached.get(index) is Some(body) {
        body
      } else if reuse is Some((memo, facts)) {
        memo.baseline(facts[index], group_reads~, group_stores~)
      } else {
        @optimize.baseline(
          block.steps,
          group_fields=cycle,
          group_reads~,
          group_stores~,
        )
      }
      let sites = cells.map(groups => groups[index])
      // A fixed layout requires the exact groups used by the proof.
      // Never replace a planned self edge with a second loop body.
      let fixed_cycle = cycle && sites is Some(groups) && !groups.is_empty()
      let search = if series is None &&
        !fixed_cycle &&
        c.short_access &&
        parts.length() == 1 &&
        image is Some(snapshot) {
        @optimize.search(snapshot, blocks, labels, block)
      } else {
        None
      }
      let compare = if series is None &&
        !fixed_cycle &&
        paged &&
        image is Some(snapshot) {
        if parts.length() == 1 {
          @optimize.terminated_compare(snapshot, blocks, labels, block, parts)
        } else {
          @optimize.compare_loop(snapshot, blocks, labels, block, parts)
        }
      } else {
        None
      }
      if compare is Some({ range: Terminated(cursor, _, _), .. }) {
        c.cached_read(cursor)
      }
      if compare is Some(_) {
        c.outline = false
      }
      let mut processed = 0
      let repeated = if cycle &&
        !fixed_cycle &&
        c.short_access &&
        (!c.shared || c.batch) &&
        parts.length() > 1 &&
        compare is None {
        @optimize.store_cycle(block.steps, parts)
      } else {
        None
      }
      let known = if cycle &&
        !fixed_cycle &&
        c.short_access &&
        (!c.shared || (c.batch && block.steps.any(s => !s.stores.is_empty()))) &&
        parts.length() > 1 &&
        compare is None &&
        repeated is None {
        @optimize.repeating_addresses(parts)
      } else {
        None
      }
      if plans is Some(_) {
        terminal = parts[parts.length() - 1].step
      }
      // A hot acyclic block may share a Tier 2 function with a loop
      // that batches stores. Its successful probe drops inherited stripes
      // before taking its own. Record mappings have their own protocol.
      let retry_mixed = optimize &&
        short_access &&
        outline &&
        versioned &&
        !mapped &&
        parameters == 0
      let combined = if stream is Some(plan) &&
        search is None &&
        compare is None &&
        repeated is None &&
        known is None {
        array_loops += 1
        aligned_arrays += (plan.alignment > 1).to_int()
        sampled_arrays += (plan.rights == 1).to_int()
        Some(plan)
      } else if ((!c.outline || batch) && !retry_mixed) ||
        cycle ||
        !shared ||
        series is Some(_) ||
        compare is Some(_) ||
        search is Some(_) {
        if mixed_skips is Some(skips) {
          skips[0] += 1
        }
        None
      } else if (retry_mixed && hint > 0 && ((hint >> 24) & 15) == 1) ||
        (
          weights is Some(profile) &&
          profile.get(block.pc) is Some(w) &&
          w.visits >= 32 &&
          w.size == block.steps.length()
        ) {
        if failed || ((hint >> 24) & 15) >= 2 {
          avoided_mixed += 1
          None
        } else {
          let (result, cached) = match reuse {
            Some((_, facts)) => facts[index].mixed_plan()
            None => (@optimize.mixed_block(block.steps), false)
          }
          if cached && mixed_skips is Some(skips) {
            skips[9] += 1
          }
          match result {
            Ok(plan) => {
              mixed_result = 1
              Some(plan)
            }
            Err(reason) => {
              mixed_result = rejection_code(reason)
              if mixed_skips is Some(skips) {
                skips[mixed_result] += 1
              }
              None
            }
          }
        }
      } else {
        if mixed_skips is Some(skips) {
          skips[1] += 1
        }
        None
      }
      // No branch profile is needed to prove a straight-line fragment.
      // Use only whole, already budgeted fragments in ordinary PE32
      // baselines. A profiled retry keeps its existing stripe protocol.
      let section = if !cycle &&
        combined is None &&
        compare is None &&
        search is None {
        sections.get(index)
      } else {
        None
      }
      let record = if body is None &&
        section is None &&
        !optimize &&
        !traced &&
        !mapped &&
        c.outline &&
        c.low_index() &&
        !c.batch &&
        series is None &&
        parameters == 0 &&
        combined is None &&
        !(sites is Some(groups) && !groups.is_empty()) &&
        !cycle &&
        motion is None &&
        search is None &&
        compare is None &&
        parts.length() >= 2 &&
        !block.steps.any(s => s.x87 is Some(_)) {
        @optimize.private_record32(block.steps, parts)
      } else if combined is None &&
        !(sites is Some(groups) && !groups.is_empty()) &&
        retry_mixed &&
        !c.batch &&
        !cycle &&
        shared &&
        series is None &&
        compare is None &&
        search is None &&
        hint > 0 &&
        ((hint >> 20) & 15) >= 2 &&
        weights is Some(profile) &&
        profile.get(block.pc) is Some(w) &&
        w.visits >= 32 &&
        w.size == block.steps.length() {
        @optimize.profiled_record(
          block.steps,
          parts,
          single_direction=((hint >> 24) & 15) is (0 | 2),
        )
      } else {
        None
      }
      let private_span = if primary &&
        c.outline &&
        !c.batch &&
        motion is None &&
        combined is None &&
        record is None &&
        search is None &&
        compare is None &&
        region is Some(graph) {
        graph.spans[index]
      } else {
        None
      }
      let private_loop = if cycle &&
        combined is None &&
        motion is None &&
        search is None &&
        compare is None &&
        walk is None &&
        invariant_records is Some(records) {
        records.get(index)
      } else {
        None
      }
      // Skip the entire scalar loop on a hit. In particular the
      // ordinary second trip may depend on its own saved pointers.
      let depth = if private_loop is Some((plan, checks)) {
        c.private_record(plan, block.steps.length(), repeat=true)
        private_records += 1
        private_checks_saved += checks - 1
        dead_stores += plan.removed
        forwarded_loads += plan.forwarded
        reused_loads += plan.reused
        depth + 1
      } else {
        depth
      }
      let depth = if private_span is Some(span) {
        c.stack_span(span, block.steps.length())
        mixed_blocks += 1
        mixed_stack += 1
        profiled_checks_saved += span.checks - 1
        forwarded_loads += span.forwarded
        reused_loads += span.reused
        dead_stores += span.removed
        depth + 1
      } else if combined is Some(plan) {
        c.mixed(plan, block.steps.length(), reduction)
        vector_reductions += (reduction is Some(_)).to_int()
        if plan.stride == 0 {
          mixed_blocks += 1
          mixed_stack += (plan.base == @ir.SP).to_int()
        }
        forwarded_loads += plan.forwarded
        reused_loads += plan.reused
        depth + 1
      } else {
        depth
      }
      // A block in a multi-entry module can use the same stack
      // projection as a closed trace. Do not carry that proof past
      // the next label or expose it to rewritten integer fragments.
      let enclosing_stack = c.stack_fields
      let fp_stack = if activation is None &&
        !traced &&
        c.outline &&
        c.low_index() &&
        !c.batch &&
        !cycle &&
        motion is None &&
        compare is None &&
        record is None &&
        series is None &&
        block.steps.any(s => s.x87 is Some(_)) {
        let stack = stack_layout([block], x87_only=true)
        c.open_stack(stack, true)
        stack
      } else {
        enclosing_stack
      }
      let prefixes = if section is None &&
        pe32 &&
        short_access &&
        !optimize &&
        !traced &&
        outline &&
        !mapped &&
        !cycle &&
        !c.batch &&
        parameters == 0 &&
        series is None &&
        call_group is None &&
        block.steps.length() >= 3 &&
        region is None &&
        block.steps.all(s => s.x87 is None && !(s.writes is [(@ir.FIP, _), ..])) &&
        compare is None &&
        search is None &&
        motion is None &&
        combined is None &&
        record is None &&
        known is None &&
        body is None &&
        repeated is None {
        @optimize.prefixes32(parts)
      } else {
        None
      }
      for i, fragment in parts {
        if i < processed {
          continue
        }
        // A successful probe skips exactly the original fragments. On
        // failure, their usual fault PCs, lock and budget rules apply.
        let depth = if section is Some(group) &&
          i >= group.first &&
          i <= group.last {
          if i == group.first {
            let plan = group.plan
            let _ = c.loop_body(
              plan,
              0,
              fragment.step.pc,
              None,
              private32=true,
              ordered=group.ordered,
            )
            private_records += 1
            private_checks_saved += group.saved
            forwarded_loads += plan.forwarded
            reused_loads += plan.reused
            dead_stores += plan.eliminated
          }
          depth + 1
        } else if record is Some(group) && i >= group.first && i <= group.last {
          if i == group.first {
            let count = parts[group.last].end - fragment.start
            if !optimize {
              c.private_record(group.plan, count)
              private_records += 1
              private_checks_saved += group.checks - 1
              dead_stores += group.plan.removed
            } else {
              if group.first != 0 || group.last + 1 != parts.length() {
                profiled_sections += 1
              } else if group.plan.rights == 1 {
                profiled_read_groups += 1
              } else {
                profiled_write_groups += 1
              }
              profiled_checks_saved += group.checks - 1
              c.mixed(group.plan, count, None)
            }
            forwarded_loads += group.plan.forwarded
            reused_loads += group.plan.reused
          }
          depth + 1
        } else {
          depth
        }
        if record is None && series is None && compare is None {
          if (c.short_access || repair_fp) &&
            paged &&
            parameters == 0 &&
            motion is None &&
            known is None &&
            block.steps[fragment.start].x87 is Some(_) &&
            (match (c.cells, sites) {
              (Some(homes), Some(groups)) =>
                groups
                .get(i)
                .map(site => {
                  homes.height = site.height
                  (site.until, site.plan)
                })
              _ =>
                @optimize.single_x87(
                  block.steps,
                  parts,
                  i,
                  x87~,
                  comparison_tail=traced || c.short_access,
                  grouping=if baseline_x87 { Dense32 } else { Standalone },
                  wide_math=pe32 && !optimize && !traced && c.cells is None,
                )
            })
            is Some((until, plan)) {
            c.stack_fields = fp_stack
            let (saved_reads, removed) = c.fp_expression(
              plan,
              depth,
              block.steps,
              fragment.start,
              field_copies,
              prune_stores,
              checks=single_checks(plan, prove_single, check_counts),
            )
            c.stack_fields = enclosing_stack
            single_reads += saved_reads
            dead_stores += removed
            x87_groups += 1
            x87_steps += until - i
            single_groups += 1
            single_steps += until - i
            if plan.wide_arithmetic {
              wide_groups += 1
              wide_steps += until - i
            }
            processed = until
            continue
          }
        }
        if record is None && series is None && c.short_access && compare is None {
          if paged &&
            motion is None &&
            known is None &&
            block.steps[fragment.start].writes is [(@ir.FIP, _), ..] &&
            @optimize.masked_x87(block.steps, parts, i) is Some((until, fused)) {
            // The block's budget check covers the whole group. An
            // unmasked control word must replay before the first wait.
            c.held = false
            c.value(@ir.FCW)
            c.lit(63UL)
            c.op(0x83)
            c.lit(63UL)
            c.op(0x52)
            c.replay_if(depth)
            if fused.nodes.any(n => n is Check(_, _, _, _)) {
              // No architectural effects precede the final store.
              // A fault in a later operand needs the state *after*
              // earlier instructions. Replay from the group's PC so
              // each successful instruction commits before the fault.
              c.raw(b"\x02\x40\x02\x40")
              c.step(fused, 0, until - i)
              c.raw(b"\x0c\x01\x0b")
              // An executable alias is reported after the store,
              // register changes and retirement. Never replay it.
              c.get(STOP)
              c.lit(9UL)
              c.op(0x52)
              c.replay_if(depth + 1)
              c.with_index(0x0c, depth + 1)
              c.op(0x0b)
            } else {
              c.step(fused, depth, until - i)
            }
            x87_groups += 1
            x87_steps += until - i
            processed = until
            continue
          }
          processed = c.float_chain(parts, i, depth)
          if processed > i {
            continue
          }
        }
        let count = fragment.end - fragment.start
        let scan = if search is Some(_) {
          search
        } else if cycle && paged && count == block.steps.length() {
          @optimize.scan(fragment.step)
        } else {
          None
        }
        let private_miss = (!cycle && ordered is Some(_)) ||
          (section is Some(group) && i >= group.first && i <= group.last) ||
          (
            !optimize &&
            record is Some(group) &&
            i >= group.first &&
            i <= group.last
          )
        if (fragment.grouped_reads || fragment.grouped_stores) &&
          c.low_index() &&
          !c.batch &&
          motion is None &&
          known is None &&
          repeated is None &&
          (record is None || !optimize) &&
          scan is None &&
          span is None &&
          compare is None {
          // The block guard above paid for the full budget. A stack
          // straddling a page only needs the original moves on this visit.
          c.raw(b"\x02\x40\x02\x40")
          c.step(
            fragment.step,
            depth + 2,
            count,
            grouped_reads=fragment.grouped_reads,
            grouped_stores=fragment.grouped_stores,
            private_group=true,
          )
          c.raw(b"\x0c\x01\x0b")
          for pos in fragment.start..<fragment.end {
            c.step(block.steps[pos], depth + 1, 1)
          }
          c.op(0x0b)
          // This fragment has its own scalar restart. The range may
          // split while an individual push group still fits.
          if record is Some(group) && i == group.last {
            c.op(0x0b)
          }
          continue
        }
        if motion is Some(pre) {
          c.aliases = Some(pre.remap[i])
        }
        // Only this ordinary arm uses the SSA split. Specialized
        // loops and fallback groups still perform their exact writes.
        let mut returned = false
        let deferred = if region is Some(plan) &&
          !cycle &&
          scan is None &&
          compare is None &&
          combined is None &&
          record is None &&
          !fragment.grouped_reads &&
          !fragment.grouped_stores {
          if i + 1 == parts.length() {
            branch = plan.branches[index]
          }
          plan.flags[index][i]
        } else if !cycle &&
          scan is None &&
          compare is None &&
          combined is None &&
          record is None &&
          motion is None {
          if c.role is Private({ delayed: Some(delayed), .. }) &&
            delayed.plans.get((index, i)) is Some(plan) {
            returned = true
            Some(plan)
          } else if private_flags is Some(plans) {
            plans.get((index, i))
          } else if flag_inputs is Some(incoming) &&
            order is None &&
            i + 1 == parts.length() &&
            !fragment.grouped_reads &&
            !fragment.grouped_stores &&
            !c.batch &&
            repeated is None {
            incoming.defer_at(fragment.step, block, blocks, labels)
          } else {
            None
          }
        } else {
          None
        }
        let stack_word = if stack_plan is Some(words) &&
          (c.outline || activation is Some(_)) &&
          !cycle &&
          motion is None &&
          combined is None &&
          record is None &&
          words.read[index][i] is Some(word) {
          forwarded_loads += 1
          Some(word)
        } else {
          None
        }
        let prefix = prefixes.map(ps => ps[i])
        if prefix is Some(p) {
          later_pc += p.defer_pc.to_int()
          later_flags += (p.flags is Some(_)).to_int()
        }
        c.step(
          fragment.step,
          depth,
          count,
          prefix~,
          // The range already missed. Let the ordinary move helper
          // decide each individual operand on this path.
          inline_moves=!private_miss,
          deferred~,
          returned~,
          activation~,
          widths=if narrow is Some(plans) &&
            !cycle &&
            motion is None &&
            combined is None &&
            compare is None &&
            record is None &&
            scan is None &&
            span is None {
            plans.widths.get((index, i))
          } else {
            None
          },
          cursor=if primary &&
            motion is None &&
            combined is None &&
            record is None &&
            scan is None &&
            compare is None &&
            span is None &&
            region is Some({ cursor: Some(walk), .. }) &&
            walk.block == index &&
            walk.part == i {
            Some(walk)
          } else {
            None
          },
          stack_word~,
          scan~,
          span~,
          looping~,
          single=Some(fragment.single_page),
          grouped_reads=fragment.grouped_reads,
          grouped_stores=fragment.grouped_stores,
          remember_store=repeated is Some(_),
          flags=if deferred is None &&
            region is None &&
            private_flags is None &&
            short_access &&
            !cycle &&
            series is None &&
            compare is None &&
            i + 1 == parts.length() {
            let leased_word = if primary &&
              c.stack_fields is Some(_) &&
              loop_edges is Some(edges) &&
              index + 1 < edges.length() &&
              !fragment.step.branches &&
              block.successors is [pc] &&
              blocks[index + 1].pc == pc {
              c.stack_comparison(blocks[index + 1].steps[0])
            } else {
              None
            }
            @optimize.exit_flags(
              fragment.step,
              blocks,
              labels,
              block,
              leased_word~,
              entry_budget~,
            )
          } else {
            None
          },
          cycle=if cycle &&
            c.short_access &&
            !c.batch &&
            parts.length() == 1 &&
            scan is None &&
            compare is None {
            @optimize.cycle(fragment.step)
          } else {
            None
          },
        )
        c.aliases = None
        if (section is Some(group) && i == group.last) ||
          (record is Some(group) && i == group.last) {
          c.op(0x0b)
        }
        if known is Some({ starts, .. }) {
          let mut saved = starts[i]
          for j, node in fragment.step.nodes {
            if node is Check(_, _, _, _) {
              c.get(c.slot(@ir.SLOTS + j))
              c.set(c.slot(saved))
              if c.shared {
                c.get(c.slot(@ir.SLOTS + j) + 1)
                c.set(c.slot(saved) + 1)
              }
              saved += 1
            }
          }
        }
        if compare is Some(plan) {
          if fragment.start == 0 && plan.range is Indexed(_, _, left) {
            c.value(left)
            c.set(REMAINDER)
          } else {
            c.compare_tail(plan)
          }
        }
      }
      if combined is Some(_) || private_span is Some(_) {
        c.op(0x0b)
      }
      if known is Some({ starts, forwarded, }) {
        // The first trip checked every permission, alignment, page
        // boundary and code alias. No callback can run in this loop.
        // Re-enter only for a full iteration at the exact header PC.
        let guarded = c.shared || forwarded is Some(_)
        if guarded {
          c.raw(b"\x02\x40")
          if c.shared {
            c.get(OWNER)
            c.raw(b"\x50\x0d\x00")
          }
          for i, fragment in parts {
            let mut saved = starts[i]
            for n in fragment.step.nodes {
              if n is Check(_, _, _, _) {
                if forwarded is Some(_) && saved != starts[0] {
                  // The offsets were matched in guest space. Check that
                  // reads actually share the writer's physical page too.
                  c.get(c.slot(saved))
                  c.get(c.slot(starts[0]))
                  c.op(0x85)
                  c.lit(4096UL)
                  c.raw(b"\x5a\x0d\x00")
                } else if c.shared {
                  // Never reuse a translation after losing its stripe.
                  c.owned(saved)
                  c.raw(b"\x45\x0d\x00")
                }
                saved += 1
              }
            }
          }
        }
        c.loop_limit(block.steps.length())
        if forwarded is None {
          c.raw(b"\x03\x40")
        }
        c.value(@ir.PC)
        c.address(block.pc)
        c.op(0x51)
        c.get(FUEL)
        c.get(LOOP_LIMIT)
        c.raw(b"\x5a\x71\x04\x40")
        if forwarded is Some((body, plan)) {
          c.get(c.slot(starts[0]))
          c.set(SAVED_PTR)
          c.step(
            body,
            depth + 2,
            block.steps.length(),
            cycle=Some(plan),
            owned=c.shared,
          )
          c.op(0x0b)
        } else {
          for i, fragment in parts {
            c.step(
              fragment.step,
              depth + 2 + c.shared.to_int(),
              fragment.end - fragment.start,
              grouped_reads=fragment.grouped_reads,
              saved=starts[i],
              owned=c.shared,
            )
          }
          c.raw(b"\x0c\x01\x0b\x0b")
        }
        if guarded {
          c.op(0x0b)
        }
      }
      if repeated is Some((body, plan)) {
        // The first trip took the normal precise path. A side exit on
        // the checked store, including a code write, never reaches here.
        let count = block.steps.length()
        c.loop_limit(count)
        c.value(@ir.PC)
        c.address(block.pc)
        c.op(0x51)
        if c.shared {
          c.owned_store()
          c.op(0x71)
        }
        c.get(FUEL)
        c.get(LOOP_LIMIT)
        c.raw(b"\x5a\x71\x04\x40")
        c.step(body, depth + 1, count, cycle=Some(plan), owned=c.shared)
        c.op(0x0b)
      }
      if walk is Some(body) && compare is None && search is None {
        pointer_loops += 1
        c.pointer_cycle(body, block.steps.length())
      }
      if private_loop is Some(_) {
        c.op(0x0b)
      }
    } else {
      for i, step in block.steps {
        if i != 0 {
          c.yield_if_spent(depth)
        }
        let flags = if !cycle &&
          short_access &&
          series is None &&
          i + 1 == block.steps.length() {
          @optimize.exit_flags(step, blocks, labels, block, entry_budget~)
        } else {
          None
        }
        c.step(step, depth, 1, flags~, span~, looping~)
      }
    }
    if body is Some(_) {
      c.op(0x0b)
    }
    let depth = link_depth
    if call_group is Some(group) {
      group.mark_call(c, block.pc, terminal)
    }
    if float_states is Some((_, states)) && c.float_facts is Some(state) {
      states[index] = state
    }
    if summary is Some(words) &&
      relocate is Some((base, _)) &&
      block.steps.length() < 256 &&
      (match region_order {
        Some(order) => order.get(block.pc)
        None =>
          if block.pc - base < 4096UL {
            Some((block.pc - base).to_int())
          } else {
            None
          }
      })
      is Some(key) {
      // A zero word after a return reserves one extra private global
      // for the actual 64-bit PC. Always keep room for every real row.
      let target = match trip_rows {
        Some(rows) => rows[pos + 1] == rows[pos] + 2
        None =>
          record_returns &&
          !cycle &&
          words.length() + count - pos < 128 &&
          @cfg.returns(terminal)
      }
      // Reuse the comparison already needed to publish a branch vote.
      // The test is zero on fallthrough. For a cycle the final
      // comparison corrects the sum of self edges, so zero means self.
      let fall = block.steps[block.steps.length() - 1].next
      if pe32 &&
        c.short_access &&
        !target &&
        @cfg.two_targets(block) &&
        block.successors.contains(fall) &&
        (!cycle || block.successors.contains(block.pc)) &&
        block.successors.any(t => labels.contains(t)) {
        if vote_local < 0 {
          vote_local = c.typed_slot(0x7f)
        }
        vote = Some((vote_local, if cycle { block.pc } else { fall }))
      }
      c.observe_transfer(
        block,
        words.length(),
        cycle,
        target,
        vote=vote.map(pair => pair.0),
      )
      words.push(summary_word(block, key, mixed_result, cycle, array_refused))
      if target {
        words.push(0)
      }
    }
    // Closed two-arm branches and all blocks in the return graph use
    // the regular verified links. Only the primary spine may fall
    // straight through without another budget or destination check.
    if primary &&
      loop_edges is Some(edges) &&
      !(edges[index].transfer is Conditional &&
      block.successors.all(to => labels.contains(to))) {
      let edge = edges[index]
      let edge = if edge.transfer is Conditional &&
        region is Some({ schedule: Some(plan), .. }) &&
        plan.targets[index] == Some(edge.expected) {
        { ..edge, transfer: Direct, }
      } else {
        edge
      }
      if (independent_return && index + 1 < edges.length()) ||
        index + 1 == suffix {
        // Exhaustion wins even when the conditional or actual RET
        // target differs from the observed continuation.
        c.yield_if_spent(depth)
      }
      c.loop_edge(
        edge,
        index + 1,
        block.pc,
        depth,
        epoch_address,
        index + 1 == edges.length(),
        !direct,
        branch~,
      )
      if order is Some(_) && index + 1 < edges.length() {
        // The short RET skips the long arm to reach their latch.
        let skip = destinations[edges[index].expected] - pos - 1
        if skip > 0 {
          c.with_index(0x0c, skip)
        }
      }
      continue
    }
    if order is Some(o) && o.sites.contains(pos + 1) {
      // Only a proved direct CALL can precede an inlined leaf. The
      // stack write and the callee's budget guard stay in place.
      c.yield_if_spent(depth)
      c.check_transition(
        block.pc & 0xfffffffffffff000UL,
        Some(blocks[o.sources[pos + 1]].pc),
        epoch_address,
        depth,
      )
      continue
    }
    if expanding &&
      call_group is Some(group) &&
      group.expanded is Some(plan) &&
      c.inline_crossing(group, plan, index, depth, epoch_address) {
      continue
    }
    // The committed PC is compared by link, including after a POP of
    // an overwritten return address. Never bypass an independent guard.
    let exit = if order is Some(o) && o.sites.get(pos) is Some(site) {
      { ..block, successors: [site], }
    } else if returns is Some(sites) &&
      (optimize || block.successors.is_empty()) &&
      sites[index] >= 0 &&
      !(plans is Some(flow) && !flow[sites[index]].guards.is_empty()) {
      { ..block, successors: [blocks[sites[index]].pc], }
    } else {
      block
    }
    let repeating = series is Some(plan) && index < plan.period
    // A dynamic return can point back into the same body. Publish
    // and re-enter through the guard with the actual frame.
    if mapped && block.successors.is_empty() {
      c.yield_if_spent(depth)
      c.lit(1UL)
      c.set(STOP)
      c.with_index(0x0c, depth)
      continue
    }
    if looping && span is Some(field) {
      c.record_cycle(blocks, index, depth, field)
    }
    let defer_epoch = across &&
      c.epoch_global &&
      call_group is Some(g) &&
      g.final_epoch(block, destinations)
    if defer_epoch && call_group is Some(g) {
      g.late_epoch = true
    }
    c.link(
      exit,
      terminal,
      destinations,
      pos,
      depth,
      cycle,
      across && !defer_epoch,
      epoch_address,
      if order is Some(_) {
        None
      } else {
        checked
      },
      direct~,
      repeating~,
      local_batch=separate && c.batch,
      publish_on_lookup=!separate && inputs is Some(_),
      // A suspended flag definition belongs to the next consumer.
      // A rewritten RET can target a label inside this very body.
      // Publish it through the same checked exit as any other miss.
      // The graph proof covers only calls into the callee's first
      // block. Neither the caller nor a resumed consumer owns it.
      prepaid_suffix=prepaid && call_group is Some(g) && g.current < 0,
      closed_region=traced ||
        expanding ||
        prepaid ||
        // A changed function pointer may even point back at the
        // calling block. Return the committed PC for dispatch once.
        (
          call_group is Some({ indirect: Some(_), current, .. }) &&
          (
            (current == 0 && @cfg.call(terminal)) ||
            (current < 0 && @cfg.returns(terminal))
          )
        ) ||
        (
          c.role is Private({ delayed: Some(_), .. }) &&
          @cfg.returns(block.steps[block.steps.length() - 1])
        ),
      branch~,
      vote~,
    )
    if cycle {
      c.op(0x0b)
    }
  }
  c.raw(b"\x0b\x0b\x0b")
  if checked is Some(_) {
    // Regular exits skip this arm. A whole block can run the budget
    // down to exactly zero. Only a *positive* remainder needs replay.
    c.raw(b"\x0c\x01\x0b")
    c.get(FUEL)
    c.raw(b"\x50\x0d\x00")
    c.lit(24UL)
    c.set(STOP)
    c.op(0x0b)
  }
  // Faults and short budgets can leave the loop without taking an edge.
  c.batch = batch
  c.publish_word()
  if c.cells is Some(homes) {
    c.save_cells(homes)
  } else if baseline_x87 || float_states is Some(_) {
    c.fp_materialize()
  }
  if measure is Some(mark) && field_copies is Some(saved) {
    mark(103, saved.addresses)
    mark(104, saved.reads)
    mark(105, saved.guards)
  }
  if measure is Some(mark) && c.recipes is Some(cases) {
    mark(101, cases.length())
    let mut cold = 0
    for program in cases {
      for node in program.nodes {
        if !(node is (Parameter(_) | Literal(_) | CodeAddress(_))) {
          cold += 1
        }
      }
    }
    mark(102, cold)
  }
  let untouched = lazy_inputs ||
    (c.recipes is Some(_) && region is Some({ input_flags: false, .. }))
  let repair = match call_group {
    Some(group) => c.flag_helper(group)
    None => None
  }
  c.recover_flags()
  let mut outputs = 0
  for slot, changed in dirty {
    if c.cells is Some(_) && slot >= @ir.ST && slot < @ir.ST + 16 {
      continue
    }
    if untouched && slot == @ir.CF {
      // An early budget cut or fault can precede the first definition.
      // Until then the frame already contains the exact output.
      c.raw(b"\x02\x40")
      c.get(FLAG_TAG)
      c.raw(b"\x50\x0d\x00")
    }
    // Raw IR includes complete stack rotations for FLD and FSTP. A
    // fused expression can leave most physical cells untouched. Only
    // an allocated local can hold a change on any emitted path.
    let id = VALUE + slot
    if changed > 0 &&
      !c.in_frame(slot) &&
      !c.forwarded(slot) &&
      id < c.locals.length() &&
      c.locals[id] >= 0 {
      c.save(slot, id)
      outputs += 1
    }
    if untouched && slot >= @ir.CF && slot <= @ir.OF {
      // Code::save also marks a local as an input to the prologue.
      // SSA or the label guards have covered every incoming use.
      c.used[slot] = false
      if slot == @ir.OF {
        c.op(0x0b)
      }
    }
  }
  c.save_boundary()
  if call_group is Some(group) {
    if repair is Some((count, captures, helper)) {
      c.publish_flags(group, count, captures, helper)
    }
    c.group_call(group)
  }
  c.get(BUDGET)
  c.get(FUEL)
  c.op(0x7d)
  c.private_results()
  c.op(0x0b)
  if measure is Some(mark) {
    if call_group is Some(group) && group.requested >= 16 {
      mark(116, group.repairs.length())
      if group.requested >= 20 &&
        group.expanded is Some(_) &&
        group.pieces[0].typed is Some(clone) {
        mark(123, clone.folded_words)
        mark(124, clone.word_ops)
        if group.requested >= 21 {
          mark(125, clone.stack_uses)
          mark(126, clone.saved_loads)
          if clone.reduced is Some((expressions, deleted, branches)) {
            mark(108, expressions)
            mark(109, deleted)
            mark(110, branches)
          }
        }
      }
    }
    if c.typed is Some(temps) {
      mark(117, temps.word_ops)
      mark(118, temps.words.length())
      if temps.reals {
        mark(119, temps.real_loads)
        mark(120, temps.real_ops)
        mark(121, temps.real_bits)
        mark(122, temps.real_stores)
      }
    }
    mark(17, hoisted)
    mark(18, pointer_loops)
    mark(28, mixed_blocks)
    mark(29, mixed_stack)
    if leaf is Some(plan) {
      forwarded_loads += plan.forwarded
      reused_loads += plan.reused
    }
    mark(30, forwarded_loads)
    mark(31, reused_loads)
    mark(32, path_count)
    mark(33, path_blocks)
    mark(34, path_guards)
    mark(35, path_loops)
    mark(36, inductions)
    let mut inputs = 0
    for used in c.used {
      inputs += used.to_int()
    }
    mark(43, inputs)
    mark(44, outputs)
    if reuse is Some((memo, _)) {
      let (blocks, groups) = memo.counts()
      mark(45, blocks)
      mark(46, groups)
    }
    mark(48, x87_groups)
    mark(49, x87_steps)
    mark(50, c.next_local - 5)
    mark(51, if indexed { blocks.length() } else { 0 })
    if mixed_skips is Some(skips) {
      for i, n in skips {
        mark(52 + i, n)
      }
    }
    mark(62, measured_loops)
    mark(63, observed_trips)
    mark(64, sustained_loops)
    mark(65, unrolled)
    mark(66, copies)
    mark(67, omitted)
    mark(68, non_counted)
    mark(69, short_loops)
    mark(70, large_loops)
    mark(71, effect_loops)
    mark(72, changed_counters)
    mark(73, restricted_loops)
    mark(74, array_loops)
    mark(111, bodies.length() - private_spans)
    mark(112, loop_packs)
    if leaf is Some(plan) {
      mark(113, 1)
      mark(114, plan.counts.length())
      mark(115, plan.comparisons)
    }
    mark(75, aligned_arrays)
    mark(76, sampled_arrays)
    mark(77, skipped_arrays)
    mark(78, vector_reductions)
    mark(79, record_paths)
    mark(80, record_blocks)
    mark(81, record_calls)
    mark(82, dead_stores)
    mark(83, record_loops)
    mark(84, advised_blocks)
    mark(85, avoided_mixed)
    mark(86, avoided_arrays)
    mark(87, failed_guards)
    mark(88, avoided_paths)
    mark(89, profiled_read_groups)
    mark(90, profiled_write_groups)
    mark(91, profiled_sections)
    mark(92, profiled_checks_saved)
    mark(132, private_records)
    mark(133, private_checks_saved)
    mark(134, private_spans)
    mark(135, wide_groups)
    mark(136, wide_steps)
    mark(137, later_pc)
    mark(138, later_flags)
    mark(139, lazy_inputs.to_int())
    mark(140, branches.length())
    mark(141, direct_calls.length())
    mark(142, c.x87_windows)
    mark(143, c.x87_forwarded)
    mark(144, caller_cells.to_int())
    mark(145, c.wide_cells().to_int())
    mark(146, accumulators.popcnt())
    mark(147, guard_once.to_int())
    mark(106, c.range_reads)
    mark(107, c.range_scans)
    mark(93, single_groups)
    mark(94, single_steps)
    mark(95, single_reads)
    if check_counts is Some(counts) {
      for i, n in counts {
        mark(127 + i, n)
      }
    }
    mark(96, affine)
    mark(97, linear_tests)
    mark(6, 0)
  }
  if call_group is Some(group) && group.current >= 0 {
    group.pieces.push(c)
    return b""
  }
  let shortcut = if !optimize &&
    deopt &&
    pe32 &&
    across &&
    call_group is None &&
    !batch &&
    series is None &&
    parameters == 0 &&
    relocate is Some((origin, _)) &&
    region_order is Some(order) &&
    summary is Some(words) {
    c.baseline_transfer(blocks, words, order, origin, segments, count_passes)
  } else if cycle &&
    !indexed &&
    call_group is None &&
    parameters == 0 &&
    local_body is Some((plan, _, _)) {
    c.short_entry(plan, blocks[0].pc, segments)
  } else if call_group is Some(group) &&
    group.requested is (4 | 14) &&
    !group.chain &&
    group.indirect is None &&
    optimize &&
    paged &&
    shared &&
    versioned &&
    deopt &&
    pe32 &&
    epoch_global &&
    image is Some(source) &&
    (segments & @optimize.CS_LIMIT_GUARD) != 0 {
    c.transfer_entry(group, blocks, segments, source)
  } else {
    None
  }
  let wasm = c.finish(
    maximum,
    private_memory,
    if entry_layout && short_access {
      Some(outputs)
    } else {
      None
    },
    if indexed {
      Some(blocks)
    } else {
      None
    },
    summary~,
    preface~,
    shortcut~,
    call_group~,
    selection=if pass_budget != 0 {
      let actual = if attempt == 21 && leaf is Some(_) && rejoin is None {
        18
      } else if ((cycle || independent) && leaf is Some(_)) ||
        (attempt == 128 && !bodies.is_empty()) {
        attempt
      } else {
        0
      }
      Some((pass_budget, pass_facts, attempt, actual))
    } else {
      None
    },
    trip_counter=(!pe32 && (loop_bodies & 2) != 0 && !bodies.is_empty()) ||
      (float_functions == 2 && leaf is Some(_)) ||
      (
        !optimize &&
        count_passes &&
        region_order is Some(_) &&
        shortcut is Some(_)
      ),
    route=if entry_layout &&
      loop_edges is Some(edges) &&
      region_order is Some(roots) {
      Some((roots, blocks, edges))
    } else {
      None
    },
    regional=region_order is Some(_),
    // A short block with an unconditional cross-page successor
    // reaches check_transition before another label can run. Require
    // that property at every entry, not just at the first root.
    polls=across &&
      series is None &&
      !mapped &&
      blocks.all(b => {
        let count = b.steps.length()
        count > 0 &&
        count <= 64 &&
        @cfg.fixed_target(b.steps[count - 1]) is Some(goal) &&
        goal - (b.pc & 0xfffffffffffff000UL) >= 4096UL
      }),
  )
  if measure is Some(mark) {
    mark(7, 0)
  }
  wasm
}

///|
/// Count source nodes only on measured jobs. Never run another SSA or
/// grouping pass to collect metrics about a baseline.
fn describe(
  blocks : Array[@cfg.Block],
  plans : Array[@specialize.Plan]?,
  mark : (Int32, Int32) -> Unit,
) -> Unit {
  let mut nodes = 0
  let mut checks = 0
  let mut loops = 0
  let mut branches = 0
  let mut writes = 0
  let mut instructions = 0
  let mut reads = 0
  let mut loads = 0
  let mut stores = 0
  let mut helpers = 0
  for block in blocks {
    if block.successors.contains(block.pc) {
      loops += 1
    }
    instructions += block.steps.length()
    for step in block.steps {
      nodes += step.nodes.length()
      writes += step.writes.length()
      branches += step.branches.to_int()
      stores += step.stores.length()
      step.each_input(id => if id < @ir.SLOTS { reads += 1 })
      for node in step.nodes {
        match node {
          Check(_, _, _, _) => checks += 1
          Load(_, _, _) => loads += 1
          Assist(_, _, _, _, _, _, _) | FloatEval(_, _, _, _, _, _) =>
            helpers += 1
          _ => ()
        }
      }
    }
  }
  mark(8, nodes)
  mark(9, checks)
  mark(10, loops)
  mark(11, branches)
  mark(12, writes)
  mark(13, instructions)
  mark(19, reads)
  mark(20, loads)
  mark(21, stores)
  mark(22, helpers)
  if plans is Some(flow) {
    let mut live = 0
    let mut guards = 0
    let mut groups = 0
    for plan in flow {
      guards += plan.guards.length()
      for part in plan.parts {
        live += part.step.nodes.length()
        groups += (part.grouped_reads || part.grouped_stores).to_int()
      }
    }
    mark(14, live)
    mark(15, guards)
    mark(16, groups)
  }
}
