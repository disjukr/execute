// SPDX-License-Identifier: MIT

///|
/// A scalar sample must be bracketed by the same free generation.
/// Exclude the saturated value: a subsequent exclusive release can
/// leave that value unchanged. For every admitted generation there is
/// room for both the ownership bit and a strictly newer release.
pub fn stable_generation(
  before : UInt64,
  after : UInt64,
) -> Bool where {
  proof_require: 0UL <= before &&
  before <= 0xffffffffffffffffUL &&
  0UL <= after &&
  after <= 0xffffffffffffffffUL,
  proof_ensure: ok => {
    ok ==
    (before == after && before % 2UL == 0UL && before < 0xfffffffffffffffeUL) &&
    (!ok || (after < before + 2UL && before + 2UL <= 0xfffffffffffffffeUL))
  },
} {
  before == after && before != 0xfffffffffffffffeUL && before % 2UL == 0UL
}
