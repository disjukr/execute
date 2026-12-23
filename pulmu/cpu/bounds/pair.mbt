// SPDX-License-Identifier: MIT

///|
/// Physical lock addresses have a total order, even for reverse aliases.
pub fn first_lock(
  x : UInt64,
  y : UInt64,
) -> UInt64 where {
  proof_ensure: low => low <= x && low <= y && (low == x || low == y),
} {
  if x < y {
    x
  } else {
    y
  }
}

///|
/// Equal stripes use just one acquisition. Zero can be the address of
/// the first word, but it can never be the higher of two distinct words.
pub fn next_lock(
  x : UInt64,
  y : UInt64,
  low : UInt64,
) -> UInt64 where {
  proof_require: x >= 0UL &&
  y >= 0UL &&
  low <= x &&
  low <= y &&
  (low == x || low == y),
  proof_ensure: high => {
    (x == y && high == 0UL) ||
    (
      low < high &&
      high > 0UL &&
      ((low == x && high == y) || (low == y && high == x))
    )
  },
} {
  if x == y {
    0UL
  } else if x == low {
    y
  } else {
    x
  }
}
