// SPDX-License-Identifier: MIT

///|
/// Test-only Memory64 transport for the original MoonBit reference CPU.
/// Its typed bank copies are deliberately absent from the packaged engine.
pub fn reference_adapter(maximum : UInt64, versioned~ : Bool) -> Bytes {
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let types = Code::new()
  types.op(5)
  // load, page, sync and store
  types.raw(b"\x60\x02\x7e\x7f\x01\x7e\x60\x03\x7e\x7f\x7e\x01\x7e")
  // Mutable WasmGC register array, restore and save.
  types.raw(b"\x5e\x7e\x01\x60\x03\x7e\x64\x02\x7f\x00")
  types.raw(b"\x60\x05\x7e\x64\x02\x7f\x7e\x7e\x00")
  m.op(1)
  m.payload(types)
  let imports = Code::new()
  imports.raw(b"\x02\x03env\x04page\x00\x00")
  imports.memory(maximum)
  m.op(2)
  m.payload(imports)
  m.raw(b"\x03\x06\x05\x00\x01\x00\x03\x04")
  let exports = Code::new()
  exports.raw(b"\x06\x04page\x00\x00\x04load\x00\x01\x05store\x00\x02")
  exports.raw(b"\x04sync\x00\x03\x07restore\x00\x04\x04save\x00\x05")
  m.op(7)
  m.payload(exports)
  let bodies = Code::new()
  bodies.op(5)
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
  if versioned {
    // Operation 3 reads a stripe generation.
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
  m.op(10)
  m.payload(bodies)
  Bytes::from_array(m.bytes[:])
}
