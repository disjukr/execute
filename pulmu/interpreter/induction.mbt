// SPDX-License-Identifier: MIT

///|
/// Each iteration adds a constant or an invariant register (possibly
/// negated). The counter itself is also allowed as an arithmetic series.
priv struct Increment {
  dst : Int32
  src : Int32
  scale : UInt64
  mask : UInt64
}

///|
priv struct Induction {
  counter : Int32
  mask : UInt64
  changes : Array[Increment]
}

///|
/// Only consider a complete self-loop ending in DEC/SUB 1 or ADD -1
/// and JNZ. No memory, events or flag readers may occur in the body.
/// Reject changing sources, including a destination read before its
/// first write. Multiple additions to one slot must use the same width.
fn induction(steps : Array[Action]) -> Induction? {
  let (counter, width) = match steps.last() {
    Some(Unary(Dec, dst, w)) | Some(AluImm(Sub, dst, 1UL, w)) => (dst, w)
    Some(AluImm(Add, dst, n, w)) if (n & @ir.mask(w)) == @ir.mask(w) => (dst, w)
    _ => return None
  }
  guard width >= 32 else { return None }
  let mut written = 0
  let mut wide = 0
  let mut inputs = 0
  let changes = []
  for i in 0..<(steps.length() - 1) {
    let (dst, src, scale, bits) = match steps[i] {
      Nop => continue
      Unary(Inc, d, w) => (d, -1, 1UL, w)
      Unary(Dec, d, w) => (d, -1, 0UL - 1UL, w)
      AluImm(Add, d, n, w) => (d, -1, n, w)
      AluImm(Sub, d, n, w) => (d, -1, 0UL - n, w)
      AluReg(Add, d, s, w) => (d, s, 1UL, w)
      AluReg(Sub, d, s, w) => (d, s, 0UL - 1UL, w)
      _ => return None
    }
    guard dst != counter && bits >= 32 else { return None }
    let bit = 1 << dst
    if (written & bit) != 0 && ((wide & bit) != 0) != (bits == 64) {
      return None
    }
    written = written | bit
    if bits == 64 {
      wide = wide | bit
    }
    if src == counter {
      // A 32-bit counter may still have nonzero high bits on entry.
      if bits > width {
        return None
      }
    } else if src >= 0 {
      inputs = inputs | (1 << src)
    }
    guard (written & inputs) == 0 else { return None }
    changes.push({ dst, src, scale, mask: @ir.mask(bits), })
  }
  Some({ counter, mask: @ir.mask(width), changes, })
}

///|
/// Summarize whole iterations up to the budget or promotion boundary.
/// Always leave the last one to replay, which reconstructs all flags
/// including the carry preserved by DEC. INC and DEC alone preserve
/// the incoming carry throughout the loop.
fn Induction::skip(
  self : Induction,
  v : FixedArray[UInt64],
  limit : UInt64,
) -> UInt64 {
  let start = v[self.counter] & self.mask
  let count = if start < limit { start } else { limit }
  guard count > 1UL else { return 0UL }
  let n = count - 1UL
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
      v[change.src] * n
    }
    let dst = change.dst
    v[dst] = (v[dst] + sum * change.scale) & change.mask
  }
  v[self.counter] = start - n
  n
}
