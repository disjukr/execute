// SPDX-License-Identifier: MIT

///|
/// Per-instance counters for *outlined* moves shared by the baseline
/// compiler and live interpreter. In the ordinary adapter no globals or
/// instrumentation are emitted. Never export the previous page or stripe.
const MOVE_UNALIGNED = 10

///|
const MOVE_SPLIT = 11

///|
const MOVE_HIT = 12

///|
const MOVE_SHARED_RIGHTS = 13

///|
const MOVE_FAULT = 14

///|
const MOVE_EXECUTABLE = 15

///|
const MOVE_SAME_PAGE = 16

///|
const MOVE_SAME_STRIPE = 17

///|
const MOVE_READ_LOCK = 18

///|
const MOVE_READ_ONLY = 19

///|
const MOVE_COUNTERS = 20

///|
const SHARING = 3

///|
const FIRST_COUNTER = 4

///|
const LAST_PAGE : Int32 = FIRST_COUNTER + MOVE_COUNTERS

///|
const LAST_STRIPE : Int32 = LAST_PAGE + 1

///|
fn Code::move_globals(c : Code, bundled : Bool, engine~ : Bool = false) -> Unit {
  let globals = Code::new()
  let reserved = if engine { 0 } else if bundled { 1 } else { FIRST_COUNTER }
  globals.op(MOVE_COUNTERS + 2 + reserved)
  if !bundled {
    // Keep the same global indices as the immutable CPU imports.
    globals.raw(b"\x7f\x00\x41\x01\x0b\x7e\x00\x42\x00\x0b\x7f\x00\x41\x00\x0b")
  }
  if !engine {
    globals.raw(b"\x7f\x00\x41\x02\x0b")
  }
  for i in 0..<(MOVE_COUNTERS + 2) {
    globals.raw(b"\x7e\x01")
    globals.lit(if i < MOVE_COUNTERS { 0UL } else { 0xffffffffffffffffUL })
    globals.op(0x0b)
  }
  c.op(6)
  c.payload(globals)
}

///|
fn Code::move_exports(c : Code) -> Unit {
  for i in 0..<MOVE_COUNTERS {
    // aA..aT in the order read by PagedCpu.transfers().
    c.raw(b"\x02a")
    c.op(65 + i)
    c.with_index(3, FIRST_COUNTER + i)
  }
}

///|
fn Code::count_move(c : Code, index : Int32, condition~ : Bool = false) -> Unit {
  if condition {
    c.raw(b"\x04\x40")
  }
  c.with_index(0x23, FIRST_COUNTER + index)
  c.raw(b"\x42\x01\x7c")
  c.with_index(0x24, FIRST_COUNTER + index)
  if condition {
    c.op(0x0b)
  }
}

///|
fn Code::move_locality(c : Code) -> Unit {
  c.get(1)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.tee(6)
  c.with_index(0x23, LAST_PAGE)
  c.op(0x51)
  c.count_move(MOVE_SAME_PAGE, condition=true)
  c.get(6)
  c.with_index(0x24, LAST_PAGE)
  c.get(4)
  c.with_index(0x23, LAST_STRIPE)
  c.op(0x51)
  c.count_move(MOVE_SAME_STRIPE, condition=true)
  c.get(4)
  c.with_index(0x24, LAST_STRIPE)
}
