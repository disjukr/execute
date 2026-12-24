// SPDX-License-Identifier: MIT

///|
/// Transfer contiguous Win64 words in program order. The caller supplies
/// the lowest guest address, the byte count with a direction in its low
/// bits, four bits per register in instruction order and CPU values.
/// Directions are loads (0), stores (1), PUSH (2) and POP with RET (3).
/// RET follows the encoded words and has no four-bit register number.
/// Only cached ordinary pages qualify. Never call the page service or
/// touch any state on a miss. Single steps must report the first fault
/// or executable alias and commit any preceding stack adjustments.
fn register_transfer(cache_offset : Int32) -> Code {
  let c = Code::new(short_access=true, versioned=true)
  // 5 stripe, 6 host pointer, 7 remaining bytes, 8 stamp, 9 register.
  c.raw(b"\x02\x04\x7e\x01\x7f")
  for direction in 0..<4 {
    let load = direction == 0 || direction == 3
    c.get(2)
    c.raw(b"\x41\x07\x71")
    c.with_index(0x41, direction)
    c.raw(b"\x46\x04\x40")
    c.get(2)
    c.raw(b"\x41\x78\x71\xad")
    c.tee(7)
    if direction == 3 {
      c.raw(b"\x42\x08\x7c")
    }
    c.get(1)
    c.lit(4095UL)
    c.raw(b"\x83\x7c")
    c.lit(4096UL)
    c.raw(b"\x56\x0d\x00")
    c.cached_frame(cache_offset, 5, Some(if load { 1 } else { 2 }))
    c.tee(6)
    // A flagged translation could require executable code invalidation.
    c.lit(4095UL)
    c.raw(b"\x83\x50\x45\x0d\x00")
    c.get(6)
    c.get(1)
    c.lit(4095UL)
    c.raw(b"\x83\x7c")
    c.set(6)
    c.get(5)
    c.mem(0x29, 3, cache_offset + 1024)
    c.set(5)
    c.spin(5, stamp=8)
    c.raw(b"\x03\x40")
    c.get(3)
    c.raw(b"\xa7\x41\x0f\x71")
    c.set(9)
    if direction == 2 {
      c.get(6)
      c.get(7)
      c.raw(b"\x7c\x42\x08\x7d")
      // PUSH RSP reads the value before its own decrement.
      c.get(9)
      c.with_index(0x41, @ir.SP)
      c.raw(b"\x46\x04\x7e")
      c.get(1)
      c.get(7)
      c.raw(b"\x7c\x05")
      c.get(4)
      c.get(9)
      c.raw(b"\xfb\x0b\x02\x0b")
      c.mem(0x37, 0, 0)
    } else {
      if load {
        c.get(4)
        c.get(9)
        c.get(6)
        c.mem(0x29, 0, 0)
        c.raw(b"\xfb\x0e\x02")
      } else {
        c.get(6)
        c.get(4)
        c.get(9)
        c.raw(b"\xfb\x0b\x02")
        c.mem(0x37, 0, 0)
      }
      c.get(6)
      c.raw(b"\x42\x08\x7c")
      c.set(6)
    }
    c.get(3)
    c.raw(b"\x42\x04\x88")
    c.set(3)
    c.get(7)
    c.raw(b"\x42\x08\x7d")
    c.tee(7)
    c.raw(b"\x50\x45\x0d\x00\x0b")
    if direction == 3 {
      c.get(4)
      c.with_index(0x41, @ir.PC)
      c.get(6)
      c.mem(0x29, 0, 0)
      c.raw(b"\xfb\x0e\x02")
    }
    c.unlock(5, scratch=8, stamp=8)
    c.raw(b"\x42\x01\x0f\x0b")
  }
  c.raw(b"\x42\x00\x0b")
  c
}
