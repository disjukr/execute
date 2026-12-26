// SPDX-License-Identifier: MIT

///|
/// Each iteration adds a constant or an invariant register (possibly
/// negated). The counter itself is also allowed as an arithmetic series.
pub(all) struct Increment {
  dst : Int32
  src : Int32
  scale : UInt64
  mask : UInt64
}

///|
pub(all) struct Induction {
  counter : Int32
  mask : UInt64
  changes : Array[Increment]
}

///|
/// Both the interpreter and the compiler supply changes in program
/// order, excluding the unit decrement and final JNZ. A change may
/// depend on an invariant register or on the decreasing counter.
/// Reject cyclic dependencies and changing operand widths.
pub fn Induction::new(
  counter : Int32,
  width : Int32,
  changes : Array[Increment],
) -> Induction? {
  guard counter >= 0 && counter < PC && width is (32 | 64) else { return None }
  let mut written = 0
  let mut wide = 0
  let mut inputs = 0
  for change in changes {
    let dst = change.dst
    let src = change.src
    let full = change.mask == mask(64)
    guard dst >= 0 &&
      dst < PC &&
      dst != counter &&
      src >= -1 &&
      src < PC &&
      (full || change.mask == mask(32)) else {
      return None
    }
    let bit = 1 << dst
    if (written & bit) != 0 && ((wide & bit) != 0) != full {
      return None
    }
    written = written | bit
    if full {
      wide = wide | bit
    }
    if src == counter {
      // A 32-bit counter may still have nonzero high bits on entry.
      if full && width == 32 {
        return None
      }
    } else if src >= 0 {
      inputs = inputs | (1 << src)
    }
    guard (written & inputs) == 0 else { return None }
  }
  Some({ counter, mask: mask(width), changes, })
}

///|
/// Summarize whole iterations up to the budget or promotion boundary.
/// Always leave the last one to replay, which reconstructs all flags
/// including the carry preserved by DEC. INC and DEC alone preserve
/// the incoming carry throughout the loop.
pub fn Induction::skip(
  self : Induction,
  v : FixedArray[UInt64],
  limit : UInt64,
) -> UInt64 {
  self.fold_prefix(limit, i => v[i], (i, x) => v[i] = x)
}

///|
/// Only the proven register inputs and destinations are needed, whether
/// they live in the reference array or the current Memory64 frame.
#inline
pub fn Induction::fold_prefix(
  self : Induction,
  limit : UInt64,
  read : (Int32) -> UInt64,
  write : (Int32, UInt64) -> Unit,
) -> UInt64 {
  let start = read(self.counter) & self.mask
  let n = @bounds.induction_prefix(start, limit)
  guard n != 0UL else { return 0UL }
  for change in self.changes {
    let sum = if change.src < 0 {
      n
    } else if change.src == self.counter {
      // Divide the even factor before multiplying modulo 2^64.
      let drop = if (n & 1UL) == 0UL {
        (n >> 1) * (n - 1UL)
      } else {
        n * ((n - 1UL) >> 1)
      }
      start * n - drop
    } else {
      read(change.src) * n
    }
    let dst = change.dst
    write(dst, (read(dst) + sum * change.scale) & change.mask)
  }
  write(self.counter, start - n)
  n
}
