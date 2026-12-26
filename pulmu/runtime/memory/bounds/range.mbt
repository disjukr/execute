// SPDX-License-Identifier: MIT

///|
/// The contract uses mathematical endpoints. At run time each subtraction
/// is guarded so a wrapping integer cannot turn a bad range into a hit.
#inline
pub fn contains(
  base : UInt64,
  size : UInt64,
  address : UInt64,
  width : UInt64,
) -> Bool where {
  proof_require: base >= 0UL &&
  size >= 0UL &&
  address >= 0UL &&
  width > 0UL &&
  width <= 0xffffffffffffffffUL,
  proof_ensure: ok => {
    ok ==
    (
      base <= address &&
      address + width <= base + size &&
      address + width - 1UL <= 0xffffffffffffffffUL
    )
  },
} {
  address >= base &&
  width <= size &&
  address - base <= size - width &&
  address <= 0xffffffffffffffffUL - (width - 1UL)
}

///|
/// Split an access into a prefix on this page and a possible suffix on
/// the following page. The returned prefix is always nonempty.
pub fn first_span(
  offset : Int32,
  width : Int32,
) -> Int32 where {
  proof_require: 0 <= offset && offset < 4096 && 0 < width && width <= 4096,
  proof_ensure: n => {
    0 < n &&
    n <= width &&
    offset + n <= 4096 &&
    (n == width || offset + n == 4096) &&
    0 <= width - n &&
    width - n < 4096
  },
} {
  let left = 4096 - offset
  if left < width {
    left
  } else {
    width
  }
}

///|
/// A bound on the last possible start is enough to omit the split
/// path for every smaller offset. This does not establish permission.
pub fn within_page(
  upper : Int32,
  width : Int32,
) -> Bool where {
  proof_require: upper >= 0 && upper < 4096 && width > 0 && width <= 4096,
  proof_ensure: fits => fits == (upper + width <= 4096),
} {
  upper <= 4096 - width
}
