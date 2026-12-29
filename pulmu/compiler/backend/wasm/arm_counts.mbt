// SPDX-License-Identifier: MIT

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
/// No generation is pinned while updating these private counters.
fn Code::trip_commit(c : Code, selected : Int32) -> Unit {
  c.trip_tick(0)
  let n = c.arm_steps.length()
  guard n > 0 else { return }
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
  let info = Code::new()
  info.raw(b"\x0apulmu:arms")
  for n in lengths {
    info.op(n)
    info.op(n >> 8)
  }
  m.op(0)
  m.payload(info)
}
