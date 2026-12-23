// SPDX-License-Identifier: MIT

///|
/// In a paged module the three flat mapping arguments are scratch:
/// BASE,DATA cache the read tag and frame. SIZE is the write tag.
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
fn Code::page_tag(self : Code) -> Unit {
  self.get(TARGET)
  self.lit(4095UL)
  self.op(0x84)
}

///|
fn Code::translate(self : Code, write : Bool, depth : Int32) -> Unit {
  let tag = if write { SIZE } else { BASE }
  let frame = if write { WRITE_FRAME } else { DATA }
  self.page_tag()
  self.get(tag)
  self.raw(b"\x52\x04\x40")
  self.page_tag()
  self.set(tag)
  self.get(TARGET)
  self.op(0x41)
  self.op(if write { 2 } else { 1 })
  self.raw(b"\x10\x00")
  self.with_index(0x22, frame)
  self.lit(0xffffffffffffffffUL)
  self.raw(b"\x51\x04\x40")
  if self.held {
    self.release()
  }
  self.lit(if write { 8UL } else { 7UL })
  self.set(STOP)
  self.get(TARGET)
  self.set(FAULT)
  self.with_index(0x0c, depth + 2)
  self.op(0x0b)
  if write {
    self.get(ALIAS)
    self.get(frame)
    self.lit(1UL)
    self.raw(b"\x83\x84")
    self.set(ALIAS)
  }
  self.op(0x0b)
  self.get(frame)
  if write {
    self.lit(0xfffffffffffff000UL)
    self.op(0x83)
  }
  self.get(TARGET)
  self.lit(4095UL)
  self.raw(b"\x83\x7c")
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
fn Code::map_operand(
  self : Code,
  depth : Int32,
  a : Int32,
  bytes : Int32,
  write : Bool,
  id : Int32,
) -> Unit {
  if bytes > 1 {
    self.value(a)
    self.lit(0xffffffffffffffffUL - (bytes - 1).to_uint64())
    self.op(0x56)
    self.on_fault(depth, if write { 8 } else { 7 }, a)
  }
  self.value(a)
  self.set(TARGET)
  self.translate(write, depth)
  if self.shared {
    // For one-page operands both lock inputs select the same stripe.
    // A successful split translation below replaces the second pointer.
    self.with_index(0x22, self.slot(id) + 1)
  }
  if bytes > 1 {
    self.set(FIRST)
    self.crosses(a, bytes)
    self.raw(b"\x04\x40")
    self.page_tag()
    self.lit(1UL)
    self.op(0x7c)
    self.set(TARGET)
    self.translate(write, depth + 1)
    self.set(self.slot(id) + 1)
    self.op(0x0b)
    self.get(FIRST)
  }
}

///|
/// Rare split path. The entire source and destination have already
/// been translated. No access here can introduce a new guest fault.
fn Code::byte_address(self : Code, ptr : Int32, offset : Int32) -> Unit {
  if offset == 0 {
    self.value(ptr)
    return
  }
  self.get(self.slot(ptr) + 1)
  self.value(ptr)
  self.lit(offset.to_uint64())
  self.op(0x7c)
  self.lit(4095UL)
  self.raw(b"\x83\x7c")
  self.value(ptr)
  self.lit(offset.to_uint64())
  self.op(0x7c)
  self.crosses(ptr, offset + 1)
  self.op(0x1b)
}

///|
fn Code::split_load(
  self : Code,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
) -> Unit {
  for i in 0..<bytes {
    self.byte_address(ptr, offset + i)
    self.mem(0x31, 0, 0)
    if i > 0 {
      self.lit((8 * i).to_uint64())
      self.raw(b"\x86\x84")
    }
  }
}

///|
fn Code::split_store(self : Code, store : @ir.Store) -> Unit {
  for i in 0..<store.bytes {
    self.byte_address(store.address, store.offset + i)
    self.value(store.value)
    if i > 0 {
      self.lit((8 * i).to_uint64())
      self.op(0x88)
    }
    self.mem(0x3c, 0, 0)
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
