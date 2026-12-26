// SPDX-License-Identifier: MIT

///|
/// Builders use incoming slots as immutable operands. Look through a
/// pending write when a single instruction changes TOP as well as ST(i).
fn Step::current(s : Step, slot : Int32) -> Int32 {
  for (i, value) in s.writes {
    if i == slot {
      return value
    }
  }
  slot
}

///|
fn Step::top(s : Step) -> Int32 {
  s.trim(s.bin(Shr, s.current(FSW), s.lit(11UL)), 3)
}

///|
/// Registers are kept in logical order. Rotate references including the
/// old contents of a popped register, as seen by FXSAVE. The architectural
/// tag word indexes physical registers and therefore does not rotate.
fn Step::rotate_stack(s : Step, amount : Int32) -> Unit {
  let top = s.trim(s.bin(Add, s.top(), s.lit((amount & 7).to_uint64())), 3)
  s.put(
    FSW,
    s.bin(
      Or,
      s.bin(And, s.current(FSW), s.lit(0xc7ffUL)),
      s.bin(Shl, top, s.lit(11UL)),
    ),
  )
  let values = FixedArray::makei(16, i => {
    s.current(ST + ((i + amount * 2) & 15))
  })
  for i, v in values {
    s.put(ST + i, v)
  }
}

///|
fn Step::tag(s : Step, i : Int32, value : Int32) -> Unit {
  let physical = s.trim(s.bin(Add, s.top(), s.lit(i.to_uint64())), 3)
  let pos = s.bin(Shl, physical, s.lit(1UL))
  let clear = s.bin(Xor, s.lit(65535UL), s.bin(Shl, s.lit(3UL), pos))
  let old = s.bin(And, s.current(FTW), clear)
  s.put(FTW, s.bin(Or, old, s.bin(Shl, value, pos)))
}

///|
fn Step::classify(s : Step, sig : Int32, high : Int32) -> Int32 {
  let e = s.trim(high, 15)
  let zero = s.lit(0UL)
  let empty_exp = s.bin(Eq, e, zero)
  // FLD m80fp copies unsupported encodings verbatim. A nonzero
  // exponent without the explicit integer bit is a special tag too.
  let abnormal = s.bin(
    Or,
    s.bin(Eq, s.bit(sig, 63), zero),
    s.bin(Or, empty_exp, s.bin(Eq, e, s.lit(32767UL))),
  )
  let v = s.node(Select(abnormal, s.lit(2UL), zero))
  s.node(Select(s.bin(And, empty_exp, s.bin(Eq, sig, zero)), s.lit(1UL), v))
}

///|
/// FXAM uses the physical empty tag and the actual ST(0) encoding.
/// C1 carries the sign independently of the C3:C2:C0 classification.
fn Step::fp_examine(s : Step) -> Unit {
  let pos = s.bin(Shl, s.top(), s.lit(1UL))
  let empty = s.bin(Eq, s.trim(s.bin(Shr, FTW, pos), 2), s.lit(3UL))
  let exponent = s.trim(ST + 1, 15)
  let fraction = s.trim(ST, 63)
  let special = s.node(Select(fraction, s.lit(0x0100UL), s.lit(0x0500UL)))
  let normal = s.node(
    Select(s.bin(Eq, exponent, s.lit(0x7fffUL)), special, s.lit(0x0400UL)),
  )
  let nonzero_exp = s.node(Select(s.bit(ST, 63), normal, s.lit(0UL)))
  let zero_exp = s.node(Select(ST, s.lit(0x4400UL), s.lit(0x4000UL)))
  let kind = s.node(
    Select(
      empty,
      s.lit(0x4100UL),
      s.node(Select(exponent, nonzero_exp, zero_exp)),
    ),
  )
  let sign = s.bin(Shl, s.bit(ST + 1, 15), s.lit(9UL))
  s.put(FSW, s.bin(Or, s.bin(And, FSW, s.lit(0xb8ffUL)), s.bin(Or, kind, sign)))
}

///|
fn Step::st_write(s : Step, i : Int32, sig : Int32, high : Int32) -> Unit {
  s.put(ST + i * 2, sig)
  s.put(ST + i * 2 + 1, high)
  s.tag(i, s.classify(sig, high))
}

///|
fn Step::st_pop(s : Step, n : Int32) -> Unit {
  if n == 0 {
    return
  }
  for i in 0..<n {
    s.tag(i, s.lit(3UL))
  }
  s.rotate_stack(n)
}

///|
/// A physical tag of 11 names an empty register. Use the incoming TOP
/// here, even for operations which will push, pop, or exchange slots.
fn Step::st_empty(s : Step, index : Int32) -> Int32 {
  let offset = s.bin(Shr, FSW, s.lit(10UL))
  let bit = if index == 0 {
    offset
  } else {
    s.bin(Add, offset, s.lit((2 * index).to_uint64()))
  }
  let pos = s.bin(And, bit, s.lit(14UL))
  s.bin(Eq, s.trim(s.bin(Shr, FTW, pos), 2), s.lit(3UL))
}

///|
fn Step::st_missing(s : Step, dest : Int32, arg : @x86.FloatArg) -> Int32 {
  let first = s.st_empty(dest)
  if arg is Stack(i) && i != dest {
    s.bin(Or, first, s.st_empty(i))
  } else {
    first
  }
}

///|
fn Step::st_result(
  s : Step,
  i : Int32,
  invalid : Int32,
  lo : Int32,
  hi : Int32,
) -> Unit {
  s.st_write(
    i,
    s.node(Select(invalid, s.lit(0xc000000000000000UL), lo)),
    s.node(Select(invalid, s.lit(0xffffUL), hi)),
  )
}

///|
/// Only the diagnostic compiler and handler generator enable this at
/// build time. Returning the status keeps the event in SSA order, even
/// across a fused run which overwrites FIP and FOP several times.
pub const OBSERVE_X87 = 1024

///|
let observe_x87 : Ref[Bool] = Ref(false)

///|
pub fn enable_x87_observation() -> Unit {
  observe_x87.val = true
}

///|
pub fn x87_observation() -> Bool {
  observe_x87.val
}

///|
fn Step::observe_status(s : Step, bits : Int32) -> Unit {
  s.put(
    FSW,
    s.node(
      Assist(
        OBSERVE_X87,
        s.current(FSW),
        s.current(FOP),
        FCW,
        bits,
        s.current(FIP),
        s.code_address(s.next),
      ),
    ),
  )
}

///|
/// Unmasked pre-computation errors leave the entire destination,
/// including TOP, tags and the old contents of popped slots, intact.
/// A later waiting instruction delivers the exception. Stores can
/// also be suppressed by unmasked range exceptions.
fn Step::fp_status(
  s : Step,
  bits : Int32,
  compare~ : Bool = false,
  suppress~ : Int32 = 7,
  observe~ : Bool = true,
) -> Unit {
  let keep = if compare { 0xb8ffUL } else { 0xfdffUL }
  let value = s.bin(Or, s.bin(And, s.current(FSW), s.lit(keep)), bits)
  let pending = s.bin(And, s.trim(value, 6), s.bin(Xor, s.lit(63UL), FCW))
  s.put(FSW, s.node(Select(pending, s.bin(Or, value, s.lit(0x8080UL)), value)))
  if observe && observe_x87.val {
    s.observe_status(bits)
  }
  let failed = s.bin(And, pending, s.lit(suppress.to_uint64()))
  let writes = s.writes.filter(w => {
    let slot = w.0
    slot is (FIP | FOP | FDP | FSW) || (slot >= CF && slot <= OF)
  })
  writes.push((PC, s.code_address(s.next)))
  ignore(s.node(CommitIf(failed, writes)))
}

///|
fn Step::fp_wait(s : Step) -> Unit {
  let pending = s.bin(And, s.trim(FSW, 6), s.bin(Xor, s.lit(63UL), FCW))
  ignore(s.node(TrapIf(pending, 21)))
}

///|
fn Step::fp_clear(s : Step) -> Unit {
  s.put(FSW, s.bin(And, FSW, s.lit(0x7f00UL)))
}

///|
fn Step::fp_initialize(s : Step) -> Unit {
  s.put(FCW, s.lit(0x037fUL))
  s.put(FTW, s.lit(0xffffUL))
  for slot in [FSW, FIP, FDP, FOP] {
    s.put(slot, s.lit(0UL))
  }
}

///|
/// MM registers name physical slots. Undo the logical rotation before
/// entering MMX mode, preserving every untouched exponent and fraction.
fn Step::enter_mmx(s : Step) -> Unit {
  let mut v = FixedArray::makei(16, i => ST + i)
  for k in 0..<3 {
    let shifted = s.bit(FSW, 11 + k)
    let stride = 2 << k
    v = FixedArray::makei(16, i => {
      s.node(Select(shifted, v[(i - stride) & 15], v[i]))
    })
  }
  for i, value in v {
    s.put(ST + i, value)
  }
  s.put(FTW, s.lit(0UL))
  s.put(FSW, s.bin(And, FSW, s.lit(0xc7ffUL)))
}
