// SPDX-License-Identifier: MIT

///|
/// In a paged module the three flat mapping arguments are scratch:
/// BASE,DATA cache the read tag and address delta. SIZE is the write tag.
const WRITE_FRAME = 9

///|
const TARGET = 10

///|
const FIRST = 11

///|
const ALIAS = 12

///|
/// Reserve the next local for a possible second frame. The extra local
/// belongs to the check, so separate operands cannot overwrite it.
fn Code::slot(self : Code, id : Int32) -> Int32 {
  if self.paged && id >= @ir.SLOTS {
    VALUE + @ir.SLOTS + (id - @ir.SLOTS) * 2
  } else {
    VALUE + id
  }
}

///|
/// The nonblocking probe neither grants permissions nor enters a
/// section callback. Fall back before touching any guest state.
fn Code::record_page(
  c : Code,
  base : Int32,
  extent : Int32,
  looping : Bool,
) -> Unit {
  c.raw(b"\x02\x40\x02\x40")
  c.value(base)
  c.lit(4095UL)
  c.op(0x83)
  c.lit((4096 - extent).to_uint64())
  c.raw(b"\x56\x0d\x00")
  c.get(FRAME)
  c.value(base)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.tee(TARGET)
  c.raw(b"\x42\x03\x84\x10")
  c.probe_calls.push(c.bytes.length())
  c.op(0)
  c.tee(FIRST)
  c.raw(b"\x42\x7f\x51\x0d\x00")
  c.get(FIRST)
  c.get(TARGET)
  c.op(0x7d)
  c.set(SAVED_PTR)
  c.stripe(FRAME, FIRST)
  c.set(SECOND_WORD)
  c.raw(b"\x0c\x01\x0b")
  if looping {
    // Fall through to the ordinary translations. This also works
    // with an adapter that provides no process translation cache.
    c.lit(0UL)
    c.set(SECOND_WORD)
  } else {
    c.lit(25UL)
    c.set(STOP)
    c.raw(b"\x0c\x02")
  }
  c.op(0x0b)
}

///|
/// Only a full read/write lease can take the cached path. A zero
/// stripe address conservatively uses the normal permission checks.
fn Code::record_operand(
  c : Code,
  ptr : Int32,
  addr : Int32,
  bytes : Int32,
  write : Bool,
  depth : Int32,
  loop_span : (Int32, Int32)?,
) -> Unit {
  if loop_span is Some(_) {
    c.get(SECOND_WORD)
    c.raw(b"\x50\x45\x04\x40")
  }
  c.get(SAVED_PTR)
  c.value(addr)
  c.op(0x7c)
  c.set(c.slot(ptr))
  if !c.pinned {
    c.get(SECOND_WORD)
    c.set(c.slot(ptr) + 1)
    c.acquire(ptr)
  }
  if loop_span is Some((base, extent)) {
    c.op(0x05)
    c.bank = 0
    c.map_operand(depth + 1, addr, bytes, write, ptr)
    c.set(c.slot(ptr))
    c.acquire(ptr)
    // A cold adapter may learn each right separately. Promote a
    // matching pair only after resolving the actual store. Its tag
    // cannot be zero, and both translations must name the same frame.
    if write {
      c.get(BASE)
      c.get(SIZE)
      c.op(0x51)
      c.get(DATA)
      c.get(WRITE_FRAME)
      c.raw(b"\x51\x71")
      c.crosses(base, extent)
      c.raw(b"\x45\x71\x04\x40")
      c.get(WRITE_FRAME)
      c.set(SAVED_PTR)
      c.get(WRITE_WORD)
      c.set(SECOND_WORD)
      c.op(0x0b)
    }
    c.op(0x0b)
  }
  // On the leased path the stripe stays pinned up to publication.
  // The slow path tests ownership independently for every operand.
  c.pinned = true
  c.held = true
}

///|
/// Repeat a short pair of blocks while the entire record is covered
/// and its stripe is ours. Both original labels stay available for
/// independent entries, faults and budgets shorter than a whole trip.
fn Code::record_cycle(
  c : Code,
  blocks : Array[@cfg.Block],
  index : Int32,
  depth : Int32,
  span : (Int32, Int32),
) -> Unit {
  guard blocks.length() == 2 && c.batch && c.stripes is Single else { return }
  let head = blocks[1 - index]
  let tail = blocks[index]
  let count = head.steps.length() + tail.steps.length()
  // Only the last edge can be conditional. If both edges are fixed,
  // emit one copy on the backward edge. Never skip an epoch check.
  guard count <= 16 &&
    head.pc >> 12 == tail.pc >> 12 &&
    tail.successors.contains(head.pc) &&
    @cfg.fixed_target(head.steps[head.steps.length() - 1]) == Some(tail.pc) &&
    (index == 1 || @cfg.two_targets(tail)) else {
    return
  }
  c.raw(b"\x02\x40")
  c.get(SECOND_WORD)
  c.raw(b"\x50\x0d\x00")
  c.get(SECOND_WORD)
  c.lit(1UL)
  c.op(0x7c)
  c.get(OWNER)
  c.raw(b"\x52\x0d\x00")
  c.loop_limit(count)
  c.raw(b"\x03\x40")
  c.value(@ir.PC)
  c.address(head.pc)
  c.raw(b"\x52\x0d\x01")
  c.get(FUEL)
  c.get(LOOP_LIMIT)
  c.raw(b"\x54\x0d\x01")
  // record_span excluded changes of base, barriers and traps. Keep
  // the original operand widths and the order of all loads and stores.
  c.pinned = true
  for b in [head, tail] {
    for part in @optimize.baseline(b.steps) {
      c.step(
        part.step,
        depth + 2,
        part.end - part.start,
        span=Some(span),
        owned=true,
      )
    }
  }
  c.raw(b"\x0c\x00\x0b\x0b")
}

///|
fn Code::page_tag(self : Code) -> Unit {
  self.get(TARGET)
  self.lit(4095UL)
  self.op(0x84)
}

///|
fn register_bank(reg : Int32) -> Int32 {
  if reg == @ir.SP {
    BANK
  } else if reg < @ir.PC {
    STREAM_BANK + reg * 6
  } else {
    0
  }
}

///|
/// PE32 has several independent streams even in a read-only loop
/// or a split repair where no store stripe is held across steps.
fn Code::stream_banks(c : Code) -> Bool {
  c.batch || (c.paged && c.relocate is Some((_, false)))
}

///|
/// Keep independent address streams in different locals. A scaled
/// index uses the general bank, leaving an unscaled base (including
/// a register plus a literal displacement) in its register's bank.
/// Only the full page tag can hit. Reads and writes use separate
/// (tag, address delta, stripe) triples even for the same register.
fn translation_bank(step : @ir.Step, a : Int32) -> Int32 {
  // PE32 wraps the effective offset before adding DS, ES, CS or
  // SS. Look through those nodes only to choose a cache. translate
  // still tags the complete linear address, with separate rights.
  let a = if a >= @ir.SLOTS &&
    step.nodes[a - @ir.SLOTS] is Bin(Add, seg, offset) &&
    seg >= @ir.DATA_BASES &&
    seg < @ir.DATA_BASES + 4 {
    offset
  } else {
    a
  }
  let a = if a >= @ir.SLOTS &&
    step.nodes[a - @ir.SLOTS] is Bin(And, source, mask) &&
    mask >= @ir.SLOTS &&
    step.nodes[mask - @ir.SLOTS] is Literal(0xffffffffUL) {
    source
  } else {
    a
  }
  if a < @ir.SLOTS {
    return register_bank(a)
  }
  match step.nodes[a - @ir.SLOTS] {
    Bin(Add, base, index) =>
      if base == @ir.SP || index == @ir.SP {
        BANK
      } else if base == @ir.FS_BASE || base == @ir.GS_BASE {
        BANK + 6
      } else if index >= @ir.SLOTS &&
        step.nodes[index - @ir.SLOTS] is CodeAddress(_) {
        BANK + 12
      } else {
        register_bank(index)
      }
    Bin(Sub, base, _) if base == @ir.SP => BANK
    Literal(_) | CodeAddress(_) => BANK + 12
    _ => 0
  }
}

///|
priv enum StripePlan {
  Single
  Pair
  Window
}

///|
/// Prefer inline memory checks when a loop can stay in the module
/// and reuse a different bank for each register-based data stream.
/// Leaving for a callee loses that state.
/// This is a layout hint. Access permissions and lock ownership are
/// always checked against the actual addresses at runtime.
fn memory_loop(blocks : Array[@cfg.Block]) -> StripePlan? {
  guard blocks.any(b => b.successors.contains(blocks[0].pc)) else {
    return None
  }
  let mut stack = false
  let mut data = 0
  let mut loaded = 0
  let mut indexed = None
  let mut indexed_read = false
  let mut indexed_write = false
  let starts = Map([])
  for b in blocks {
    starts[b.pc] = true
  }
  for b in blocks {
    let last = b.steps[b.steps.length() - 1]
    if last.branches &&
      !last.stores.is_empty() &&
      !b.successors.any(pc => pc != last.next && starts.contains(pc)) {
      return None
    }
    for s in b.steps {
      // A store based on a pointer that is itself fetched from memory
      // can move between pages on every iteration. Keep the simpler
      // pair of stripes for stable destinations such as a stack slot.
      for (reg, id) in s.writes {
        if reg < @ir.PC &&
          id >= @ir.SLOTS &&
          s.nodes[id - @ir.SLOTS] is Load(ptr, _, 8) &&
          ptr >= @ir.SLOTS &&
          s.nodes[ptr - @ir.SLOTS] is Check(addr, _, _, _) &&
          translation_bank(s, addr) != BANK {
          loaded = loaded | (1 << reg)
        }
      }
      for n in s.nodes {
        guard n is Check(a, _, _, write) else { continue }
        let bank = translation_bank(s, a)
        if bank == 0 {
          // A loop reading and writing one scaled array can reuse the
          // general bank across blocks. Only use the address shape to
          // select inline code. Each access still checks its full tag.
          guard a >= @ir.SLOTS &&
            s.nodes[a - @ir.SLOTS] is Bin(Add, base, scaled) &&
            base < @ir.PC &&
            scaled >= @ir.SLOTS &&
            s.nodes[scaled - @ir.SLOTS] is Bin(Shl, index, shift) &&
            index < @ir.PC &&
            shift >= @ir.SLOTS &&
            s.nodes[shift - @ir.SLOTS] is Literal(bits) else {
            return None
          }
          let stream = (base, index, bits)
          if indexed is Some(previous) && previous != stream {
            return None
          }
          indexed = Some(stream)
          if write {
            indexed_write = true
          } else {
            indexed_read = true
          }
        }
        if write {
          if bank == BANK {
            stack = true
          } else {
            let bit = if bank >= STREAM_BANK {
              (bank - STREAM_BANK) / 6
            } else {
              @ir.PC
            }
            data = data | (1 << bit)
          }
        }
      }
    }
  }
  // Leave stack/data ownership plans and one-way streams unchanged.
  if indexed is Some(_) && (stack || !indexed_read || !indexed_write) {
    return None
  }
  if !stack || data == 0 {
    Some(Single)
  } else if (data & loaded) != 0 {
    Some(Window)
  } else {
    Some(Pair)
  }
}

///|
fn Code::translate(self : Code, write : Bool, depth : Int32) -> Int32 {
  let (tag, frame, word) = if self.bank != 0 {
    let first = self.bank + (if write { 3 } else { 0 })
    (first, first + 1, first + 2)
  } else if write {
    (SIZE, WRITE_FRAME, WRITE_WORD)
  } else {
    (BASE, DATA, READ_WORD)
  }
  self.page_tag()
  self.get(tag)
  self.raw(b"\x52\x04\x40")
  self.page_tag()
  self.set(tag)
  let probe = self.probe && !self.held
  // The lease cache certifies all the requested rights independently.
  // A probe cannot fill the cache or perform a section or code callback.
  fn cached(access : UInt64) -> Unit {
    self.get(FRAME)
    self.get(TARGET)
    self.lit(0xfffffffffffff000UL)
    self.op(0x83)
    self.lit(access)
    self.raw(b"\x84\x10")
    self.probe_calls.push(self.bytes.length())
    self.op(0)
    self.tee(frame)
    self.raw(b"\x42\x7f\x52")
  }
  // Convert the aligned host frame to a delta only on a miss. Adding
  // the full address wraps modulo 2^64, including on the top virtual
  // page. Never include an executable alias bit in the delta.
  fn delta() -> Unit {
    self.get(frame)
    if write {
      self.lit(0xfffffffffffff000UL)
      self.op(0x83)
    }
    self.get(TARGET)
    self.lit(0xfffffffffffff000UL)
    self.raw(b"\x83\x7d")
  }
  if probe {
    // A pointer walk commonly reads a field and then writes another
    // field of the same object. Populate both banks only on a complete
    // read/write hit. A partial hit still uses ordinary read checks.
    if !write &&
      self.stripes is Window &&
      self.bank >= STREAM_BANK &&
      self.bank < SPLIT_BANK {
      cached(3UL)
      self.raw(b"\x04\x40")
      self.get(tag)
      self.set(tag + 3)
      self.stripe(FRAME, frame)
      self.tee(word)
      self.set(word + 3)
      delta()
      self.tee(frame)
      self.set(frame + 3)
      self.raw(b"\x0c\x01\x0b")
    }
    self.raw(b"\x02\x40")
    cached(if write { 2UL } else { 1UL })
    self.raw(b"\x0d\x00")
  }
  if !self.held {
    self.publish_word()
  }
  self.get(TARGET)
  self.op(0x41)
  self.op(if write { 2 } else { 1 })
  self.raw(b"\x10\x00")
  self.tee(frame)
  self.lit(0xffffffffffffffffUL)
  self.raw(b"\x51\x04\x40")
  if self.held {
    self.release()
  }
  self.lit(if write { 8UL } else { 7UL })
  self.set(STOP)
  self.get(TARGET)
  self.set(FAULT)
  self.with_index(0x0c, depth + 2 + probe.to_int())
  self.op(0x0b)
  if probe {
    self.op(0x0b)
  }
  if self.short_access && self.shared {
    // A stripe is a function of the physical page, not of its offset.
    self.stripe(FRAME, frame)
    self.set(word)
  }
  if write {
    self.get(ALIAS)
    self.get(frame)
    self.lit(1UL)
    self.raw(b"\x83\x84")
    self.set(ALIAS)
  }
  delta()
  self.set(frame)
  self.op(0x0b)
  self.get(frame)
  self.get(TARGET)
  self.op(0x7c)
  word
}

///|
fn Code::crosses(self : Code, id : Int32, width : Int32) -> Unit {
  self.value(id)
  self.lit(4095UL)
  self.op(0x83)
  self.lit((4096 - width).to_uint64())
  self.op(0x56)
}

///|
fn Code::may_split(self : Code, id : Int32, bytes : Int32) -> Bool {
  self.paged &&
  !self.short_access &&
  bytes > 1 &&
  !(self.single_page is Some(single) && single.contains(id))
}

///|
fn Code::replay_if(self : Code, depth : Int32) -> Unit {
  self.raw(b"\x04\x40")
  if self.held {
    self.release()
  }
  self.replay(depth + 1)
  self.op(0x0b)
}

///|
fn Code::replay(self : Code, depth : Int32, expression~ : Bool = false) -> Unit {
  // The frame still holds this module's entry PC. Report it separately
  // from the exact restart PC, even for an inlined instruction.
  self.get(FRAME)
  self.mem(0x29, 3, @ir.PC * 8)
  self.set(FAULT)
  if expression {
    // A failed split, permission or translation check already set STOP.
    // Only a numeric guard should opt this expression out of a repair.
    self.lit(27UL)
    self.lit(26UL)
    self.get(STOP)
    self.raw(b"\x50\x1b")
  } else {
    self.lit(26UL)
  }
  self.set(STOP)
  self.with_index(0x0c, depth)
}

///|
fn Code::map_operand(
  self : Code,
  depth : Int32,
  a : Int32,
  bytes : Int32,
  write : Bool,
  id : Int32,
  first_offset~ : Int32 = 0,
  aligned~ : Bool = false,
  on_crossing~ : Int32? = None,
) -> Unit {
  // A baseline fragment starts at the precise PC of its memory access.
  // Resume possible splits there before invoking either page callback.
  // Alignment has already been checked, so a naturally aligned operand
  // of power-of-two width no larger than a page cannot cross a boundary.
  if self.short_access &&
    bytes > 1 &&
    !(aligned && bytes <= 4096 && (bytes & (bytes - 1)) == 0) &&
    !(self.single_page is Some(single) && single.contains(id)) {
    self.crosses(a, bytes)
    if on_crossing is Some(label) {
      self.with_index(0x0d, label)
    } else {
      self.replay_if(depth)
    }
  }
  if self.may_split(id, bytes) {
    self.value(a)
    self.lit(0xffffffffffffffffUL - (bytes - 1).to_uint64())
    self.op(0x56)
    self.on_fault(depth, if write { 8 } else { 7 }, a)
  }
  self.value(a)
  if first_offset != 0 {
    self.lit(first_offset.to_uint64())
    self.op(0x7c)
  }
  self.set(TARGET)
  let word = self.translate(write, depth)
  if first_offset != 0 {
    self.lit(first_offset.to_uint64())
    self.op(0x7d)
  }
  if self.short_access && self.shared {
    self.get(word)
    self.set(self.slot(id) + 1)
  } else if self.shared {
    // For one-page operands both lock inputs select the same stripe.
    // A successful split translation below replaces the second pointer.
    self.tee(self.slot(id) + 1)
  }
  if self.may_split(id, bytes) {
    self.set(FIRST)
    self.crosses(a, bytes)
    self.raw(b"\x04\x40")
    self.page_tag()
    self.lit(1UL)
    self.op(0x7c)
    self.set(TARGET)
    // The second half of a split operand is always on a different
    // page. Keep both translations hot across repeated accesses.
    let first_bank = self.bank
    self.bank = SPLIT_BANK
    ignore(self.translate(write, depth + 1))
    self.bank = first_bank
    self.set(self.slot(id) + 1)
    self.op(0x0b)
    self.get(FIRST)
  }
}

///|
/// Rare split path shared by every access in this module. The two host
/// frames were translated and, if needed, locked before entry. The
/// common module signature serves as (first pointer, second frame,
/// byte displacement, width | store bit, value or zero) -> value.
fn split_access() -> Code {
  let c = Code::new()
  // One i64 loop index. A memory operand consists of one or more
  // little-endian pieces, each of which can start on either page.
  c.raw(b"\x01\x01\x7e")
  // For a qword spanning two mapped pages, the last aligned word of
  // the first and the first aligned word of the second suffice. Both
  // pages have already passed all checks. Never widen a guest store.
  c.get(3)
  c.lit(8UL)
  c.op(0x51)
  c.get(0)
  c.lit(4095UL)
  c.op(0x83)
  c.get(2)
  c.op(0x7c)
  c.lit(4089UL)
  c.op(0x7d)
  c.lit(7UL)
  c.raw(b"\x54\x71\x04\x40")
  c.get(0)
  c.get(2)
  c.op(0x7c)
  c.tee(5)
  c.lit(0xfffffffffffffff8UL)
  c.op(0x83)
  c.mem(0x29, 3, 0)
  // Wasm masks i64 shift counts to six bits.
  c.get(5)
  c.lit(3UL)
  c.op(0x86)
  c.tee(5)
  c.op(0x88)
  c.get(1)
  c.mem(0x29, 3, 0)
  c.lit(0UL)
  c.get(5)
  c.raw(b"\x7d\x86\x84\x0f\x0b")
  c.raw(b"\x03\x40")
  c.get(0)
  c.lit(4095UL)
  c.op(0x83)
  c.get(2)
  c.op(0x7c)
  c.lit(4096UL)
  c.raw(b"\x5a\x04\x40")
  // The first byte of a later piece can already be past the boundary.
  c.get(0)
  c.get(2)
  c.op(0x7c)
  c.lit(4095UL)
  c.op(0x83)
  c.set(2)
  c.get(1)
  c.set(0)
  c.op(0x0b)
  c.get(3)
  c.lit(16UL)
  c.raw(b"\x83\x50\x04\x40")
  c.get(4)
  c.get(0)
  c.get(2)
  c.op(0x7c)
  c.mem(0x31, 0, 0)
  c.get(5)
  c.lit(3UL)
  c.raw(b"\x86\x86\x84")
  c.set(4)
  c.op(0x05)
  c.get(0)
  c.get(2)
  c.op(0x7c)
  c.get(4)
  c.get(5)
  c.lit(3UL)
  c.raw(b"\x86\x88")
  c.mem(0x3c, 0, 0)
  c.op(0x0b)
  for id in [2, 5] {
    c.get(id)
    c.lit(1UL)
    c.op(0x7c)
    c.set(id)
  }
  c.get(5)
  c.get(3)
  c.lit(15UL)
  c.raw(b"\x83\x54\x0d\x00\x0b")
  c.get(4)
  c.op(0x0b)
  c
}

///|
fn Code::split_op(
  self : Code,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
  store : Int32?,
) -> Unit {
  self.value(ptr)
  self.get(self.slot(ptr) + 1)
  self.lit(offset.to_uint64())
  self.lit(bytes.to_uint64() | (if store is Some(_) { 16UL } else { 0UL }))
  if store is Some(value) {
    self.value(value)
  } else {
    self.lit(0UL)
  }
  self.op(0x10)
  self.split_calls.push(self.bytes.length())
  self.op(0)
  if store is Some(_) {
    self.op(0x1a)
  }
}

///|
fn Code::check_alias(self : Code, depth : Int32) -> Unit {
  self.get(ALIAS)
  self.raw(b"\x50\x45\x04\x40")
  self.lit(9UL)
  self.set(STOP)
  self.with_index(0x0c, depth + 1)
  self.op(0x0b)
}
