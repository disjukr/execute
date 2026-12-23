// SPDX-License-Identifier: MIT

///|
/// Tiny Memory64 adapter for the interpreter. The compiler remains
/// import-free. Only the returned module is bound to the process mapping.
pub fn adapter(maximum : UInt64) -> Bytes {
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let types = Code::new()
  types.raw(b"\x02\x60\x02\x7e\x7f\x01\x7e\x60\x03\x7e\x7f\x7e\x01\x7e")
  m.op(1)
  m.payload(types)
  let imports = Code::new()
  imports.raw(b"\x02\x03env\x04page\x00\x00")
  imports.memory(maximum)
  m.op(2)
  m.payload(imports)
  m.raw(b"\x03\x04\x03\x00\x01\x00")
  let exports = Code::new()
  exports.raw(
    b"\x04\x04page\x00\x00\x04load\x00\x01\x05store\x00\x02\x04sync\x00\x03",
  )
  m.op(7)
  m.payload(exports)
  let bodies = Code::new()
  bodies.op(3)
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
  let sync = Code::new()
  sync.op(0)
  sync.get(1)
  sync.raw(b"\x41\x01\x46\x04\x40")
  sync.acquire()
  sync.op(0x05)
  sync.get(1)
  sync.raw(b"\x04\x40")
  sync.release()
  sync.raw(b"\x05\xfe\x03\x00\x0b\x0b\x42\x00\x0b")
  bodies.payload(sync)
  m.op(10)
  m.payload(bodies)
  Bytes::from_array(m.bytes[:])
}
