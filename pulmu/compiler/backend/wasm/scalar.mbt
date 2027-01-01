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
  lease_tags~ : Int32? = None,
  depth~ : Int32 = 0,
  address~ : Int32 = 1,
) -> Unit {
  // ((va >> 12) ^ (va >> 18)) & 63 in units of eight bytes.
  if offset == RUNTIME_TAGS && lease_tags is None {
    c.with_index(0x23, 2)
    c.op(0x45)
    c.with_index(0x0d, depth)
  }
  c.get(address)
  c.raw(b"\x42\x09\x88")
  c.get(address)
  c.raw(b"\x42\x0f\x88\x85")
  c.lit(504UL)
  c.op(0x83)
  c.get(0)
  c.op(0x7c)
  if offset == RUNTIME_TAGS {
    c.with_index(0x23, lease_tags.unwrap_or(2))
    c.raw(b"\xad\x7c")
  }
  let offset = offset.max(0)
  c.tee(scratch)
  c.mem(0x29, 3, offset)
  // Ignore only the other access bit. Neither a hash collision nor
  // a hit for a different permission can certify this operation.
  if access is Some(kind) {
    c.lit(0xfffffffffffffffcUL | kind.to_uint64())
  } else {
    c.get(address)
    c.raw(b"\x42\x7c\x84")
  }
  c.op(0x83)
  c.get(address)
  if access is Some(kind) {
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.lit(kind.to_uint64())
    c.op(0x84)
  }
  c.op(0x52)
  c.with_index(0x0d, depth)
  c.get(scratch)
  c.mem(0x29, 3, offset + 512)
}

///|
fn Code::private_span(c : Code, tags : Int32, width : Int32?) -> Unit {
  c.with_index(0x23, tags)
  c.raw(b"\x45\x0d\x00")
  if width != Some(1) {
    c.get(1)
    c.lit(4095UL)
    c.op(0x83)
    if width is Some(bytes) {
      c.lit((4096 - bytes).to_uint64())
    } else {
      c.get(4)
    }
    c.raw(b"\x56\x0d\x00")
  }
}

///|
/// A nonzero entry certifies a resident private RW data page. All
/// callers check the whole address and the lifetime of the lease first.
fn Code::low_frame(
  c : Code,
  table : Int32,
  scratch : Int32,
  exit : Int32,
  address~ : Int32 = 1,
) -> Unit {
  c.with_index(0x23, table)
  c.get(address)
  c.raw(b"\x42\x0a\x88\x42\x7c\x83\x7c")
  c.mem(0x35, 2, 0)
  c.tee(scratch)
  c.op(0x50)
  c.with_index(0x0d, exit)
  c.get(scratch)
  c.raw(b"\x42\x0c\x86")
}

///|
/// The caller already proved that the last byte fits the same page.
fn Code::private_low_frame(c : Code, scratch : Int32) -> Unit {
  c.with_index(0x23, LOW_PAGES)
  c.raw(b"\x50\x0d\x00")
  c.with_index(0x23, MOVE_EXCLUSIVE)
  c.raw(b"\x45\x0d\x00")
  c.get(1)
  c.lit(0xffffffffUL)
  c.raw(b"\x56\x0d\x00")
  c.low_frame(LOW_PAGES, scratch, 0)
}

///|
/// Frame-relative tags can certify access on either side of 4 GiB.
/// Check the high bits before deriving an offset into the optional
/// low page index. Four bytes per frame give (address >> 10) & -4.
fn Code::private_frame(
  c : Code,
  tags : Int32,
  scratch : Int32,
  depth : Int32,
  low : Bool,
  rights~ : Int32 = 3,
) -> Unit {
  if low {
    c.with_index(0x23, tags + 1)
    c.op(0x50)
    c.get(1)
    c.lit(0xffffffffUL)
    c.raw(b"\x56\x72\x04\x7e")
  }
  let exit = depth + low.to_int()
  c.cached_frame(
    RUNTIME_TAGS,
    scratch,
    Some(rights),
    lease_tags=Some(tags),
    depth=exit,
  )
  c.tee(scratch)
  c.lit(4095UL)
  c.raw(b"\x83\x50\x45")
  c.with_index(0x0d, exit)
  c.get(scratch)
  if low {
    c.op(0x05)
    c.low_frame(tags + 1, scratch, exit)
    c.op(0x0b)
  }
}

///|
/// Reuse the last read/write translation for other checked spans in
/// this activation. Input locals hold frame, address, tag, delta and
/// last valid offset. Return -1 on a miss, replacing the caller's delta.
fn leased_page(tags : Int32, low : Bool) -> Code {
  let c = Code::new()
  c.raw(b"\x00\x02\x40")
  c.private_span(tags, None)
  c.raw(b"\x02\x40")
  c.get(1)
  c.lit(4095UL)
  c.op(0x84)
  c.get(2)
  c.raw(b"\x51\x0d\x00")
  c.private_frame(tags, 4, 1, low)
  c.get(1)
  c.lit(0xfffffffffffff000UL)
  c.raw(b"\x83\x7d")
  c.set(3)
  c.op(0x0b)
  c.get(3)
  c.raw(b"\x0f\x0b\x42\x7f\x0b")
  c
}

///|
/// One private page per activation. The caller emits the slow arm
/// inside the outer block and patches the local probe index at finish.
fn Code::private_address(c : Code, bytes : Int32) -> Unit {
  c.raw(b"\x02\x40\x02\x40")
  c.get(FRAME)
  c.get(MOVE_ADDRESS)
  c.get(MOVE_TAG)
  c.get(MOVE_DELTA)
  c.lit((4096 - bytes).to_uint64())
  c.op(0x10)
  c.lease_calls.push(c.bytes.length())
  c.op(0)
  c.tee(MOVE_DELTA)
  c.raw(b"\x42\x7f\x51\x0d\x00")
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x84)
  c.set(MOVE_TAG)
  c.get(MOVE_ADDRESS)
  c.get(MOVE_DELTA)
  c.op(0x7c)
}

///|
fn Code::private_move(c : Code, index : Int32, size : Int32) -> Unit {
  if index >= 4 {
    c.get(2)
    c.mem([0x3c, 0x3d, 0x3e, 0x37][size], 0, 0)
    c.lit(0UL)
  } else {
    c.mem([0x31, 0x33, 0x35, 0x29][size], 0, 0)
  }
}

///|
/// Both address modes use the adapter's three-argument signature.
/// A miss tail-calls the synchronized helper with unchanged inputs.
/// PE32 can additionally consult the writer's low-address table.
fn indexed_move(
  index : Int32,
  tags : Int32,
  slow : Int32,
  low : Bool,
  retry_low : Bool,
) -> Code {
  let c = Code::new()
  let size = index & 3
  c.raw(b"\x01\x01\x7e\x02\x40")
  c.private_span(tags, Some(1 << size))
  // The helper returns a value, never a pointer. A later store has
  // its own permission check, even for the same guest address.
  let rights = if index < 4 { 1 } else if low { 3 } else { 2 }
  if low && retry_low && index < 4 {
    // A failed range proof can leave an individual read in the
    // writable index. A miss there may still have a readable tag,
    // including a read-only image or an address above 4 GiB.
    c.raw(b"\x02\x7e\x02\x40")
    c.with_index(0x23, tags + 1)
    c.raw(b"\x50\x0d\x00")
    c.get(1)
    c.lit(0xffffffffUL)
    c.raw(b"\x56\x0d\x00")
    c.low_frame(tags + 1, 3, 0)
    c.raw(b"\x0c\x01\x0b")
    c.private_frame(tags, 3, 1, false, rights~)
    c.op(0x0b)
  } else {
    c.private_frame(tags, 3, 0, low && retry_low, rights~)
  }
  c.get(1)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.private_move(index, size)
  c.raw(b"\x42\x00\x0f\x0b")
  c.get(0)
  c.get(1)
  c.get(2)
  c.with_index(0x12, slow)
  c.op(0x0b)
  c
}

///|
/// A failed lookup overwrote the delta. Invalidate its matching tag.
fn Code::private_slow(c : Code) -> Unit {
  c.raw(b"\x0c\x01\x0b")
  c.lit(0UL)
  c.set(MOVE_TAG)
}

///|
/// A writer may use this nonblocking probe while holding a stripe.
/// Return -1 if the normal page service must run after publication.
fn probe_page(cache_offset : Int32) -> Code {
  let c = Code::new()
  c.raw(b"\x01\x01\x7e")
  if cache_offset != 0 {
    c.raw(b"\x02\x7e\x02\x40")
    c.cached_frame(cache_offset, 2, None)
    c.raw(b"\x0c\x01\x0b\x42\x7f\x0b")
    if cache_offset == RUNTIME_TAGS {
      c.probe_status(2)
    }
  } else {
    c.raw(b"\x42\x7f")
  }
  c.op(0x0b)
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
  if sole {
    // A flag is fixed for the lifetime of this CPU. A nonexclusive
    // thread always tail-calls the synchronized public move.
    c.with_index(0x23, SOLE)
    c.raw(b"\x45\x04\x40\x20\x00\x20\x01\x20\x02")
    c.with_index(0x12, 4 + index)
    c.op(0x0b)
  }
  if measured >= 0 {
    c.if_move_trace()
    c.raw(b"\x20\x00\x20\x01\x20\x02")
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
        c.if_move_trace()
      }
      f()
      if cache_offset == RUNTIME_TAGS && sole {
        c.op(0x0b)
      }
    }
  }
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
    if wide {
      c.get(0)
      c.mem(0x29, 3, @ir.PC * 8)
      c.raw(b"\xfd\x12")
      c.lit(26UL)
      c.op(0x0f)
    } else {
      c.get(0)
      c.get(1)
      c.get(2)
      c.with_index(0x41, width)
      c.with_index(0x41, write.to_int())
      c.with_index(0x12, 1)
    }
    c.op(0x0b)
  }
  if !trace && cache_offset == RUNTIME_TAGS {
    // The split guard above has already checked the last byte. The
    // index is optional and must never truncate a high segment base.
    c.raw(b"\x02\x40")
    c.private_low_frame(3)
    c.get(1)
    c.lit(4095UL)
    c.raw(b"\x83\x7c")
    c.set(6)
    access()
    if write {
      c.lit(0UL)
      if wide {
        c.raw(b"\xfd\x12")
      }
    }
    c.raw(b"\x42\x00\x0f\x0b")
  }
  if cache_offset != 0 {
    // The process owns these private data translations until the
    // mapping lease ends. Match pulmu_page's 64 slots and compare the
    // full page and requested access. All fills and side effects stay there.
    let permission = if write { 2 } else { 1 }
    c.raw(b"\x02\x40\x02\x40")
    c.cached_frame(cache_offset, 4, Some(permission))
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
    if cache_offset == RUNTIME_TAGS && !sole {
      // A private, permission-checked translation stays valid under
      // the exclusive reader. Misses, splits and executable writes
      // still use the synchronized path below.
      c.with_index(0x23, MOVE_EXCLUSIVE)
      if write {
        c.get(3)
        c.lit(4095UL)
        c.raw(b"\x83\x50\x71")
      }
      c.raw(b"\x04\x40")
      if trace {
        c.move_locality()
      }
      c.get(3)
      c.get(1)
      c.lit(4095UL)
      c.raw(b"\x83\x7c")
      c.set(6)
      access()
      if write {
        c.lit(0UL)
        if wide {
          c.raw(b"\xfd\x12")
        }
      }
      c.raw(b"\x42\x00\x0f\x0b")
    }
    c.raw(b"\x0c\x01\x0b")
  }
  if sole {
    // A miss has no private lease. Delegate the complete access to
    // the synchronized helper, including write watch and alias checks.
    c.get(0)
    c.get(1)
    c.get(2)
    c.with_index(0x12, 4 + index)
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
  fn alias_flag() -> Unit {
    c.get(3)
    c.lit(1UL)
    c.op(0x83)
    if wide {
      c.raw(b"\xfd\x12")
    }
  }
  if !sole {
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
/// Keep the outer PE32 mask. A full-width address using the same
/// register can disagree above 4 GiB or after a wrapped addition.
/// Do not fold an intervening mask, segment term or scaled index.
fn private_field(nodes : Array[@ir.Node], address : Int32) -> (Int32, Int32)? {
  guard address >= @ir.SLOTS && nodes[address - @ir.SLOTS] is Bin(And, a, b) else {
    return None
  }
  let id = if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(0xffffffffUL) {
    a
  } else if a >= @ir.SLOTS && nodes[a - @ir.SLOTS] is Literal(0xffffffffUL) {
    b
  } else {
    return None
  }
  if id < @ir.PC {
    return Some((id, 0))
  }
  guard id >= @ir.SLOTS else { return None }
  let (base, delta) = match nodes[id - @ir.SLOTS] {
    Bin(Add, a, b) if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(d) =>
      (a, d)
    Bin(Add, a, b) if a >= @ir.SLOTS && nodes[a - @ir.SLOTS] is Literal(d) =>
      (b, d)
    Bin(Sub, a, b) if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(d) =>
      (a, 0UL - d)
    _ => return None
  }
  if base >= @ir.PC {
    return None
  }
  // Relative offsets are signed modulo 2^32. Restrict the plan to
  // small fields even when a later check could cover a wider span.
  let d = delta.to_int()
  if d < -256 || d > 256 {
    return None
  }
  Some((base, d))
}

///|
/// Bind a range to an unchanged base only if at least two labels
/// access it. A crossing span needs individual translations.
fn Code::bind_fields(
  c : Code,
  blocks : Array[@cfg.Block],
  dirty : FixedArray[Int32],
) -> Unit {
  let last = FixedArray::make(@ir.PC, -1)
  let labels = FixedArray::make(@ir.PC, 0)
  let uses = FixedArray::make(@ir.PC, 0)
  let lower = FixedArray::make(@ir.PC, 256)
  let upper = FixedArray::make(@ir.PC, -256)
  let mut best = -1
  for index, b in blocks {
    for step in b.steps {
      for n in step.nodes {
        guard n is Check(a, 4, false, _) &&
          private_field(step.nodes, a) is Some((reg, d)) &&
          dirty[reg] == 0 else {
          continue
        }
        if last[reg] != index {
          labels[reg] += 1
          last[reg] = index
        }
        uses[reg] += 1
        lower[reg] = lower[reg].min(d)
        upper[reg] = upper[reg].max(d + 4)
        if labels[reg] >= 2 &&
          uses[reg] >= 3 &&
          (best < 0 || uses[reg] > uses[best]) {
          best = reg
        }
      }
    }
  }
  guard best >= 0 else { return }
  let low = lower[best]
  let high = upper[best]
  c.fields = Some((best, low, high))
}

///|
/// Only a PE32 address with the same projection and a certified
/// offset can use this pointer. An SSA substitution gets its own check.
fn Code::field_offset(c : Code, address : Int32, bytes : Int32) -> Int32? {
  guard c.fields is Some((reg, low, high)) &&
    c.aliases is None &&
    c.constants is Some(nodes) &&
    private_field(nodes, address) is Some((base, d)) &&
    base == reg &&
    d >= low &&
    d + bytes <= high else {
    return None
  }
  Some(d - low)
}

///|
/// The pointer lives only in this activation. Revoking the private
/// mapping lease forces every following field onto its precise path.
fn Code::field_pointer(c : Code) -> Unit {
  let tags = c.epoch_global.to_int()
  c.with_index(0x23, tags)
  c.raw(b"\x45\x0d\x00")
  if c.stack_fields is Some(_) {
    // The preheader has either validated the whole range or left
    // the sentinel. A dropped lease still takes the scalar arm.
    c.get(STACK_PTR)
    c.raw(b"\x50\x0d\x00")
    c.get(STACK_PTR)
    return
  }
  c.get(FIELD_PTR)
  let (reg, low, high) = c.fields.unwrap()
  c.raw(b"\x50\x04\x40")
  c.with_index(0x23, tags + 1)
  c.raw(b"\x50\x0d\x01")
  c.value(reg)
  if low != 0 {
    c.lit(low.to_int64().reinterpret_as_uint64())
    c.op(0x7c)
  }
  // Form the lowest covered PE32 address. A range wrapping at
  // 4 GiB necessarily crosses the end of the first page.
  c.raw(b"\xa7\xad")
  c.tee(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x83)
  c.lit((4096 - high + low).to_uint64())
  c.raw(b"\x56\x0d\x01")
  c.low_frame(tags + 1, FIELD_PTR, 1, address=MOVE_ADDRESS)
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.set(FIELD_PTR)
  c.op(0x0b)
  c.get(FIELD_PTR)
}

///|
/// Reject a high segment base and a split in one test. A group of
/// stack moves needs the same permissions on a single low page as an
/// individual dword. The caller puts the guest address in MOVE_ADDRESS
/// and opens the block that leads to its scalar path on a miss.
fn Code::indexed_span(c : Code, bytes : Int32, scratch : Int32) -> Unit {
  c.indexed_guard()
  c.indexed_pointer(bytes, scratch)
}

///|
fn Code::indexed_guard(c : Code) -> Unit {
  let tags = c.epoch_global.to_int()
  c.with_index(0x23, tags)
  c.raw(b"\x45\x0d\x00")
  c.with_index(0x23, tags + 1)
  c.raw(b"\x50\x0d\x00")
}

///|
/// Accept only an aligned host frame for the exact readable page.
/// The caller has checked both the exclusive lease and the span.
fn Code::cached_read_frame(
  c : Code,
  scratch : Int32,
  tags : Int32,
  depth : Int32,
) -> Unit {
  c.cached_frame(
    RUNTIME_TAGS,
    scratch,
    Some(1),
    lease_tags=Some(tags),
    address=MOVE_ADDRESS,
    depth~,
  )
  c.tee(scratch)
  c.lit(4095UL)
  c.raw(b"\x83\x50\x45")
  c.with_index(0x0d, depth)
  c.get(scratch)
}

///|
fn Code::indexed_pointer(
  c : Code,
  bytes : Int32,
  scratch : Int32,
  read_cache~ : Bool = false,
  depth~ : Int32 = 0,
) -> Unit {
  let tags = c.epoch_global.to_int()
  c.get(MOVE_ADDRESS)
  c.lit(0xffffffff00000fffUL)
  c.op(0x83)
  c.lit((4096 - bytes).to_uint64())
  c.op(0x56)
  c.with_index(0x0d, depth)
  if read_cache {
    // Read-only constants are absent from the private RW index. On a
    // miss accept only a live tag for this exact readable page. Never
    // call the page service between preflight and the last trip.
    c.raw(b"\x02\x7e\x02\x40")
  }
  c.low_frame(
    tags + 1,
    scratch,
    if read_cache {
      0
    } else {
      depth
    },
    address=MOVE_ADDRESS,
  )
  if read_cache {
    c.raw(b"\x0c\x01\x0b")
    c.cached_read_frame(scratch, tags, 1 + depth)
    c.op(0x0b)
  }
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
}

///|
/// Keep the computation, flags and retirement on one path. An exclusive
/// mapping lease and a resident RW page replace the stripe only for this
/// instruction. On a miss take the ordinary writer lock. Its saved
/// generation is always even (including saturation), so one marks a
/// private update without reserving an address or a generation.
fn Code::update_pointer(
  c : Code,
  depth : Int32,
  address : Int32,
  bytes : Int32,
  aligned : Bool,
  ptr : Int32,
) -> Unit {
  if aligned {
    c.require_aligned(depth, address, bytes)
  }
  c.value(address)
  c.set(MOVE_ADDRESS)
  c.raw(b"\x02\x40\x02\x40")
  c.indexed_span(bytes, TARGET)
  c.set(c.slot(ptr))
  c.lit(1UL)
  c.set(STAMP)
  c.raw(b"\x0c\x01\x0b")
  c.map_operand(depth + 1, address, bytes, true, ptr, aligned~)
  c.set(c.slot(ptr))
  c.acquire(ptr)
  c.op(0x0b)
}

///|
/// On a miss resume at indexed_move with the original address.
/// STOP is scratch only between a successful probe and the outer exit.
/// Return true only if this exact scalar address had its own check.
fn Code::indexed_dword(
  c : Code,
  a : Int32,
  store : Int32?,
  result : Int32,
  word : (Int32, Int32?)?,
  from_stack : @optimize.SavedWord?,
) -> Bool {
  let bound = if from_stack is Some(saved) {
    Some(saved.offset)
  } else {
    match word {
      Some((offset, _)) => Some(offset)
      // SSA may prove the upper word zero and remove the address
      // mask. Only this scalar arm also verifies that fact at use.
      None if a == @ir.SP &&
        c.stack_fields is Some(_) &&
        c.aliases is None &&
        c.constants is Some(_) &&
        c.fields is Some((@ir.SP, low, high)) &&
        low <= 0 &&
        high >= 4 => Some(-low)
      None => c.field_offset(a, 4)
    }
  }
  if bound is None {
    c.value(a)
    c.set(MOVE_ADDRESS)
  }
  c.raw(b"\x02\x40\x02\x40")
  let offset = if bound is Some(d) {
    if a == @ir.SP {
      c.value(@ir.SP)
      c.lit(0xffffffffUL)
      c.raw(b"\x56\x0d\x00")
    }
    c.field_pointer()
    d
  } else {
    c.indexed_span(4, STOP)
    0
  }
  if store is Some(id) {
    c.value(id)
    c.mem(0x3e, 0, offset)
    c.lit(0UL)
    c.set(result)
  } else {
    if from_stack is Some(saved) {
      // Only the successful private arm may consume a guarded value.
      // Even a 64-bit input register contributed exactly four bytes.
      c.op(0x1a)
      match saved.value {
        WordRegister(reg) => c.value(reg)
        WordCopy(copy) => c.get(STACK_COPY + copy)
      }
      c.raw(b"\xa7\xad")
    } else if word is Some((_, Some(value))) {
      // Both the store and this read are covered by the still-live
      // private mapping. Keep the byte-exact local on this arm only.
      c.op(0x1a)
      c.value(value)
    } else {
      c.mem(0x35, 0, offset)
    }
    c.set(c.slot(result))
  }
  c.lit(0UL)
  c.set(STOP)
  c.raw(b"\x0c\x01\x0b")
  if bound is Some(_) {
    // Construct the original guest address only on a miss.
    c.value(a)
    c.set(MOVE_ADDRESS)
  }
  bound is None
}

///|
fn Code::move_call(
  c : Code,
  a : Int32,
  bytes : Int32,
  store : Int32?,
  result : Int32,
  depth : Int32,
  high~ : Int32? = None,
  indexed~ : Bool = true,
  window_miss~ : Bool = false,
  retry_lease~ : Bool = true,
  word~ : (Int32, Int32?)? = None,
  from_stack~ : @optimize.SavedWord? = None,
) -> Unit {
  c.publish_word()
  let direct = retry_lease &&
    indexed &&
    !window_miss &&
    bytes == 4 &&
    c.low_index()
  let tested = direct && c.indexed_dword(a, store, result, word, from_stack)
  c.get(FRAME)
  if direct {
    c.get(MOVE_ADDRESS)
  } else {
    c.value(a)
  }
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
  // An integer range can straddle the page while its leading fields
  // fit. Probe those fields separately. A failed x87 window must keep
  // the original ordered tag and service checks for every operand.
  let probe : MoveProbe = if !retry_lease {
    ImportMove
  } else if tested || window_miss {
    PageTags
  } else {
    PageIndex
  }
  c.move_calls.push((c.bytes.length(), index, probe))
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
  c.with_index(0x0c, depth + 1 + direct.to_int())
  c.op(0x0b)
  if direct {
    c.op(0x0b)
  }
}
