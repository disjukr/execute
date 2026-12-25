// SPDX-License-Identifier: MIT

///|
pub fn eval_float4(
  op : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  ctrl : UInt64,
) -> (UInt64, UInt64, UInt64) {
  let desc = @fp.code(op, @fp.F32, @fp.F32, @fp.F32, sse=true)
  let (l0, f0) = @fp.apply(desc, a, 0UL, b, 0UL, ctrl)
  let (l1, f1) = @fp.apply(desc, a >> 32, 0UL, b >> 32, 0UL, ctrl)
  let (l2, f2) = @fp.apply(desc, ah, 0UL, bh, 0UL, ctrl)
  let (l3, f3) = @fp.apply(desc, ah >> 32, 0UL, bh >> 32, 0UL, ctrl)
  (l0 | (l1 << 32), l2 | (l3 << 32), (f0 | f1 | f2 | f3) >> 16)
}

///|
/// The reference CPU owns its registers in the same array as the IR
/// temporaries. The generated CPU owns them in the live Memory64 frame.
/// Specialize only operand access and keep the checked semantics shared.
priv trait OperandFile {
  fn operand(Self, FixedArray[UInt64], Int32) -> UInt64
  fn commit(Self, FixedArray[UInt64], Int32, UInt64) -> Unit
}

///|
impl OperandFile for Unit with fn operand(_, v, i) {
  v[i]
}

///|
impl OperandFile for Unit with fn commit(_, v, i, n) {
  v[i] = n
}

///|
impl OperandFile for Bus with fn operand(bus, v, i) {
  if i < @ir.SLOTS {
    (bus.load)(bus.frame + (i * 8).to_uint64(), 8)
  } else {
    v[i]
  }
}

///|
impl OperandFile for Bus with fn commit(bus, _, i, n) {
  ignore((bus.store)(bus.frame + (i * 8).to_uint64(), 8, n))
}

///|
fn Cpu::execute(self : Cpu, step : @ir.Step) -> Bool {
  self.interpret_step(step, ())
}

///|
fn[S : OperandFile] Cpu::interpret_step(
  self : Cpu,
  step : @ir.Step,
  source : S,
) -> Bool {
  if self.bus is Some({ copies: Some(counters), .. }) {
    counters[11] += 1UL
  }
  let count = @ir.SLOTS + step.nodes.length()
  if count > self.values.length() {
    self.values = self.values.make_and_blit(
      allocate_len=count,
      init=0UL,
      len=@ir.SLOTS,
    )
  }
  if self.bus is Some(bus) {
    if self.second.length() < count {
      self.second = FixedArray::make(count, 0UL)
    }
    if step.barrier && step.stores.is_empty() {
      ignore((bus.sync)(bus.frame, 0))
    }
  }
  let v = self.values
  fn read(i : Int32) -> UInt64 {
    source.operand(v, i)
  }
  let mut fp_meta = 0UL
  let mut fp_low = 0UL
  let mut fp_high = 0UL
  for i, node in step.nodes {
    v[@ir.SLOTS + i] = match node {
      Parameter(_) => abort("unbound compiler parameter")
      Literal(n) | CodeAddress(n) => n
      Lanes(op, w, a, b) => @ir.lanes(op, w, read(a), read(b))
      Assist(code, a, ah, b, bh, n, m) =>
        @ir.assist(code, read(a), read(ah), read(b), read(bh), read(n), read(m))
      FloatEval(code, a, ah, b, bh, ctrl) => {
        let (bits, extra) = @fp.apply(
          code,
          read(a),
          read(ah),
          read(b),
          read(bh),
          read(ctrl),
        )
        fp_meta = extra
        bits
      }
      FloatMeta(_) => fp_meta
      Float4(op, a, ah, b, bh, ctrl) => {
        let (lo, hi, status) = eval_float4(
          op,
          read(a),
          read(ah),
          read(b),
          read(bh),
          read(ctrl),
        )
        fp_low = lo
        fp_high = hi
        status
      }
      Float4Half(_, high) => if high { fp_high } else { fp_low }
      FloatBinary(op, w, a, b) => @ir.float_binary(op, w, read(a), read(b))
      Int32ToDouble(a, high) => @ir.int32_to_double(read(a), high)
      SignExtend(a, w) => @ir.sign_extend(read(a), w)
      Quotient(hi, lo, d) => @ir.quotient(read(hi), read(lo), read(d))
      Bin(op, a, b) => @ir.eval(op, read(a), read(b))
      Select(cond, yes, no) =>
        if read(cond) != 0UL {
          read(yes)
        } else {
          read(no)
        }
      Bit(a, pos) => (read(a) >> pos) & 1UL
      EvenParity(a) => (((read(a) & 255UL).popcnt() & 1) == 0).to_uint64()
      Auxiliary(a, b, r) => @ir.auxiliary(read(a), read(b), read(r))
      Overflow(a, b, r, sign, sub) =>
        @ir.overflow(read(a), read(b), read(r), sign, sub)
      Swizzle(a, ah, b) => @ir.swizzle(read(a), read(ah), read(b))
      Shuffle(a, b, c, d, m) =>
        @ir.shuffle(read(a), read(b), read(c), read(d), m)
      PackedShift(kind, w, a, n) => @ir.packed_shift(kind, w, read(a), read(n))
      Narrow(w, signed, a, b) => @ir.narrow(w, signed, read(a), read(b))
      MoveMask(w, a, b) => @ir.move_mask(w, read(a), read(b))
      Count(kind, a) => @ir.count(kind, read(a))
      ByteSwap(a, bits) => @ir.swap(read(a), bits)
      Carry(a, b, mask, cin) =>
        @flags.carry(read(a), read(b), mask, read(cin) != 0UL).to_uint64()
      Borrow(a, b, cin) =>
        @flags.borrow(read(a), read(b), read(cin) != 0UL).to_uint64()
      SkipIfZero(a, next) => {
        if read(a) == 0UL {
          source.commit(v, @ir.PC, next)
          return true
        }
        0UL
      }
      TrapIf(a, reason) => {
        if read(a) != 0UL {
          self.stop = Trap(reason, step.pc)
          return false
        }
        0UL
      }
      Check(a, bytes, aligned, write) => {
        let addr = read(a)
        if aligned && (addr & (bytes - 1).to_uint64()) != 0UL {
          self.stop = Unaligned(addr)
          return false
        }
        if self.bus is Some(bus) {
          let p = self.translate(bus, @ir.SLOTS + i, addr, bytes, write)
          if p == @mmu.MISS {
            return false
          }
          p
        } else if self.pages is Some(space) {
          let access = if write { @mmu.WRITE } else { @mmu.READ }
          if space.fault(addr, bytes, access) is Some(fault) {
            self.stop = if write { WriteFault(fault) } else { ReadFault(fault) }
            return false
          }
          addr
        } else if !@bounds.contains(
            self.data_base,
            self.data.length().to_uint64(),
            addr,
            bytes.to_uint64(),
          ) {
          self.stop = if write { WriteFault(addr) } else { ReadFault(addr) }
          return false
        } else {
          addr - self.data_base
        }
      }
      Load(ptr, offset, bytes) if self.bus is Some(bus) =>
        self.read_operand(bus, ptr, offset, bytes, step.barrier)
      Load(ptr, offset, bytes) => {
        let addr = read(ptr) + offset.to_uint64()
        let mut n = 0UL
        for k in 0..<bytes {
          n = n |
            (
              self.data[self.physical(addr + k.to_uint64())].to_uint64() <<
              (k * 8)
            )
        }
        n
      }
    }
  }
  for store in step.stores {
    if self.bus is Some(bus) {
      self.acquire(bus, store.address)
      self.bus_store(
        bus,
        store.address,
        store.offset,
        store.bytes,
        read(store.value),
      )
      if !step.barrier {
        self.release()
      }
      continue
    }
    let address = read(store.address) + store.offset.to_uint64()
    let value = read(store.value)
    for k in 0..<store.bytes {
      let idx = self.physical(address + k.to_uint64())
      if self.pages is Some(space) &&
        (k == 0 || (idx & 4095) == 0) &&
        space.written(idx.to_uint64()) {
        self.stop = CodeChanged
      }
      self.data[idx] = (value >> (k * 8)).to_byte()
    }
  }
  for i, entry in step.writes {
    self.pending[i] = read(entry.1)
  }
  for i, entry in step.writes {
    source.commit(v, entry.0, self.pending[i])
  }
  true
}

///|
/// Stop before an unavailable instruction or an access that cannot complete.
/// On return PC points to the next unretired instruction in every case.
pub fn Cpu::run(
  self : Cpu,
  image : @ir.Image,
  budget : UInt64,
  visits~ : Map[UInt64, Ref[Int32]]? = None,
  first_visit~ : Ref[Int32]? = None,
  warm~ : WarmPage? = None,
  threshold~ : Int32 = 0,
  one_block~ : Bool = false,
  packed~ : FixedArray[UInt64]? = None,
  sweep~ : Bool = false,
  sweep_after~ : Int32 = -1,
) -> UInt64 {
  self.stop = Budget
  let group_min = if !sweep {
    -1
  } else if sweep_after < 0 {
    threshold
  } else {
    sweep_after
  }
  guard warm is Some(page) &&
    image.long_mode &&
    physical_equal(image, page.image) &&
    visits is Some(counts) &&
    physical_equal(page.counts, counts) &&
    self.bus is Some(bus) &&
    !one_block else {
    return self.advance(
      image,
      budget,
      visits,
      first_visit,
      None,
      threshold,
      one_block,
      packed,
      group_min,
      0UL,
      true,
    )
  }
  let base = image.base
  let groups = page.groups
  let mut retired = 0UL
  while retired < budget {
    let mut pc = self.values[@ir.PC]
    let mut entry = true
    // Stay in this loop across prepared branches, including the last
    // jump out of the page. A short slice still uses single steps.
    while true {
      if pc - base >= 4096UL {
        self.stop = Outside
        return retired
      }
      let pos = (pc - base).to_int()
      guard groups[pos >> 7] is Some(group) && group[pos & 127] is Some(run) else {
        break
      }
      let size = run.size
      let count = run.visits.val
      if size > budget - retired ||
        count == INSTALLED ||
        (threshold > 0 && count >= threshold) ||
        (packed is Some(bits) && linked(bits, pc)) {
        // A fallback can complete or abandon the loop without going
        // through record_replay. Never join its trips to a later run.
        if bus.copies is Some(_) {
          run.trips = 0UL
        }
        break
      }
      // Batch execution counts only at complete block boundaries. A
      // score may nominate a compile, never supply a target or retire
      // instructions. Preserve the actual local counts for discovery.
      if count >= run.check_at && threshold > 0 && bus.heat is Some(charge) {
        let next = charge(pc, count, run.work, threshold)
        if next <= count {
          self.stop = Promote
          return retired
        }
        run.check_at = next
      }
      self.ensure_state(bus, run.banks)
      self.changed = self.changed | run.changed
      let before = retired
      if run.repeat is Some(series) {
        let counting = threshold > 0 && count != COMPILING
        let credit = if counting {
          let until = if threshold < run.check_at {
            threshold
          } else {
            run.check_at
          }
          (until - count).to_uint64()
        } else {
          0UL
        }
        let limit = @bounds.replay_limit(budget - retired, size, credit)
        let extra = match series {
          Sum(add) => {
            let skipped = add.skip(self.values, limit)
            // The folded prefix contains only proven taken backedges.
            // Reserve room in the bounded history for the real branch
            // in the last iteration, which might exit the loop.
            if counting && skipped != 0UL && run.samples < 255 {
              let sampled = skipped
                .min((255 - run.samples).to_uint64())
                .to_int()
              run.taken += sampled
              run.samples += sampled
            }
            skipped
          }
          Local(span) => {
            let n = self.repeat_local(
              bus, image, run, pc, span, limit, counting,
            )
            if n != 0UL && bus.copies is Some(counters) {
              record_replay(counters, count, run, n, n, pc, self.values[@ir.PC])
            }
            retired += n
            if retired == budget || !(self.stop is Budget) {
              return retired
            }
            if n != 0UL {
              pc = self.values[@ir.PC]
              continue
            }
            0UL
          }
        }
        retired += extra * size
        if counting {
          run.visits.val = count + extra.to_int() + 1
        }
      } else if threshold > 0 && count != COMPILING {
        run.visits.val = count + 1
      }
      let n = self.replay(bus, image, run, self, 0)
      if bus.copies is Some(counters) {
        record_replay(
          counters,
          count,
          run,
          retired - before + n,
          retired - before,
          pc,
          self.values[@ir.PC],
        )
      }
      retired += n
      if retired == budget || !(self.stop is Budget) {
        return retired
      }
      pc = self.values[@ir.PC]
      if n < size || !run.branches {
        entry = false
        break
      }
    }
    retired = self.advance(
      image, budget, visits, first_visit, warm, threshold, one_block, packed, group_min,
      retired, entry,
    )
    if !(self.stop is Budget) {
      return retired
    }
  }
  retired
}

///|
/// Standalone interpretation has no promotion threshold. Stop counting
/// as soon as there is enough evidence to prepare a repeated entry.
const PREPARE_AFTER = 5

///|
/// The cell is shared with prepared blocks and direct links. A pending
/// compile keeps the decoder and interpreter usable across worker slices.
pub const COMPILING = -2

///|
pub const INSTALLED = -1

///|
/// Decode and execute until the next opportunity to replay a block.
/// A partial run resumes inside its original visit, without a new count.
fn Cpu::advance(
  self : Cpu,
  image : @ir.Image,
  budget : UInt64,
  visits : Map[UInt64, Ref[Int32]]?,
  first_visit : Ref[Int32]?,
  warm : WarmPage?,
  threshold : Int32,
  one_block : Bool,
  packed : FixedArray[UInt64]?,
  group_min : Int32,
  start : UInt64,
  at_entry : Bool,
) -> UInt64 {
  let mut entry = at_entry
  let mut retain = true
  let mut head = 0UL
  let mut retired = start
  let direct = threshold > 0 || warm is Some(_)
  // Unprepared instructions can use all integer and status slots.
  // Do not overwrite any live banks from the preceding warm chain.
  if self.bus is Some(bus) {
    self.ensure_state(bus, @ir.SCALAR_STATE)
    self.changed = @ir.ALL_STATE
  }
  while retired < budget {
    let mut pc = self.values[@ir.PC]
    let cached = image.known(pc)
    if (one_block && entry && retired != 0UL) ||
      (cached is None && !image.contains(pc)) ||
      (self.bus is Some(_) && pc - image.base >= 4096UL) {
      self.stop = Outside
      return retired
    }
    if entry && visits is Some(counts) {
      // The warm link covers only the initial PC. A later branch must
      // always use its own live counter.
      let slot = if retired == 0UL && first_visit is Some(_) {
        first_visit
      } else {
        counts.get(pc)
      }
      let count = if slot is Some(v) { v.val } else { 0 }
      // Never allocate a counter for a packed entry, or increment it
      // when promotion stops the CPU.
      if count == INSTALLED ||
        (packed is Some(bits) && linked(bits, pc)) ||
        (
          threshold > 0 &&
          (
            count >= threshold ||
            (
              group_min >= 0 &&
              count == 1 &&
              counts.length() >= group_min &&
              first_sweep(counts, image)
            )
          )
        ) {
        self.stop = Promote
        return retired
      }
      if direct {
        // A one-shot block needs no persistent graph. Its second
        // visit pays for retention until a successful JIT promotion.
        retain = count != 0
        head = pc
        if slot is Some(v) {
          // Prepare on demand after repeated visits. Let the replay
          // loop charge this visit only if the whole run fits.
          if (count >= PREPARE_AFTER || count == COMPILING) &&
            warm is Some(page) &&
            cached is Some(_) &&
            self.bus is Some(bus) &&
            page.record(
              pc,
              v,
              bus.transfer is Some(_),
              shared_heat=bus.heat is Some(_),
            ) {
            return retired
          }
          if count != COMPILING && (threshold > 0 || count < PREPARE_AFTER) {
            v.val = count + 1
          }
        } else {
          counts[pc] = Ref(1)
        }
      }
    }
    let mut fetched = if cached is Some(ins) {
      ins
    } else {
      if direct && image.long_mode && self.cache is None && self.bus is Some(_) {
        self.cache = Some(@ir.DecodeCache::new())
      }
      image.fetch(pc, retain, cache=if direct { self.cache } else { None }) catch {
        e => {
          self.stop = Decode(e)
          return retired
        }
      }
    }
    let mut next = 0UL
    let op = if direct &&
      image.long_mode &&
      fetched is Decoded(ins) &&
      self.bus is Some(bus) {
      // Stay on the decoded fall-through path within a retained block.
      // Any graph, branch, stop or new page uses the normal boundary.
      for current = ins {
        next = pc + current.len.to_uint64()
        let result = self.direct(bus, current, next)
        if result is FallThrough &&
          retain &&
          self.stop is Budget &&
          retired + 1UL < budget &&
          next - image.base < 4096UL &&
          image.known(next) is Some(Decoded(other) as known) {
          retired += 1UL
          pc = next
          fetched = known
          continue other
        }
        break result
      }
    } else {
      Graph
    }
    match op {
      Graph => {
        let step = image.resolve(pc, fetched, retain, self.scratch)
        // A lifted instruction can refer to any bank, even via a
        // store source. Keep the reference path independent.
        if self.loaded != @ir.ALL_STATE && self.bus is Some(bus) {
          let banks = if direct && image.long_mode {
            step.state_banks()
          } else {
            @ir.ALL_STATE
          }
          self.ensure_state(bus, banks)
        }
        entry = step.branches
        let ok = self.execute(step)
        self.release()
        if !ok {
          return retired
        }
        if step.event is Some(event) {
          self.stop = System(event)
          return retired + 1UL
        }
        if entry && retain && threshold > 0 && !(self.stop is CodeChanged) {
          image.observe(step, self.values[@ir.PC])
        }
        next = step.next
      }
      Faulted => return retired
      _ => {
        entry = !(op is FallThrough)
        if op is (Returned | Indirect) {
          if retain && !(self.stop is CodeChanged) {
            image.observe_indirect(pc, self.values[@ir.PC])
          } else if !retain && group_min >= 0 && op is Returned {
            image.note_return()
          }
        }
      }
    }
    if self.stop is CodeChanged {
      return retired + 1UL
    }
    retired += 1UL
    if entry && !retain && (threshold > 1 || threshold == 0) && !one_block {
      // The first trip often fell through from a setup instruction.
      // Only use a fresh target inside the span just executed. Decode
      // from that exact address, even if it overlaps another instruction.
      let target = self.values[@ir.PC]
      if target >= head &&
        target < pc &&
        (
          target == head ||
          (
            visits is Some(counts) &&
            !counts.contains(target) &&
            !(packed is Some(bits) && linked(bits, target))
          )
        ) {
        retired += self.countdown(image, target, pc, next, budget - retired)
      }
    }
    if entry && warm is Some(_) {
      return retired
    }
  }
  budget
}

///|
/// On a large page of distinct targets the first repeated entry can
/// be part of a whole group that warmed together. A prior promotion
/// or more recent repeat disqualifies the rest of the page.
pub fn first_sweep(counts : Map[UInt64, Ref[Int32]], image : @ir.Image) -> Bool {
  if counts.length() < 32 {
    return false
  }
  for _, n in counts {
    if n.val != 1 {
      return false
    }
  }
  if image.many_returns() {
    return true
  }
  let keys = counts.keys().to_array()
  keys.sort()
  !@ir.periods(keys).is_empty()
}

///|
/// Both the cold interpreter and direct dispatch use the same page-local
/// bit positions, after validating the page and instruction address.
pub fn linked(bits : FixedArray[UInt64], pc : UInt64) -> Bool {
  let offset = pc.to_int() & 4095
  (bits[offset >> 6] & (1UL << (offset & 63))) != 0UL
}
