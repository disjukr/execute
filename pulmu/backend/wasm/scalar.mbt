// SPDX-License-Identifier: MIT

///|
/// The packaged adapter uses immutable global 2 for the offset from
/// the bound CPU frame. The generic adapter specializes a known offset.
const RUNTIME_TAGS : Int32 = -1

///|
/// Probe the process CPU's current lease. Locals 0 and 1 hold the
/// frame and virtual address. A known access comes from a move opcode.
/// Otherwise the caller passes the full (page | access) tag in local 1.
/// A hit leaves the aligned host page on the stack and the same
/// index into each of the three parallel arrays in scratch.
fn Code::cached_frame(
  c : Code,
  offset : Int32,
  scratch : Int32,
  access : Int32?,
) -> Unit {
  // ((va >> 12) ^ (va >> 18)) & 63 in units of eight bytes.
  if offset == RUNTIME_TAGS {
    c.raw(b"\x23\x02\x45\x0d\x00")
  }
  c.get(1)
  c.raw(b"\x42\x09\x88")
  c.get(1)
  c.raw(b"\x42\x0f\x88\x85")
  c.lit(504UL)
  c.op(0x83)
  c.get(0)
  c.op(0x7c)
  if offset == RUNTIME_TAGS {
    c.raw(b"\x23\x02\xad\x7c")
  }
  let offset = offset.max(0)
  c.tee(scratch)
  c.mem(0x29, 3, offset)
  // Ignore only the other access bit. Neither a hash collision nor
  // a hit for a different permission can certify this operation.
  if access is Some(kind) {
    c.lit(0xfffffffffffffffcUL | kind.to_uint64())
  } else {
    c.get(1)
    c.raw(b"\x42\x7c\x84")
  }
  c.op(0x83)
  c.get(1)
  if access is Some(kind) {
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.lit(kind.to_uint64())
    c.op(0x84)
  }
  c.raw(b"\x52\x0d\x00")
  c.get(scratch)
  c.mem(0x29, 3, offset + 512)
}

///|
/// A writer may use this nonblocking probe while holding a stripe.
/// Return -1 if the normal page service must run after publication.
fn probe_page(cache_offset : Int32) -> Code {
  let c = Code::new()
  c.raw(b"\x01\x01\x7e")
  if cache_offset != 0 {
    c.raw(b"\x02\x40")
    c.cached_frame(cache_offset, 2, None)
    c.raw(b"\x0f\x0b")
  }
  c.raw(b"\x42\x7f\x0b")
  c
}

///|
/// Outlined moves use a typed Wasm call. A successful read returns its
/// value, a write the alias bit. Failure returns a fault address instead.
fn move_access(
  index : Int32,
  cache_offset : Int32,
  trace : Bool,
  sole~ : Bool = false,
  measured~ : Int32 = -1,
  configured~ : Bool = false,
) -> Code {
  let wide = index >= 8
  let write = index == 9 || (index >= 4 && index < 8)
  let width = if wide { 16 } else { 1 << (index & 3) }
  let c = Code::new(short_access=true, versioned=true)
  // 0 frame, 1 address, 2 input, 3 translation, 4 stripe, 5 stamp,
  // 6 pointer, 7 result.
  if wide {
    c.raw(b"\x02\x04\x7e\x01\x7b")
  } else {
    c.raw(b"\x01\x05\x7e")
  }
  if measured >= 0 {
    c.raw(b"\x23\x00\x04\x40\x20\x00\x20\x01\x20\x02")
    c.with_index(0x12, measured)
    c.op(0x0b)
  }
  fn count() -> Unit {
    c.count_move(index)
    if width > 1 {
      c.get(1)
      c.lit((width - 1).to_uint64())
      c.raw(b"\x83\xa7")
      c.count_move(MOVE_UNALIGNED, condition=true)
    }
  }
  fn measure(f : () -> Unit) -> Unit {
    if trace {
      if cache_offset == RUNTIME_TAGS && sole {
        c.raw(b"\x23\x00\x04\x40")
      }
      f()
      if cache_offset == RUNTIME_TAGS && sole {
        c.op(0x0b)
      }
    }
  }
  if !sole {
    measure(count)
  }
  if width > 1 {
    c.get(1)
    c.lit(4095UL)
    c.op(0x83)
    c.lit((4096 - width).to_uint64())
    c.raw(b"\x56\x04\x40")
    measure(fn() {
      if sole {
        count()
      }
      c.count_move(MOVE_SPLIT)
    })
    c.get(0)
    c.mem(0x29, 3, @ir.PC * 8)
    if wide {
      c.raw(b"\xfd\x12")
    }
    c.lit(26UL)
    c.raw(b"\x0f\x0b")
  }
  if cache_offset != 0 {
    // The process owns these private data translations until the
    // mapping lease ends. Match pulmu_page's 64 slots and compare the
    // full page and requested access. All fills and side effects stay there.
    let access = if write { 2 } else { 1 }
    c.raw(b"\x02\x40\x02\x40")
    c.cached_frame(cache_offset, 4, Some(access))
    c.set(3)
    measure(fn() {
      if sole {
        count()
      }
      c.count_move(MOVE_HIT)
      c.get(4)
      c.mem(0x29, 3, cache_offset.max(0))
      c.raw(b"\x42\x03\x83\x42\x03\x51")
      c.count_move(MOVE_SHARED_RIGHTS, condition=true)
      if !write {
        // This includes a clean write-watch page. It describes the
        // current translation, not the allocation's maximum rights.
        c.get(4)
        c.mem(0x29, 3, cache_offset.max(0))
        c.raw(b"\x42\x02\x83\x50")
        c.count_move(MOVE_READ_ONLY, condition=true)
      }
    })
    if !sole || trace {
      c.get(4)
      c.mem(0x29, 3, cache_offset.max(0) + 1024)
      c.set(4)
    }
    c.raw(b"\x0c\x01\x0b")
  }
  if sole {
    // A miss has no private lease. Delegate the complete access to
    // the synchronized helper, including write watch and alias checks.
    c.get(0)
    c.get(1)
    c.get(2)
    c.with_index(0x10, 9 + index)
    c.op(0x0f)
  } else {
    c.get(1)
    c.with_index(0x41, if write { 2 } else { 1 })
    c.raw(b"\x10\x00")
    c.tee(3)
    c.raw(b"\x42\x7f\x51\x04\x40")
    measure(fn() { c.count_move(MOVE_FAULT) })
    c.get(1)
    if wide {
      c.raw(b"\xfd\x12")
    }
    c.lit(if write { 8UL } else { 7UL })
    c.raw(b"\x0f\x0b")
    c.stripe(0, 3)
    c.set(4)
  }
  if cache_offset != 0 {
    c.op(0x0b)
  }
  measure(fn() {
    c.move_locality()
    if write {
      c.get(3)
      c.raw(b"\xa7\x41\x01\x71")
      c.count_move(MOVE_EXECUTABLE, condition=true)
    }
  })
  c.get(3)
  if write {
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
  }
  c.get(1)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.set(6)
  fn access() -> Unit {
    c.get(6)
    if write {
      c.get(2)
      if wide {
        c.raw(b"\xfd\x0b\x00\x00")
      } else {
        c.mem([0x3c, 0x3d, 0x3e, 0x37][index - 4], 0, 0)
      }
    } else if wide {
      c.raw(b"\xfd\x00\x00\x00")
    } else {
      c.mem([0x31, 0x33, 0x35, 0x29][index], 0, 0)
    }
  }
  fn alias_flag() -> Unit {
    c.get(3)
    c.lit(1UL)
    c.op(0x83)
    if wide {
      c.raw(b"\xfd\x12")
    }
  }
  if configured {
    // Private and word-locked embeddings share translation, operand
    // widths and fault handling with a versioned Windows CPU.
    c.with_index(0x23, SHARING)
    c.raw(b"\x41\x02\x47\x04\x40")
    let word = Code::new()
    word.with_index(0x23, SHARING)
    word.raw(b"\x04\x40")
    word.spin(4)
    word.op(0x0b)
    c.bytes.append(word.bytes)
    access()
    let release = Code::new()
    release.with_index(0x23, SHARING)
    release.raw(b"\x04\x40")
    release.unlock(4)
    release.op(0x0b)
    c.bytes.append(release.bytes)
    if write {
      alias_flag()
    }
    c.raw(b"\x42\x00\x0f\x0b")
  }
  if write {
    if !sole {
      c.spin(4, stamp=5)
    }
    access()
    if !sole {
      c.unlock(4, scratch=5, stamp=5)
    }
    alias_flag()
  } else if sole {
    access()
  } else {
    c.raw(b"\x02\x40")
    c.get(4)
    c.start_generation(4, 5)
    access()
    c.set(7)
    c.end_sample(word=4, generation=5)
    c.raw(b"\x04\x40")
    c.get(7)
    c.raw(b"\x42\x00\x0f\x0b\x0b")
    measure(fn() { c.count_move(MOVE_READ_LOCK) })
    c.spin(4, stamp=5)
    access()
    c.unlock(4, scratch=5, stamp=5)
  }
  c.raw(b"\x42\x00\x0b")
  c
}

///|
/// Reuse the JIT's versioned helpers for single-access Win64 warmup.
/// Scalar reads put the word in the first scratch slot. Return only
/// the status or the write alias bit through the typed call boundary.
fn direct_move(first : Int32) -> Code {
  let c = Code::new()
  c.raw(b"\x02\x01\x7e\x01\x7b")
  for index in [3, 7, 2, 6, 0, 4, 1, 5] {
    let width = 1 << (index & 3)
    let write = index >= 4
    c.get(2)
    c.with_index(0x41, if write { 128 - width } else { width })
    c.raw(b"\x46\x04\x40")
    if !write {
      c.get(4)
      c.lit(@ir.SLOTS.to_uint64())
      c.op(0xa7)
    }
    c.get(0)
    c.get(1)
    c.get(3)
    c.with_index(0x10, first + index)
    c.set(5)
    if write {
      // Select the alias bit only when the helper succeeded.
      c.get(5)
      c.get(5)
      c.raw(b"\x50\x1b")
    } else {
      c.raw(b"\xfb\x0e\x02")
      c.get(5)
    }
    c.raw(b"\x0f\x0b")
  }
  // For m8 / m9 the value parameter is the low XMM slot. Keep both
  // halves out of the register file until the entire load succeeds.
  fn slot(high : Bool) -> Unit {
    c.get(4)
    c.get(3)
    c.op(0xa7)
    if high {
      c.raw(b"\x41\x01\x6a")
    }
  }
  for store in [false, true] {
    c.get(2)
    c.with_index(0x41, if store { 128 - 16 } else { 16 })
    c.raw(b"\x46\x04\x40")
    c.get(0)
    c.get(1)
    if store {
      slot(false)
      c.raw(b"\xfb\x0b\x02\xfd\x12")
      slot(true)
      c.raw(b"\xfb\x0b\x02\xfd\x1e\x01")
      c.with_index(0x10, first + 9)
      c.set(5)
      c.raw(b"\xfd\x1d\x00")
      c.get(5)
      c.get(5)
      c.raw(b"\x50\x1b")
    } else {
      c.raw(b"\x42\x00\xfd\x12")
      c.with_index(0x10, first + 8)
      c.set(5)
      c.set(6)
      c.get(5)
      c.raw(b"\x50\x04\x40")
      for lane in 0..<2 {
        slot(lane == 1)
        c.get(6)
        c.raw(b"\xfd\x1d")
        c.op(lane)
        c.raw(b"\xfb\x0e\x02")
      }
      c.op(0x0b)
      c.get(5)
    }
    c.raw(b"\x0f\x0b")
  }
  c.raw(b"\x00\x0b")
  c
}

///|
/// Grouped POPs and a following RET often have stack adjustments
/// between the loads. Require exactly two contiguous, complete words.
fn pair_loads(step : @ir.Step, ptr : Int32) -> (Int32, Int32)? {
  let mut low = -1
  let mut high = -1
  for i, node in step.nodes {
    if node is Load(source, offset, bytes) {
      if source != ptr || bytes != 8 {
        return None
      }
      if offset == 0 && low < 0 {
        low = @ir.SLOTS + i
      } else if offset == 8 && high < 0 {
        high = @ir.SLOTS + i
      } else {
        return None
      }
    }
  }
  guard low >= 0 && high >= 0 else { return None }
  Some((low, high))
}

///|
/// A load returns a logical SSA value (possibly a pair in v128).
/// A store instead returns the alias bit in the specified Wasm local.
fn Code::move_call(
  c : Code,
  a : Int32,
  bytes : Int32,
  store : Int32?,
  result : Int32,
  depth : Int32,
  high~ : Int32? = None,
) -> Unit {
  c.publish_word()
  c.get(FRAME)
  c.value(a)
  if store is Some(id) {
    if high is Some(hi) {
      c.vector(id, hi)
    } else {
      c.value(id)
    }
  } else {
    c.lit(0UL)
    if bytes == 16 {
      c.raw(b"\xfd\x12")
    }
  }
  c.op(0x10)
  let index = if bytes == 16 {
    if store is Some(_) {
      9
    } else {
      8
    }
  } else {
    bytes.ctz() + (if store is Some(_) { 4 } else { 0 })
  }
  c.move_calls.push((c.bytes.length(), index))
  c.op(0)
  c.set(STOP)
  if store is None {
    if high is Some(hi) {
      c.tee(VECTOR)
      c.raw(b"\xfd\x1d\x00")
      c.set(c.slot(result))
      c.get(VECTOR)
      c.raw(b"\xfd\x1d\x01")
      c.set(c.slot(hi))
    } else if bytes == 16 {
      c.vector_results(result - @ir.SLOTS)
    } else {
      c.set(c.slot(result))
    }
  } else {
    if bytes == 16 {
      c.raw(b"\xfd\x1d\x00")
    }
    c.set(result)
  }
  c.get(STOP)
  c.raw(b"\x50\x45\x04\x40")
  if store is None {
    c.value(result)
  } else {
    c.get(result)
  }
  c.set(FAULT)
  c.with_index(0x0c, depth + 1)
  c.op(0x0b)
}
