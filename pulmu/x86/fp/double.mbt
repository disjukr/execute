// SPDX-License-Identifier: MIT

///|
/// Only finite, normal binary64 operands and signed zeros with an
/// exact encoding qualify. Never round a register or take a denormal
/// memory operand without reporting its exception to the caller.
fn double_input(kind : Int32, lo : UInt64, hi : UInt64) -> UInt64 {
  match kind {
    EXT => {
      let e = hi.to_int() & 32767
      let sign = (hi & 0x8000UL) << 48
      if e == 0 && lo == 0UL {
        return sign
      }
      if e < 15361 || e > 17406 || lo < TOP || (lo & 2047UL) != 0UL {
        return 0xffffffffffffffffUL
      }
      sign | ((e - 15360).to_uint64() << 52) | ((lo ^ TOP) >> 11)
    }
    F64 =>
      if normal_or_zero64(lo & 0x7fffffffffffffffUL) {
        lo
      } else {
        0xffffffffffffffffUL
      }
    F32 => {
      let bits = single_input(F32, lo, hi)
      if bits == -1 {
        return 0xffffffffffffffffUL
      }
      @float.Float::reinterpret_from_int(bits)
      .to_double()
      .reinterpret_as_uint64()
    }
    I32 => lo.to_int().to_double().reinterpret_as_uint64()
    I16 => (lo.to_int() << 16 >> 16).to_double().reinterpret_as_uint64()
    _ => 0xffffffffffffffffUL
  }
}
