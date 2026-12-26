// SPDX-License-Identifier: MIT

///|
/// The first load has already translated the address. A single v128
/// cannot span pages in this fast path.
/// Reserve one scalar iteration in the very same mapping for all flags,
/// including those visible on a budget exit or a later page fault.
fn Code::scan(
  c : Code,
  scan : @optimize.Scan,
  ptr : Int32,
  count : Int32,
) -> Unit {
  let skip = @bounds.scan_skip(scan.width)
  let count = match scan.search {
    Some(UntilZero(_)) => 6
    Some(Counted(_, _) | IndexedZero(_)) => 5
    None => count
  }
  let sample = c.short_access && c.versioned
  if sample {
    c.publish_word()
  }
  c.get(FUEL)
  c.lit((count * (skip + 1)).to_uint64())
  c.op(0x5a)
  c.crosses(ptr, 16)
  c.raw(b"\x45\x71")
  // A full vector must fit even if the candidate is the first lane.
  // A wrapped count of zero still runs one scalar comparison.
  match scan.search {
    Some(Counted(remaining, _)) => {
      c.value(remaining)
      c.lit((skip + 1).to_uint64())
      c.raw(b"\x5a\x71")
    }
    Some(IndexedZero(limit)) => {
      c.value(limit)
      c.value(scan.index)
      c.op(0x7d)
      c.lit((skip + 1).to_uint64())
      c.raw(b"\x5a\x71")
    }
    _ => ()
  }
  c.raw(b"\x04\x40")
  if sample {
    c.begin_sample(ptr)
  }
  c.value(ptr)
  // A counted search treats embedded zeroes as ordinary data.
  // Reserve the last lane so the scalar step can set flags.
  c.raw(b"\xfd\x00\x00\x00")
  fn splat(reg : Int32) -> Unit {
    c.value(reg)
    c.op(0xa7)
    c.with_index(0xfd, if scan.width == 1 { 15 } else { 16 })
  }
  if scan.search is Some(Counted(_, Some(needle))) {
    splat(needle)
  } else {
    if scan.search is Some(UntilZero(_)) {
      c.tee(VECTOR)
    }
    c.raw(b"\x41\x00\xfd\x0f")
  }
  let eq = match scan.width {
    1 => 35
    2 => 45
    4 => 55
    _ => 214
  }
  c.with_index(0xfd, eq)
  if scan.search is Some(UntilZero(needle)) {
    c.get(VECTOR)
    splat(needle)
    c.with_index(0xfd, eq)
    c.raw(b"\xfd\x50")
  }
  c.raw(b"\xfd\x64")
  c.with_index(0x41, 1 << (skip * scan.width))
  c.raw(b"\x72\x68")
  if scan.width != 1 {
    c.with_index(0x41, scan.width)
    c.op(0x6e)
  }
  c.op(0xad)
  c.tee(ITERATIONS)
  c.raw(b"\x50\x45")
  if sample {
    c.end_sample()
    c.op(0x71)
  }
  c.raw(b"\x04\x40")
  if c.shared && !sample && scan.search is None {
    c.release()
  }
  c.value(scan.index)
  c.get(ITERATIONS)
  c.lit(scan.increment)
  c.raw(b"\x7e\x7c")
  c.set(VALUE + scan.index)
  if scan.search is Some(Counted(remaining, _)) {
    c.value(remaining)
    c.get(ITERATIONS)
    c.op(0x7d)
    c.set(VALUE + remaining)
  }
  c.get(FUEL)
  c.get(ITERATIONS)
  c.lit(count.to_uint64())
  c.raw(b"\x7e\x7d")
  c.set(FUEL)
  if scan.search is Some(_) {
    // The cursor may count elements. Move the translated pointer
    // in bytes, keeping the candidate in the current mapping.
    c.value(ptr)
    c.get(ITERATIONS)
    c.lit(scan.width.to_uint64())
    c.raw(b"\x7e\x7c")
    c.set(c.slot(ptr))
  } else {
    // Tier 1's budget guard ends before the fragment. Tier 2 wraps it.
    c.with_index(0x0c, if c.short_access { 2 } else { 3 })
  }
  c.raw(b"\x0b\x0b")
}
