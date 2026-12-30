// SPDX-License-Identifier: MIT

///|
/// The ordinary body still branches directly. A counted body charges
/// exactly one failed guard between admission and final validation.
/// The order matches the names in completionCounters.
const TRIP_CONTROL : Int32 = 0

///|
const TRIP_SPLIT : Int32 = 1

///|
const TRIP_MAPPING : Int32 = 2

///|
const TRIP_OVERLAP : Int32 = 3

///|
const TRIP_CONVERSION : Int32 = 4

///|
const TRIP_MAGNITUDE : Int32 = 5

///|
const TRIP_PATH : Int32 = 6

///|
const TRIP_BUDGET : Int32 = 7

///|
const TRIP_GENERATION : Int32 = 8

///|
const TRIP_EPOCH : Int32 = 9

///|
const TRIP_ABORTS : Int32 = 10

///|
fn Code::trip_abort(c : Code, reason : Int32, depth : Int32) -> Unit {
  if c.count_aborts {
    c.raw(b"\x04\x40")
    c.trip_tick(3 + c.arm_steps.length() + reason)
    c.with_index(0x0c, depth + 1)
    c.op(0x0b)
  } else {
    c.with_index(0x0d, depth)
  }
}

///|
/// Diagnostic cycles only. q counts complete trips. r counts trips
/// with enough budget for the shortest return, s counts those that
/// reached the final generation check. Each arm has its own counter
/// even when two return paths retire exactly the same number of steps.
fn Code::trip_tick(c : Code, index : Int32) -> Unit {
  let slot = c.imported_globals() + index
  c.with_index(0x23, slot)
  c.raw(b"\x42\x01\x7c")
  c.with_index(0x24, slot)
}

///|
/// A branch ID is tentative until all writes and registers commit.
/// The counters are private Wasm globals, updated without a call.
fn Code::trip_commit(c : Code, selected : Int32, actual : Int32) -> Unit {
  c.trip_tick(0)
  let n = c.arm_steps.length()
  guard n > 0 else { return }
  if actual >= 0 {
    // The incoming prefix can change length on every trip.
    for i, steps in c.arm_steps {
      c.get(actual)
      c.lit(steps.to_uint64())
      c.raw(b"\x51\x04\x40")
      c.trip_tick(3 + i)
      c.op(0x0b)
    }
    return
  }
  c.raw(b"\x02\x40")
  for _ in 0..<n {
    c.raw(b"\x02\x40")
  }
  c.get(selected)
  c.op(0xa7)
  c.with_index(0x0e, n)
  for i in 0..<(n + 1) {
    c.uint(i)
  }
  for i in 0..<n {
    c.op(0x0b)
    c.trip_tick(3 + i)
    if i + 1 < n {
      c.with_index(0x0c, n - 1 - i)
    }
  }
  c.op(0x0b)
}

///|
fn Code::export_arms(m : Code, lengths : Array[Int32], first : Int32) -> Unit {
  if lengths.is_empty() {
    return
  }
  m.raw(b"\x01r\x03")
  m.op(first + 1)
  m.raw(b"\x01s\x03")
  m.op(first + 2)
  for i in 0..<lengths.length() {
    m.op(1)
    m.op(65 + i)
    m.op(3)
    m.op(first + 3 + i)
  }
  for i in 0..<TRIP_ABORTS {
    m.op(1)
    m.op(48 + i)
    m.op(3)
    m.op(first + 3 + lengths.length() + i)
  }
  let info = Code::new()
  info.raw(b"\x0apulmu:arms")
  for n in lengths {
    info.op(n)
    info.op(n >> 8)
  }
  m.op(0)
  m.payload(info)
}
