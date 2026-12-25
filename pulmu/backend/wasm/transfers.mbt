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
fn register_transfer(
  cache_offset : Int32,
  direct~ : Bool = false,
  configured~ : Bool = false,
) -> Code {
  let c = Code::new(short_access=true, versioned=true)
  // 5 stripe, 6 host pointer, 7 remaining bytes, 8 stamp, 9 register.
  // The frame variant takes only four arguments. Keep the same
  // numbering for the shared validation and stripe operations.
  c.raw(if direct { b"\x03\x05\x7e" } else { b"\x03\x04\x7e" })
  c.raw(b"\x01\x7f\x11\x7e")
  if configured {
    c.with_index(0x23, SHARING)
    c.raw(b"\x41\x02\x47\x04\x40\x42\x00\x0f\x0b")
  }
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
    c.mem(0x29, 3, cache_offset.max(0) + 1024)
    c.set(5)
    if load {
      c.sample_transfer(direction == 3, direct)
    }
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
      c.transfer_slot(direct)
      c.transfer_load(direct)
      c.op(0x0b)
      c.mem(0x37, 0, 0)
    } else {
      if load {
        c.transfer_slot(direct)
        c.get(6)
        c.mem(0x29, 0, 0)
        c.transfer_store(direct)
      } else {
        c.get(6)
        c.transfer_slot(direct)
        c.transfer_load(direct)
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
      c.transfer_slot(direct, pc=true)
      c.get(6)
      c.mem(0x29, 0, 0)
      c.transfer_store(direct)
    }
    c.unlock(5, scratch=8, stamp=8)
    c.raw(b"\x42\x01\x0f\x0b")
  }
  c.raw(b"\x42\x00\x0b")
  c
}

///|
/// As with grouped loads in a JIT, stage all words before updating
/// the registers. A changed, owned or saturated stripe falls through
/// to the original locked loop, with the descriptor still intact.
fn Code::sample_transfer(c : Code, returning : Bool, direct : Bool) -> Unit {
  // Up to sixteen register words, then an optional return address.
  // Generation checks may fail before or after any of the loads.
  fn visit(emit : (Int32) -> Unit) -> Unit {
    c.raw(b"\x02\x40")
    for i in 0..<16 {
      if i > 0 {
        c.get(7)
        c.lit((8 * i).to_uint64())
        c.raw(b"\x51\x0d\x00")
      }
      emit(i)
    }
    c.op(0x0b)
  }
  c.raw(b"\x02\x40")
  c.get(5)
  c.start_generation(5, 8)
  visit(fn(i) {
    c.get(6)
    c.mem(0x29, 0, 8 * i)
    c.set(10 + i)
  })
  if returning {
    c.get(6)
    c.get(7)
    c.op(0x7c)
    c.mem(0x29, 0, 0)
    c.set(26)
  }
  c.end_sample(word=5, generation=8)
  c.raw(b"\x45\x0d\x00")
  visit(fn(i) {
    c.get(if direct { 0 } else { 4 })
    c.get(3)
    if i != 0 {
      c.lit((4 * i).to_uint64())
      c.op(0x88)
    }
    c.raw(b"\xa7\x41\x0f\x71")
    if direct {
      c.raw(b"\xad\x42\x03\x86\x7c")
    }
    c.get(10 + i)
    c.transfer_store(direct)
  })
  if returning {
    c.transfer_slot(direct, pc=true)
    c.get(26)
    c.transfer_store(direct)
  }
  c.raw(b"\x42\x01\x0f\x0b")
}

///|
fn Code::transfer_slot(c : Code, direct : Bool, pc~ : Bool = false) -> Unit {
  c.get(if direct { 0 } else { 4 })
  if pc {
    c.with_index(0x41, @ir.PC)
  } else {
    c.get(9)
  }
  if direct {
    c.raw(b"\xad\x42\x03\x86\x7c")
  }
}

///|
fn Code::transfer_load(c : Code, direct : Bool) -> Unit {
  if direct {
    c.mem(0x29, 3, 0)
  } else {
    c.raw(b"\xfb\x0b\x02")
  }
}

///|
fn Code::transfer_store(c : Code, direct : Bool) -> Unit {
  if direct {
    c.mem(0x37, 3, 0)
  } else {
    c.raw(b"\xfb\x0e\x02")
  }
}
