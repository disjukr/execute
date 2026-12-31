// SPDX-License-Identifier: MIT

///|
const LOCK_LOW = 19

///|
const LOCK_HIGH = 20

///|
/// Use a read-only poll while another thread owns the word. Repeated
/// failed exchanges would bounce the cache line between all contenders.
fn Code::spin(self : Code, word : Int32, stamp~ : Int32 = STAMP) -> Unit {
  if self.short_access && self.versioned && !self.locals.is_empty() {
    self.get(word)
    self.op(0x10)
    self.take_calls.push(self.bytes.length())
    self.op(0)
    self.set(stamp)
    return
  }
  self.raw(b"\x03\x40")
  if self.versioned {
    if self.short_access {
      // Reuse the polled generation as the expected value. Only a
      // successful compare-exchange can supply the stamp for release.
      self.get(word)
      self.raw(b"\xfe\x11\x03\x00")
      self.tee(stamp)
      self.raw(b"\xa7\x41\x01\x71\x0d\x00")
      self.get(word)
      self.get(stamp)
      self.get(stamp)
      self.raw(b"\x42\x01\x84\xfe\x49\x03\x00")
      self.get(stamp)
      self.raw(b"\x52\x0d\x00\x0b")
      return
    }
    // Odd means exclusive ownership. Leave the generation intact.
    self.get(word)
    self.raw(b"\xfe\x11\x03\x00\xa7\x41\x01\x71\x0d\x00")
    self.get(word)
    self.lit(1UL)
    self.raw(b"\xfe\x34\x03\x00")
    self.raw(b"\xa7\x41\x01\x71\x0d\x00\x0b")
    return
  }
  self.get(word)
  self.raw(b"\xfe\x10\x02\x00\x0d\x00")
  self.get(word)
  self.raw(b"\x41\x00\x41\x01\xfe\x48\x02\x00\x0d\x00\x0b")
}

///|
fn Code::unlock(
  self : Code,
  word : Int32,
  scratch~ : Int32 = STAMP,
  stamp~ : Int32 = STAMP,
  paired~ : Bool = false,
) -> Unit {
  self.get(word)
  if !paired && self.short_access && self.versioned && !self.locals.is_empty() {
    self.get(stamp)
    self.op(0x10)
    self.drop_calls.push(self.bytes.length())
    self.op(0)
    return
  }
  if self.versioned {
    // Saturate at the last even generation. An optimistic reader must
    // never accept an old snapshot after a counter wrap, even if parked.
    self.lit(0xfffffffffffffffeUL)
    if !paired && self.short_access {
      // Only one word is held. The successful exchange returned its
      // previous even generation. No other writer can advance it yet.
      self.get(stamp)
      self.raw(b"\x42\x02\x7c")
    } else {
      self.get(word)
      self.raw(b"\xfe\x11\x03\x00\x42\x01\x7c")
    }
    self.tee(scratch)
    self.get(scratch)
    self.raw(b"\x50\x1b\xfe\x18\x03\x00")
    return
  }
  self.raw(b"\x41\x00\xfe\x17\x02\x00")
}

///|
fn Code::stripe(self : Code, frame : Int32, host : Int32) -> Unit {
  self.get(frame)
  self.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
  self.get(host)
  self.lit(6UL)
  self.op(0x88)
  self.get(host)
  self.lit(14UL)
  self.raw(b"\x88\x85")
  self.get(frame)
  self.mem(0x29, 3, (@ir.SLOTS + 3) * 8)
  self.raw(b"\x83\x7c")
}

///|
/// Lock physical frames, so aliases take the same stripe. A narrow mask
/// is only a performance choice. Even a zero mask is correct and selects
/// the same single word as the flat CPU. Always lock lower addresses first.
/// Parameters are frame, first host pointer and final host pointer.
fn lock_pair(versioned : Bool) -> Code {
  let c = Code::new(versioned~)
  c.raw(b"\x01\x03\x7e")
  for i in 0..<2 {
    if i == 1 {
      // map_operand duplicates the pointer for a one-page access. In
      // that case leave local 4 at zero and skip the second hash and sort.
      c.get(1)
      c.get(2)
      c.raw(b"\x52\x04\x40")
    }
    c.stripe(0, i + 1)
    c.set(i + 3)
  }
  c.get(3)
  c.get(4)
  c.raw(b"\x51\x04\x40")
  c.lit(0UL)
  c.set(4)
  c.op(0x05)
  c.get(3)
  c.get(4)
  c.raw(b"\x56\x04\x40")
  c.get(3)
  c.set(5)
  c.get(4)
  c.set(3)
  c.get(5)
  c.set(4)
  c.op(0x0b)
  c.op(0x0b)
  c.op(0x0b)
  c.spin(3)
  c.get(4)
  c.raw(b"\x50\x45\x04\x40")
  c.spin(4)
  c.op(0x0b)
  c.get(3)
  c.get(4)
  c.op(0x0b)
  c
}

///|
fn Code::acquire_pair(self : Code, a : Int32, b : Int32) -> Unit {
  self.get(FRAME)
  self.get(a)
  self.get(b)
  self.op(0x10)
  self.lock_calls.push(self.bytes.length())
  self.op(0)
  self.set(LOCK_HIGH)
  self.set(LOCK_LOW)
}

///|
/// The ordered pair helper returns stripe addresses. Read the current
/// odd generations before release even on a short-access path. The two
/// locks are independent of any batch owned before the copy.
fn Code::release_pair(c : Code) -> Unit {
  c.get(LOCK_HIGH)
  c.raw(b"\x50\x45\x04\x40")
  c.unlock(LOCK_HIGH, paired=true)
  c.op(0x0b)
  c.unlock(LOCK_LOW, paired=true)
}

///|
/// The window replaces the second stripe and uses the same three
/// locals. Each bit covers exactly one cache-line-spaced lock word.
const WINDOW_BASE : Int32 = SECOND_WORD

///|
const WINDOW_BITS : Int32 = SECOND_OWNER

///|
const WINDOW_OFFSET : Int32 = SECOND_STAMP

///|
/// Tag the first pointer so a lock at memory offset zero works too.
/// For pointer chasing, probe just the likely owner. Missing an alias
/// is safe because the nonblocking path will publish before waiting.
fn Code::owned(self : Code, ptr : Int32) -> Unit {
  if self.stripes is Window && self.bank != BANK {
    self.get(self.slot(ptr) + 1)
    self.get(WINDOW_BASE)
    self.op(0x7d)
    self.tee(WINDOW_OFFSET)
    self.lit(4096UL)
    self.op(0x54)
    self.get(WINDOW_BITS)
    self.get(WINDOW_OFFSET)
    self.raw(b"\x42\x06\x88\x88\xa7\x71")
  } else {
    self.get(self.slot(ptr) + 1)
    self.lit(1UL)
    self.op(0x7c)
    self.get(OWNER)
    self.op(0x51)
    if self.stripes is Pair {
      self.get(self.slot(ptr) + 1)
      self.lit(1UL)
      self.op(0x7c)
      self.get(SECOND_OWNER)
      self.raw(b"\x51\x72")
    }
  }
}

///|
fn Code::owned_store(self : Code) -> Unit {
  self.stripe(FRAME, SAVED_PTR)
  self.lit(1UL)
  self.op(0x7c)
  self.get(OWNER)
  self.op(0x51)
}

///|
/// Release each set bit exactly once. Recover the odd generation from
/// the word we own and apply the usual saturating release. No other
/// writer can advance this generation before the release.
fn drop_set() -> Code {
  let c = Code::new(versioned=true)
  c.raw(b"\x01\x02\x7e\x03\x40")
  c.get(0)
  c.get(1)
  c.raw(b"\x7a\x42\x06\x86\x7c") // base + (ctz(bits) << 6)
  c.set(2)
  c.unlock(2, scratch=3)
  c.get(1)
  c.get(1)
  c.raw(b"\x42\x01\x7d\x83") // bits & (bits - 1)
  c.tee(1)
  c.raw(b"\x50\x45\x0d\x00\x0b\x0b")
  c
}

///|
fn Code::drop_set(self : Code) -> Unit {
  self.get(WINDOW_BITS)
  self.raw(b"\x50\x45\x04\x40")
  self.get(WINDOW_BASE)
  self.get(WINDOW_BITS)
  self.op(0x10)
  self.batch_calls.push(self.bytes.length())
  self.op(0)
  self.lit(0UL)
  self.set(WINDOW_BITS)
  self.op(0x0b)
}

///|
fn Code::publish_word(self : Code) -> Unit {
  self.pinned = false
  if self.batch {
    self.get(OWNER)
    self.raw(b"\x50\x45\x04\x40")
    if self.stripes is Window {
      self.drop_set()
    } else if self.stripes is Pair {
      self.get(SECOND_OWNER)
      self.raw(b"\x50\x45\x04\x40")
      self.unlock(SECOND_WORD, stamp=SECOND_STAMP)
      self.lit(0UL)
      self.set(SECOND_OWNER)
      self.op(0x0b)
    }
    self.unlock(LOCK_LOW)
    self.lit(0UL)
    self.set(OWNER)
    self.op(0x0b)
  }
}

///|
fn Code::release_if_due(c : Code) -> Unit {
  if c.batch {
    c.get(ACQUIRED_FUEL)
    c.get(FUEL)
    c.op(0x7d)
    c.lit(@ir.PUBLISH_INTERVAL)
    c.raw(b"\x5a\x04\x40")
    c.publish_word()
    c.op(0x0b)
  }
}

///|
fn Code::acquire(self : Code, ptr : Int32) -> Unit {
  if self.batch {
    self.owned(ptr)
    self.raw(b"\x45\x04\x40")
    if self.stripes is Window && self.bank != BANK {
      // On a miss outside the current window, move just far enough
      // to cover the new stripe. A busy word always takes the regular
      // path below, dropping every held stripe before waiting.
      self.raw(b"\x02\x40")
      self.get(OWNER)
      self.raw(b"\x50\x0d\x00")
      self.get(WINDOW_OFFSET)
      self.lit(4096UL)
      self.raw(b"\x5a\x04\x40")
      self.drop_set()
      self.lit(0UL)
      self.lit(4032UL)
      self.get(WINDOW_OFFSET)
      self.raw(b"\x42\x00\x53\x1b")
      self.set(WINDOW_OFFSET)
      self.get(self.slot(ptr) + 1)
      self.get(WINDOW_OFFSET)
      self.op(0x7d)
      self.set(WINDOW_BASE)
      self.op(0x0b)
      self.get(self.slot(ptr) + 1)
      self.lit(1UL)
      self.raw(b"\xfe\x34\x03\x00")
      self.raw(b"\xa7\x41\x01\x71\x0d\x00")
      self.get(WINDOW_BITS)
      self.lit(1UL)
      self.get(WINDOW_OFFSET)
      self.raw(b"\x42\x06\x88\x86\x84")
      self.set(WINDOW_BITS)
      self.raw(b"\x0c\x01\x0b")
    } else if self.stripes is Pair {
      // Keep the first stripe across changes of the second. Publish
      // the old second before trying a new one.
      self.raw(b"\x02\x40")
      self.get(OWNER)
      self.raw(b"\x50\x0d\x00")
      self.get(SECOND_OWNER)
      self.raw(b"\x50\x45\x04\x40")
      self.unlock(SECOND_WORD, stamp=SECOND_STAMP)
      self.lit(0UL)
      self.set(SECOND_OWNER)
      self.op(0x0b)
      self.get(self.slot(ptr) + 1)
      self.tee(SECOND_WORD)
      self.lit(1UL)
      self.raw(b"\xfe\x34\x03\x00")
      self.tee(SECOND_STAMP)
      self.raw(b"\xa7\x41\x01\x71\x0d\x00")
      self.get(SECOND_WORD)
      self.lit(1UL)
      self.op(0x7c)
      self.set(SECOND_OWNER)
      self.raw(b"\x0c\x01\x0b")
    }
    self.publish_word()
    self.get(self.slot(ptr) + 1)
    self.tee(LOCK_LOW)
    self.lit(1UL)
    self.op(0x7c)
    self.set(OWNER)
    self.spin(LOCK_LOW)
    self.get(FUEL)
    self.set(ACQUIRED_FUEL)
    self.op(0x0b)
  } else if self.short_access {
    self.get(self.slot(ptr) + 1)
    self.set(LOCK_LOW)
    self.spin(LOCK_LOW)
  } else if self.paged {
    self.acquire_pair(self.slot(ptr), self.slot(ptr) + 1)
  } else {
    self.get(FRAME)
    self.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
    self.set(LOCK_LOW)
    self.spin(LOCK_LOW)
  }
}

///|
/// Sample a translated scalar between matching even generations.
/// A split read needs two overlapping intervals. Validate the second
/// stripe inside the first so every byte shares a single snapshot,
/// including when the stripes alias. A busy or saturated stripe or
/// either changed generation sends the whole read to the ordered pair.
/// Signature: (frame, host pointer, last frame, offset, width) -> value.
fn sample_load(pair : Int32, split : Int32) -> Code {
  let c = Code::new(versioned=true)
  // Locals 5 and 6 hold the first stripe and generation. Local 8 is the
  // second generation on a split and the address on a single page.
  fn pieces() -> Unit {
    for index in 1..<5 {
      c.get(index)
    }
    c.lit(0UL)
    c.with_index(0x10, split)
  }
  c.raw(b"\x01\x04\x7e\x02\x40")
  c.stripe(0, 1)
  c.start_generation(5, 6)
  c.get(1)
  c.get(2)
  c.raw(b"\x52\x04\x7e")
  c.stripe(0, 2)
  c.start_generation(7, 8, fail=1)
  pieces()
  c.end_sample(word=7, generation=8)
  c.raw(b"\x45\x0d\x01\x05")
  c.get(1)
  c.get(3)
  c.op(0x7c)
  c.set(8)
  for (width, op) in [(8, 0x29), (4, 0x35), (1, 0x31)] {
    c.get(4)
    c.lit(width.to_uint64())
    c.raw(b"\x51\x04\x7e")
    c.get(8)
    c.mem(op, 0, 0)
    c.op(0x05)
  }
  c.get(8)
  c.mem(0x33, 0, 0)
  c.raw(b"\x0b\x0b\x0b\x0b")
  c.end_sample(word=5, generation=6)
  c.raw(b"\x0d\x01\x1a\x0b")
  // The split helper also handles a single physical page. We reach it
  // only on a miss, so avoid duplicating the width dispatch here.
  c.get(0)
  c.get(1)
  c.get(2)
  c.with_index(0x10, pair)
  c.set(7)
  c.set(5)
  pieces()
  c.get(7)
  c.raw(b"\x50\x45\x04\x40")
  c.unlock(7, scratch=6)
  c.op(0x0b)
  c.unlock(5, scratch=6)
  c.op(0x0b)
  c
}

///|
/// Branch out of the current block on an odd or saturated generation.
fn Code::begin_sample(self : Code, ptr : Int32) -> Unit {
  self.get(self.slot(ptr) + 1)
  self.start_generation(LOCK_LOW, STAMP)
}

///|
fn Code::start_generation(
  self : Code,
  word : Int32,
  generation : Int32,
  fail~ : Int32 = 0,
) -> Unit {
  self.tee(word)
  self.raw(b"\xfe\x11\x03\x00")
  self.tee(generation)
  self.raw(b"\xa7\x41\x01\x71")
  self.trip_abort(TRIP_GENERATION, fail)
  self.get(generation)
  self.lit(0xfffffffffffffffeUL)
  self.op(0x51)
  self.trip_abort(TRIP_GENERATION, fail)
}

///|
fn Code::end_sample(
  self : Code,
  word~ : Int32 = LOCK_LOW,
  generation~ : Int32 = STAMP,
) -> Unit {
  self.get(word)
  self.raw(b"\xfe\x11\x03\x00")
  self.get(generation)
  self.op(0x51)
}

///|
fn Code::read_group(self : Code, step : @ir.Step, ptr : Int32) -> Unit {
  for i, n in step.nodes {
    if n is Load(_, offset, bytes) {
      self.scalar_load(ptr, offset, bytes)
      self.set(self.slot(@ir.SLOTS + i))
    }
  }
}

///|
/// Validate one read-only interval, preserving the original widths and
/// order. No result escapes before the final generation check.
fn Code::sample_group(
  self : Code,
  step : @ir.Step,
  ptr : Int32,
  repeat~ : Bool = false,
) -> Unit {
  self.sample_values(ptr, repeat, () => self.read_group(step, ptr))
}

///|
fn Code::sample_values(
  self : Code,
  ptr : Int32,
  repeat : Bool,
  read : () -> Unit,
) -> Unit {
  if self.batch {
    self.owned(ptr)
    self.raw(b"\x04\x40")
    read()
    self.op(0x05)
  }
  // A successful snapshot does not disturb any writer's generation.
  self.raw(b"\x02\x40\x02\x40")
  self.get(self.slot(ptr) + 1)
  self.start_generation(LOCK_HIGH, CARRY_OUT)
  read()
  self.end_sample(word=LOCK_HIGH, generation=CARRY_OUT)
  self.raw(b"\x0d\x01\x0b")
  self.publish_word()
  self.get(LOCK_HIGH)
  self.set(LOCK_LOW)
  self.spin(LOCK_LOW)
  read()
  self.unlock(LOCK_LOW)
  if repeat {
    // The exclusive fallback validates just one trip. In particular,
    // a saturated word can stay equal across arbitrarily many writes.
    self.get(FUEL)
    self.set(LOOP_LIMIT)
  }
  self.op(0x0b)
  if self.batch {
    self.op(0x0b)
  }
}

///|
fn Code::sample_load(
  self : Code,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
  single~ : Bool = false,
) -> Unit {
  // Array proofs also supply a precomputed stripe when the other
  // blocks in the same module keep two host pointers for splits.
  if self.short_access || single {
    // The guard proved a single physical page. Keep the complete value
    // on the stack until the second generation check passes.
    fn read() -> Unit {
      if bytes == 16 {
        self.value(ptr)
        self.raw(b"\xfd\x00\x00\x00")
      } else {
        self.scalar_load(ptr, offset, bytes)
      }
    }
    self.raw(if bytes == 16 { b"\x02\x7b" } else { b"\x02\x7e" })
    if self.batch {
      self.owned(ptr)
      self.raw(b"\x04\x40")
      read()
      self.raw(b"\x0c\x01\x0b")
    }
    self.raw(b"\x02\x40")
    // Sampling another stripe cannot block. Do not disturb the
    // writer's generation unless we actually need to wait.
    self.get(self.slot(ptr) + 1)
    self.start_generation(LOCK_HIGH, CARRY_OUT)
    read()
    self.end_sample(word=LOCK_HIGH, generation=CARRY_OUT)
    self.raw(b"\x0d\x01\x1a\x0b")
    self.publish_word()
    self.get(LOCK_HIGH)
    self.set(LOCK_LOW)
    self.spin(LOCK_LOW)
    read()
    self.unlock(LOCK_LOW)
    self.op(0x0b)
    return
  }
  self.get(FRAME)
  self.value(ptr)
  self.get(self.slot(ptr) + 1)
  self.lit(offset.to_uint64())
  self.lit(bytes.to_uint64())
  self.op(0x10)
  self.read_calls.push(self.bytes.length())
  self.op(0)
}

///|
fn Code::release(self : Code, pair~ : Bool = false) -> Unit {
  if self.batch {
    self.publish_word()
    return
  }
  if self.paged && (!self.short_access || pair) {
    self.get(LOCK_HIGH)
    self.raw(b"\x50\x45\x04\x40")
    self.unlock(LOCK_HIGH)
    self.op(0x0b)
  }
  self.unlock(LOCK_LOW)
}
