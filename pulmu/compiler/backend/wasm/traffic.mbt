// SPDX-License-Identifier: MIT

///|
/// Per-instance counters for outlined moves and nonblocking probes.
/// Trace mode controls updates. The previous page and stripe stay private.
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
const PROBE_HITS = 20

///|
const PROBE_MISSES = 23

///|
const MOVE_COUNTERS = 26

///|
const SHARING = 3

///|
const SOLE = 4

///|
const LOW_PAGES = 5

///|
const FIRST_COUNTER : Int32 = LOW_PAGES + 1

///|
const LAST_PAGE : Int32 = FIRST_COUNTER + MOVE_COUNTERS

///|
const LAST_STRIPE : Int32 = LAST_PAGE + 1

///|
const MOVE_EXCLUSIVE : Int32 = LAST_STRIPE + 1

///|
fn Code::move_globals(c : Code) -> Unit {
  let globals = Code::new()
  globals.op(MOVE_COUNTERS + 3)
  for i in 0..<(MOVE_COUNTERS + 2) {
    globals.raw(b"\x7e\x01")
    globals.lit(if i < MOVE_COUNTERS { 0UL } else { 0xffffffffffffffffUL })
    globals.op(0x0b)
  }
  // The dispatcher owns the transient mapping lease.
  globals.raw(b"\x7f\x01\x41\x00\x0b")
  c.op(6)
  c.payload(globals)
}

///|
fn Code::move_exports(c : Code) -> Unit {
  for i in 0..<MOVE_COUNTERS {
    // aA..aZ in the order read by PagedCpu.transfers().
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

///|
/// Bit 0 of the adapter trace mode requests movement counters. Body
/// sampling alone must leave the ordinary adapter and lease enabled.
fn Code::if_move_trace(c : Code) -> Unit {
  c.raw(b"\x23\x00\x41\x01\x71\x04\x40")
}

///|
/// A region or Tier 0 batch can probe an existing translation while it
/// owns a stripe. Count only usable page-aligned results as successes.
/// The counters use private Wasm globals and cannot re-enter the host.
fn Code::probe_status(c : Code, scratch : Int32) -> Unit {
  c.tee(scratch)
  c.if_move_trace()
  c.get(scratch)
  c.lit(4095UL)
  c.raw(b"\x83\x50\x04\x40")
  c.count_probe(PROBE_HITS)
  c.op(0x05)
  c.count_probe(PROBE_MISSES)
  c.raw(b"\x0b\x0b")
}

///|
fn Code::count_probe(c : Code, base : Int32) -> Unit {
  for kind in 1..<4 {
    c.get(1)
    c.lit(4095UL)
    c.op(0x83)
    c.lit(kind.to_uint64())
    c.op(0x51)
    c.count_move(base + kind - 1, condition=true)
  }
}
