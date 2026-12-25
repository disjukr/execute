// SPDX-License-Identifier: MIT

///|
/// Tiny Memory64 adapter for the interpreter. The compiler remains
/// import-free. Only the returned module is bound to the process mapping.
pub fn adapter(
  maximum : UInt64,
  versioned~ : Bool = false,
  epoch_address~ : UInt64 = 0UL,
  cache_offset~ : Int32 = 0,
  trace~ : Bool = false,
  sole_thread~ : Bool = false,
  bundled~ : Bool = false,
) -> Bytes {
  // In the packaged CPU all process-specific values are supplied when
  // instantiating the module. A zero offset disables translation hits.
  let cache_offset = if bundled { RUNTIME_TAGS } else { cache_offset }
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let types = Code::new()
  types.op(if bundled { 12 } else { 11 })
  types.raw(b"\x60\x02\x7e\x7f\x01\x7e\x60\x03\x7e\x7f\x7e\x01\x7e")
  // Type 2 matches WasmGC FixedArray[UInt64]. The frame stays in
  // shared Memory64 and the compiler retains its private GC array.
  // (type (array (mut i64))) restore(frame, registers, banks)
  types.raw(b"\x5e\x7e\x01\x60\x03\x7e\x64\x02\x7f\x00")
  // version() -> i64, next(frame, epoch) -> i64
  types.raw(b"\x60\x00\x01\x7e\x60\x02\x7e\x7e\x01\x7e")
  types.raw(b"\x60\x03\x7e\x7e\x7e\x02\x7e\x7e")
  types.raw(b"\x60\x03\x7e\x7e\x7b\x02\x7b\x7e")
  // move(frame, addr, signed width, value, registers) -> status
  // For a width of ±16 the value is the first of two XMM slots.
  types.raw(b"\x60\x05\x7e\x7e\x7f\x7e\x64\x02\x01\x7e")
  // packed(op, dst, src, registers) -> success
  types.raw(b"\x60\x04\x7f\x7f\x7f\x64\x02\x01\x7f")
  // save(frame, registers, banks, stop, fault)
  types.raw(b"\x60\x05\x7e\x64\x02\x7f\x7e\x7e\x00")
  if bundled {
    types.raw(b"\x60\x04\x7e\x7e\x7f\x7e\x01\x7e")
  }
  m.op(1)
  m.payload(types)
  let imports = Code::new()
  imports.op(if bundled { 6 } else { 3 })
  imports.raw(b"\x03env\x04page\x00\x00\x03env\x07version\x00\x04")
  if bundled {
    imports.raw(b"\x03env\x05trace\x03\x7f\x00")
    imports.raw(b"\x03env\x0cepochAddress\x03\x7e\x00")
    imports.raw(b"\x03env\x09tagOffset\x03\x7f\x00")
  }
  imports.memory(maximum)
  m.op(2)
  m.payload(imports)
  let moves = if versioned { 10 } else { 0 }
  let transfers = versioned && cache_offset != 0
  let extra = if transfers {
    moves + 2
  } else if versioned {
    moves + 1
  } else {
    0
  }
  // Only the interpreter calls these private helpers. The imports of
  // published JIT modules keep the versioned ABI in both CPU modes.
  let local_moves = if transfers && (sole_thread || bundled) {
    moves
  } else {
    0
  }
  // Keep counter updates in separate functions. Every access in an
  // ordinary CPU pays a single trace guard and shares the same helpers.
  let variants = if bundled { 2 + moves } else { 0 }
  let traced = 12 + extra + local_moves
  m.op(3)
  m.op(9 + extra + local_moves + variants)
  m.op(8 + extra + local_moves + variants)
  m.raw(b"\x00\x01\x00\x03\x0a\x05")
  m.op(5)
  for i in 0..<moves {
    m.op(if i < 8 { 6 } else { 7 })
  }
  if versioned {
    m.op(8)
  }
  if transfers {
    m.op(8)
  }
  m.op(9)
  for i in 0..<local_moves {
    m.op(if i < 8 { 6 } else { 7 })
  }
  if bundled {
    m.op(8)
    m.op(11)
    for i in 0..<moves {
      m.op(if i < 8 { 6 } else { 7 })
    }
  }
  let profile = (trace || bundled) && versioned
  if profile {
    m.move_globals(bundled)
  }
  let exports = Code::new()
  exports.op(
    9 +
    extra +
    (if bundled { 3 } else { 0 }) +
    (if profile { MOVE_COUNTERS } else { 0 }),
  )
  exports.raw(if bundled { b"\x07cpuPage" } else { b"\x04page" })
  exports.raw(
    b"\x00\x00\x04load\x00\x02\x05store\x00\x03\x04sync\x00\x04\x07restore\x00\x05\x04save\x00\x06\x04next\x00\x07",
  )
  exports.raw(
    if bundled {
      b"\x08cpuProbe\x00\x08"
    } else {
      b"\x05probe\x00\x08"
    },
  )
  // m0..m3 read 1, 2, 4, 8 bytes. m4..m7 store those widths.
  // m8 and m9 read and write an entire XMM operand.
  for i in 0..<moves {
    exports.raw(b"\x02m")
    exports.op(48 + i)
    exports.op(0)
    exports.op(9 + i)
  }
  if versioned {
    exports.raw(b"\x04move\x00")
    exports.op(9 + moves)
  }
  if transfers {
    exports.raw(b"\x08transfer\x00")
    exports.op(10 + moves)
  }
  exports.raw(b"\x06packed\x00")
  exports.op(9 + extra)
  if bundled {
    exports.raw(b"\x06memory\x02\x00")
    exports.raw(b"\x08soleMove\x00")
    exports.op(10 + extra + local_moves)
    exports.raw(b"\x0dtransferFrame\x00")
    exports.op(11 + extra + local_moves)
  }
  if profile {
    exports.move_exports()
  }
  m.op(7)
  m.payload(exports)
  let bodies = Code::new()
  bodies.op(8 + extra + local_moves + variants)
  for write in [false, true] {
    let c = Code::new()
    c.op(0)
    for
      (width, load, store) in [
        (1, 0x31, 0x3c),
        (2, 0x33, 0x3d),
        (4, 0x35, 0x3e),
        (8, 0x29, 0x37),
      ] {
      c.get(1)
      c.with_index(0x41, width)
      c.raw(b"\x46\x04\x40")
      c.get(0)
      if write {
        c.get(2)
        c.mem(store, 0, 0)
        c.lit(0UL)
      } else {
        c.mem(load, 0, 0)
      }
      c.raw(b"\x0f\x0b")
    }
    c.raw(b"\x00\x0b")
    bodies.payload(c)
  }
  let sync = Code::new(versioned~)
  sync.raw(b"\x01\x01\x7e")
  if versioned || epoch_address != 0UL {
    // Operation 3 reads a stripe generation or the current code epoch.
    sync.get(1)
    sync.raw(b"\x41\x03\x46\x04\x40")
    sync.get(0)
    sync.raw(b"\xfe\x11\x03\x00\x0f\x0b")
  }
  sync.get(1)
  sync.raw(b"\x41\x01\x46\x04\x40")
  sync.spin(0)
  sync.op(0x05)
  sync.get(1)
  sync.raw(b"\x04\x40")
  sync.unlock(0, scratch=2)
  sync.raw(b"\x05\xfe\x03\x00\x0b\x0b\x42\x00\x0b")
  bodies.payload(sync)
  // Each copy is unrolled. A scalar slice crosses the typed call
  // boundary once in each direction and never touches the other banks.
  for write in [false, true] {
    let c = Code::new()
    c.op(0)
    for slot in 0..<@ir.SLOTS {
      let group = @ir.state_group(slot)
      if group != @ir.state_group(slot - 1) {
        if slot != 0 {
          c.op(0x0b)
        }
        c.get(2)
        // A positive 64 is not a one-byte signed LEB.
        c.lit(group.to_uint64())
        c.op(0xa7)
        c.raw(b"\x71\x04\x40")
      }
      if write {
        c.get(0)
      }
      c.get(1)
      c.op(0x41)
      // A positive signed LEB needs a zero sign bit in its last byte.
      let mut index = slot
      while index >= 64 {
        c.op((index & 127) | 128)
        index = index >> 7
      }
      c.op(index)
      if write {
        c.raw(b"\xfb\x0b\x02")
        c.mem(0x37, 3, slot * 8)
      } else {
        c.get(0)
        c.mem(0x29, 3, slot * 8)
        c.raw(b"\xfb\x0e\x02")
      }
    }
    c.op(0x0b)
    if write {
      c.get(0)
      c.get(3)
      c.mem(0x37, 3, @ir.SLOTS * 8)
      c.get(0)
      c.get(4)
      c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
    }
    c.op(0x0b)
    bodies.payload(c)
  }
  // Read both fixed frame fields and check the mapping generation in
  // one typed call. Only a NEXT stop may consult the version import.
  // All ones asks the dispatcher to refetch (also valid for PC=-1).
  let next = Code::new()
  next.op(0)
  next.get(0)
  next.mem(0x29, 3, @ir.SLOTS * 8)
  next.lit(1UL)
  next.raw(b"\x51\x04\x40")
  if bundled {
    next.raw(b"\x23\x01\x50\x04\x7e\x10\x01\x05\x23\x01\xfe\x11\x03\x00\x0b")
  } else if epoch_address != 0UL {
    next.lit(epoch_address)
    next.raw(b"\xfe\x11\x03\x00")
  } else {
    next.raw(b"\x10\x01")
  }
  next.get(1)
  next.raw(b"\x51\x04\x40")
  next.get(0)
  next.mem(0x29, 3, @ir.PC * 8)
  next.raw(b"\x0f\x0b\x0b\x42\x7f\x0b")
  bodies.payload(next)
  bodies.payload(probe_page(cache_offset))
  for i in 0..<moves {
    bodies.payload(
      move_access(
        i,
        cache_offset,
        trace && !bundled,
        measured=if bundled { traced + i } else { -1 },
      ),
    )
  }
  if versioned {
    bodies.payload(
      direct_move(if local_moves == 0 || bundled { 9 } else { 10 + extra }),
    )
  }
  if transfers {
    bodies.payload(register_transfer(cache_offset))
  }
  bodies.payload(packed_math())
  for i in 0..<local_moves {
    bodies.payload(move_access(i, cache_offset, profile, sole=true))
  }
  if bundled {
    bodies.payload(direct_move(10 + extra))
    bodies.payload(register_transfer(cache_offset, direct=true))
    for i in 0..<moves {
      bodies.payload(move_access(i, cache_offset, true))
    }
  }
  m.op(10)
  m.payload(bodies)
  Bytes::from_array(m.bytes[:])
}
