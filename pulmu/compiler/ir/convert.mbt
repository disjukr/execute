// SPDX-License-Identifier: MIT

///|
pub fn int32_to_double(bits : UInt64, high : Bool) -> UInt64 {
  let v = if high { bits >> 32 } else { bits }
  v.to_int().to_double().reinterpret_as_uint64()
}

///|
/// Legacy scalar conversions preserve the other XMM lanes. Conversions
/// from two doubles to two dwords clear the unused high half.
fn Step::convert(
  s : Step,
  dst : @x86.Operand,
  src : @x86.Operand,
  from : Int32,
  to : Int32,
  n : Int32,
  truncate : Bool,
) -> Unit {
  let source = fp_bytes(from) * 8
  let result = fp_bytes(to) * 8
  // Every signed dword is exactly representable as a double. Neither
  // form reads the rounding mode or raises any floating-point exception.
  if from == @fp.I32 && to == @fp.F64 && dst is Xmm(index) {
    let word = s.read(src, n * 32)
    let slot = XMM + 2 * index
    s.put(slot, s.node(Int32ToDouble(word, false)))
    if n == 2 {
      s.put(slot + 1, s.node(Int32ToDouble(word, true)))
    }
    return
  }
  let code = @fp.code(
    if truncate {
      @fp.TRUNCATE
    } else {
      @fp.COPY
    },
    from,
    from,
    to,
    sse=true,
  )
  if n == 1 {
    let a = s.read(src, source)
    let v = s.sse(code, a, a)
    if dst is Xmm(index) {
      s.put_scalar(XMM + index * 2, v, result)
    } else {
      s.write(dst, v, result)
    }
    return
  }
  guard dst is Xmm(index) else { abort("invalid vector conversion") }
  let (lo, hi) = if n * source == 128 {
    s.read_vector(src, true)
  } else {
    (s.read(src, 64), s.lit(0UL))
  }
  let out = FixedArray::make(2, s.lit(0UL))
  for i in 0..<n {
    let word = if i * source < 64 { lo } else { hi }
    let a = if source == 64 {
      word
    } else if (i & 1) == 0 {
      s.trim(word, 32)
    } else {
      s.bin(Shr, word, s.lit(32UL))
    }
    let v = s.sse(code, a, a)
    if result == 64 {
      out[i] = v
    } else if (i & 1) == 0 {
      out[i / 2] = s.trim(v, 32)
    } else {
      out[i / 2] = s.bin(Or, out[i / 2], s.bin(Shl, v, s.lit(32UL)))
    }
  }
  s.put(XMM + 2 * index, out[0])
  s.put(XMM + 2 * index + 1, out[1])
}
