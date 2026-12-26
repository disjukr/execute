// SPDX-License-Identifier: MIT

///|
/// A diagnostic build inserts one observation per stack operation into
/// the same IR used by the handler generator and the JIT. The table is
/// private to one CPU. Keys contain no guest address. Stop admitting new
/// keys after the cap, but keep counting the admitted operations.
priv struct X87Trace {
  indices : Map[UInt64, Int32]
  rows : Array[FixedArray[UInt64]]
  mut dropped : UInt64
  mut tier : Int32
  mut direct : Bool
  mut previous : UInt64
  mut next : UInt64
  mut route : Int32
  mut desc : Int32
  mut x : UInt64
  mut xh : UInt64
  mut y : UInt64
  mut yh : UInt64
}

///|
let floating : X87Trace = {
  indices: Map([]),
  rows: [],
  dropped: 0UL,
  tier: 0,
  direct: false,
  previous: 0UL,
  next: 0UL,
  route: 0,
  desc: 0,
  x: 0UL,
  xh: 0UL,
  y: 0UL,
  yh: 0UL,
}

///|
fn X87Trace::count(t : X87Trace, key : UInt64, operand : Bool) -> Unit {
  if t.indices.get(key) is Some(i) {
    t.rows[i][1] += 1UL
    return
  }
  if t.rows.length() >= 8192 {
    t.dropped += 1UL
    return
  }
  t.indices[key] = t.rows.length()
  if operand && t.route != 0 {
    t.rows.push([key, 1UL, t.desc.to_uint64(), t.x, t.xh, t.y, t.yh])
  } else {
    t.rows.push([key, 1UL])
  }
}

///|
fn X87Trace::observe(
  t : X87Trace,
  opcode : UInt64,
  control : UInt64,
  bits : UInt64,
  pc : UInt64,
  next : UInt64,
) -> Unit {
  // Discard address-mode and base-register variants on memory forms.
  let form = if (opcode & 255UL) < 192UL {
    opcode & 0x738UL
  } else {
    opcode & 0x7ffUL
  }
  let tag = (t.tier.to_uint64() << 11) | form
  let direct = (opcode & 0x800UL) != 0UL
  if (opcode & 0x1000UL) != 0UL {
    t.count(
      0x4000000000000000UL | tag | ((control & 0xf3fUL) << 13) | (bits << 25),
      false,
    )
    return
  }
  let route = if direct { 13 } else { t.route }
  let key = tag |
    ((control & 0xf3fUL) << 13) |
    ((bits & 0x27fUL) << 25) |
    (route.to_uint64() << 35)
  t.count(key, !direct)
  if t.previous != 0UL {
    let adjacent = (pc == t.next).to_uint64()
    t.count(
      0x8000000000000000UL |
      ((t.previous - 1UL) << 13) |
      tag |
      (adjacent << 26) |
      (t.direct.to_uint64() << 27) |
      (direct.to_uint64() << 28),
      false,
    )
  }
  t.direct = direct
  t.previous = tag + 1UL
  t.next = next
  t.route = 0
}

///|
#export_name("x87Count")
pub fn x87_count() -> Int32 {
  floating.rows.length()
}

///|
#export_name("x87Data")
pub fn x87_data(i : Int32, field : Int32) -> UInt64 {
  if i < 0 {
    return floating.dropped
  }
  let row = floating.rows[i]
  if field < row.length() {
    row[field]
  } else {
    0UL
  }
}
