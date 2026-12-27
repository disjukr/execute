// SPDX-License-Identifier: MIT

///|
/// An integer-only label may share a module with x87 or SIMD code.
/// Load the bank on the first label that touches it and keep the local
/// values across internal edges. The flag also guards the exit stores.
priv struct DeferredBank {
  first : Int32
  end : Int32
  entries : Array[Int32]
  mut start : Int32
  mut flag : Int32
}

///|
fn Code::plan_bank(c : Code, dirty : FixedArray[Int32]) -> Unit {
  fn populated(first : Int32, end : Int32) -> Bool {
    let mut n = 0
    for slot in first..<end {
      if dirty[slot] > 0 && !c.in_frame(slot) {
        n += 1
      }
    }
    n >= 8
  }
  let (first, end) = if populated(@ir.ST, @ir.YMM_HIGH) {
    (@ir.ST, @ir.YMM_HIGH)
  } else if populated(@ir.XMM, @ir.MXCSR) {
    (@ir.XMM, @ir.MXCSR)
  } else {
    return
  }
  // A use before any label, e.g. a specialized entry guard, must keep
  // the ordinary prologue. Zero means we already recorded this label.
  c.deferred = Some({ first, end, entries: [], start: -1, flag: -1, })
}

///|
fn Code::bank_local(c : Code, slot : Int32) -> Bool {
  let id = VALUE + slot
  id < c.locals.length() && c.locals[id] >= 0 && !c.in_frame(slot)
}

///|
/// Count real emitted references, including implicit ones in fused
/// operations. The input IR often names more slots than the emitted code.
fn Code::finish_bank(c : Code, blocks : Int32) -> Unit {
  guard c.deferred is Some(bank) else { return }
  let count = bank.entries.length()
  let mut words = 0
  for slot in bank.first..<bank.end {
    words += c.bank_local(slot).to_int()
  }
  // Save at least eight prologue loads. Keep entry checks on at most
  // a third of the labels and bound the number of duplicated loads.
  if words < 8 ||
    count == 0 ||
    bank.entries[0] < 0 ||
    count * 3 > blocks ||
    count * words > 96 {
    c.deferred = None
    return
  }
  bank.start = 0
  bank.flag = c.next_local
  c.next_local += 1
}

///|
/// Insert balanced guards after helper indices have been patched. All
/// control transfers use label depths, independent of byte offsets.
fn Code::append_body(c : Code, body : Code) -> Unit {
  let mut start = 0
  if c.deferred is Some(bank) {
    for offset in bank.entries {
      body.bytes.append(c.bytes[start:offset])
      body.get(bank.flag)
      body.raw(b"\x50\x04\x40")
      for slot in bank.first..<bank.end {
        if c.bank_local(slot) {
          body.get(FRAME)
          body.mem(0x29, 3, slot * 8)
          body.set(c.locals[VALUE + slot])
        }
      }
      body.lit(1UL)
      body.set(bank.flag)
      body.op(0x0b)
      start = offset
    }
  }
  body.bytes.append(c.bytes[start:])
}
