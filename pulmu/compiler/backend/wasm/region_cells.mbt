// SPDX-License-Identifier: MIT

///|
/// The high bits of the first mask byte carry the permutation needed
/// on exit. In each byte bit 0 denotes a pending word, bit 1 a prior
/// full-width assignment. A newer word always wins. Both bits zero
/// means this cell's exact entry image is still in the CPU frame.
priv struct Cells {
  mut height : Int32
  mut inputs : Int32
  mut written : UInt64
  mut shifted : Bool
  defer_tags : Bool
  wide : Bool
  accumulators : Int32
  guard_once : Bool
}

///|
fn Code::wide_cells(c : Code) -> Bool {
  c.cells is Some({ wide: true, .. })
}

///|
const CELL_SHIFT = 0x70UL

///|
fn Code::cell(c : Code, i : Int32) -> Int32 {
  match c.cells {
    Some(homes) => (i - homes.height) & 7
    None => i
  }
}

///|
/// The main and each partial-store exit are relative to the same
/// group entry. A fault before the first commit changes nothing.
fn Code::commit_cells(
  c : Code,
  homes : Cells,
  delta : Int32,
  words : UInt64,
  full : UInt64,
) -> Unit {
  let writes = words | (full << 1)
  homes.written = homes.written | writes
  let shift = (delta & 7) != 0
  homes.shifted = homes.shifted || shift
  let clear = if shift { full | CELL_SHIFT } else { full }
  let set = if shift {
    writes | (((homes.height + delta) & 7).to_uint64() << 4)
  } else {
    writes
  }
  c.get(FP_PENDING)
  if clear != 0UL {
    c.lit(clear.lnot())
    c.op(0x83)
  }
  if set != 0UL {
    c.lit(set)
    c.op(0x84)
  }
  c.set(FP_PENDING)
}

///|
/// First publish the modified cells in entry order. Popped cells
/// survive and so do the old bits of every unwritten empty cell.
/// Reads of the local used to expand a captured word do not need
/// inputs in the prologue. Only a raw source needs the entry pair.
fn Code::save_cells(c : Code, homes : Cells) -> Unit {
  for i in 0..<8 {
    let slot = @ir.ST + i * 2
    let word = 1UL << (i * 8)
    let live = homes.written & (word * 3UL)
    if live != 0UL {
      c.get(FP_PENDING)
      c.lit(live)
      c.raw(b"\x83\x50\x45\x04\x40")
      if (live & word) != 0UL {
        if live != word {
          c.get(FP_PENDING)
          c.lit(word)
          c.raw(b"\x83\x50\x45\x04\x40")
        }
        c.get(VALUE + slot)
        c.set(c.slot(FP_BITS))
        c.fp_expand(VALUE + slot, c.slot(FP_BITS), homes.wide)
        if live != word {
          c.op(0x0b)
        }
      }
      if (homes.accumulators & (1 << (2 * i))) != 0 {
        // This cell is occupied and has actually been written. The
        // expanded significand distinguishes both zeros from normals.
        c.fp_tag(i, VALUE + slot)
      }
      c.save(slot, VALUE + slot)
      c.save(slot + 1, VALUE + slot + 1)
      c.op(0x0b)
    }
    if (homes.inputs & (1 << i)) == 0 {
      c.used[slot] = false
      c.used[slot + 1] = false
    }
  }
  if !homes.shifted {
    return
  }
  // The frequent balanced exit needs no shuffle. For a cut between
  // pushes and pops, read all eight pairs before overwriting any of
  // them. Only the CPU's own private frame is accessed here.
  c.get(FP_PENDING)
  c.lit(CELL_SHIFT)
  c.op(0x83)
  c.tee(c.slot(FP_TEMP))
  c.raw(b"\x50\x45\x04\x40")
  for i in 0..<8 {
    c.get(FRAME)
    c.get(c.slot(FP_TEMP))
    if i != 0 {
      c.lit((i * 16).to_uint64())
      c.op(0x7c)
      c.lit(CELL_SHIFT)
      c.op(0x83)
    }
    c.op(0x7c)
    c.get(FRAME)
    c.op(0xfd)
    c.mem(0, 3, @ir.ST * 8 + 16 * i)
  }
  for _ in 0..<8 {
    c.op(0xfd)
    c.mem(11, 3, @ir.ST * 8)
  }
  if homes.defer_tags {
    c.restore_tags()
  }
  c.op(0x0b)
}

///|
/// Only a cut with a nonempty local stack reaches this loop. The
/// preceding shuffle put its new logical ST(0..depth) images first.
/// Their original physical tags were all proved empty (11). Toggle
/// 11 for a normal value and 10 for either signed zero. The fast
/// expression guards exclude all other representations. The remaining
/// physical cells, including holes in the caller's stack, are intact.
fn Code::restore_tags(c : Code) -> Unit {
  let bytes = c.slot(FP_TEMP)
  let offset = c.slot(FP_BITS)
  c.lit(0UL)
  c.set(offset)
  c.raw(b"\x03\x40")
  c.value(@ir.FTW)
  c.lit(3UL)
  c.get(FRAME)
  c.get(offset)
  c.op(0x7c)
  c.mem(0x29, 3, @ir.ST * 8)
  c.raw(b"\x50\xad\x7d")
  c.value(@ir.FSW)
  c.raw(b"\x42\x0a\x88")
  c.get(offset)
  c.raw(b"\x42\x03\x88\x7c\x42\x0e\x83\x86\x85")
  c.set(VALUE + @ir.FTW)
  c.get(offset)
  c.lit(16UL)
  c.op(0x7c)
  c.tee(offset)
  c.get(bytes)
  c.raw(b"\x54\x0d\x00\x0b")
}
