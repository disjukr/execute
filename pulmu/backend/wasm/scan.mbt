// SPDX-License-Identifier: MIT

///|
/// The first load has already translated the address and acquired the
/// relevant stripe. A single v128 cannot span pages in this fast path.
/// Reserve one scalar iteration in the very same mapping for all flags,
/// including those visible on a budget exit or a later page fault.
fn Code::scan(
  c : Code,
  scan : @optimize.Scan,
  ptr : Int32,
  count : Int32,
) -> Unit {
  let skip = @bounds.scan_skip(scan.width)
  c.get(BUDGET)
  c.get(RETIRED)
  c.op(0x7d)
  c.lit((count * (skip + 1)).to_uint64())
  c.op(0x5a)
  c.crosses(ptr, 16)
  c.raw(b"\x45\x71\x04\x40")
  c.value(ptr)
  c.raw(b"\xfd\x00\x00\x00")
  c.with_index(
    0xfd,
    match scan.width {
      1 => 99
      2 => 131
      4 => 163
      _ => 195
    },
  )
  c.raw(b"\x04\x40")
  if c.shared {
    c.release()
  }
  c.value(scan.index)
  c.lit(scan.increment * skip.to_uint64())
  c.op(0x7c)
  c.set(VALUE + scan.index)
  c.retire(count * skip)
  // Two vector guards and the fused-fragment budget guard enclose us.
  c.raw(b"\x0c\x03\x0b\x0b")
}
