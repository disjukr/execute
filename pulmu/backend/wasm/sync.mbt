// SPDX-License-Identifier: MIT

///|
const LOCK_LOW = 19

///|
const LOCK_HIGH = 20

///|
/// Use a read-only poll while another thread owns the word. Repeated
/// failed exchanges would bounce the cache line between all contenders.
fn Code::spin(self : Code, word : Int32) -> Unit {
  self.raw(b"\x03\x40")
  self.get(word)
  self.raw(b"\xfe\x10\x02\x00\x0d\x00")
  self.get(word)
  self.raw(b"\x41\x00\x41\x01\xfe\x48\x02\x00\x0d\x00\x0b")
}

///|
fn Code::unlock(self : Code, word : Int32) -> Unit {
  self.get(word)
  self.raw(b"\x41\x00\xfe\x17\x02\x00")
}

///|
/// Lock physical frames, so aliases take the same stripe. A narrow mask
/// is only a performance choice. Even a zero mask is correct and selects
/// the same single word as the flat CPU. Always lock lower addresses first.
/// Parameters are frame, first host pointer and final host pointer.
fn lock_pair() -> Code {
  let c = Code::new()
  c.raw(b"\x01\x03\x7e")
  for i in 0..<2 {
    if i == 1 {
      // map_operand duplicates the pointer for a one-page access. In
      // that case leave local 4 at zero and skip the second hash and sort.
      c.get(1)
      c.get(2)
      c.raw(b"\x52\x04\x40")
    }
    c.get(0)
    c.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
    c.get(i + 1)
    c.lit(6UL)
    c.op(0x88)
    c.get(i + 1)
    c.lit(14UL)
    c.raw(b"\x88\x85")
    c.get(0)
    c.mem(0x29, 3, (@ir.SLOTS + 3) * 8)
    c.raw(b"\x83\x7c")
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
fn Code::acquire(self : Code, ptr : Int32) -> Unit {
  if self.paged {
    self.acquire_pair(self.slot(ptr), self.slot(ptr) + 1)
  } else {
    self.get(FRAME)
    self.mem(0x29, 3, (@ir.SLOTS + 2) * 8)
    self.set(LOCK_LOW)
    self.spin(LOCK_LOW)
  }
}

///|
fn Code::release(self : Code) -> Unit {
  if self.paged {
    self.get(LOCK_HIGH)
    self.raw(b"\x50\x45\x04\x40")
    self.unlock(LOCK_HIGH)
    self.op(0x0b)
  }
  self.unlock(LOCK_LOW)
}
