// SPDX-License-Identifier: MIT

///|
/// The low three predicates are the ordered equality, less-than and
/// less-or-equal primitives. All other predicates are composed in IR.
pub fn float_binary(
  op : @x86.FloatOp,
  w : Int32,
  a : UInt64,
  b : UInt64,
) -> UInt64 {
  if w == 32 {
    let x = @float.Float::reinterpret_from_int(a.to_int())
    let y = @float.Float::reinterpret_from_int(b.to_int())
    let z = match op {
      FAdd => x + y
      FSub => x - y
      FMul => x * y
      FDiv => x / y
      FSqrt => y.sqrt()
      Predicate(0) => return (x == y).to_uint64()
      Predicate(1) => return (x < y).to_uint64()
      Predicate(2) => return (x <= y).to_uint64()
      _ => abort("unlowered float operation")
    }
    z.reinterpret_as_uint().to_uint64()
  } else {
    let x = a.reinterpret_as_double()
    let y = b.reinterpret_as_double()
    let z = match op {
      FAdd => x + y
      FSub => x - y
      FMul => x * y
      FDiv => x / y
      FSqrt => y.sqrt()
      Predicate(0) => return (x == y).to_uint64()
      Predicate(1) => return (x < y).to_uint64()
      Predicate(2) => return (x <= y).to_uint64()
      _ => abort("unlowered float operation")
    }
    z.reinterpret_as_uint64()
  }
}

///|
fn Step::nan(s : Step, w : Int32, v : Int32) -> Int32 {
  let inf = s.lit(if w == 32 { 0x7f800000UL } else { 0x7ff0000000000000UL })
  s.bin(Lt, inf, s.trim(v, w - 1))
}

///|
fn Step::compare_float(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  w : Int32,
  quiet : Bool,
) -> Unit {
  let a = s.read(Xmm(dst), w)
  let b = s.read(src, w)
  let na = s.nan(w, a)
  let nb = s.nan(w, b)
  let unordered = s.bin(Or, na, nb)
  let invalid = if quiet {
    let pos = if w == 32 { 22 } else { 51 }
    let one = s.lit(1UL)
    s.bin(
      Or,
      s.bin(And, na, s.bin(Xor, one, s.bit(a, pos))),
      s.bin(And, nb, s.bin(Xor, one, s.bit(b, pos))),
    )
  } else {
    unordered
  }
  ignore(
    s.node(
      TrapIf(s.bin(And, invalid, s.bin(Xor, s.lit(1UL), s.bit(MXCSR, 7))), 19),
    ),
  )
  s.put(MXCSR, s.bin(Or, MXCSR, invalid))
  s.put(PF, unordered)
  s.put(ZF, s.bin(Or, unordered, s.node(FloatBinary(Predicate(0), w, a, b))))
  s.put(CF, s.bin(Or, unordered, s.node(FloatBinary(Predicate(1), w, a, b))))
  for f in [OF, AF, SF] {
    s.put(f, s.lit(0UL))
  }
}

///|
fn Step::float_lane(
  s : Step,
  op : @x86.FloatOp,
  w : Int32,
  a : Int32,
  b : Int32,
) -> Int32 {
  match op {
    // MIN and MAX return the second operand on equal or unordered data,
    // including a tie between positive and negative zero.
    FMin => s.node(Select(s.node(FloatBinary(Predicate(1), w, a, b)), a, b))
    FMax => s.node(Select(s.node(FloatBinary(Predicate(1), w, b, a)), a, b))
    Predicate(p) => {
      let ok = if (p & 3) == 3 {
        s.bin(Or, s.nan(w, a), s.nan(w, b))
      } else {
        s.node(FloatBinary(Predicate(p & 3), w, a, b))
      }
      let condition = if p >= 4 { s.bin(Xor, ok, s.lit(1UL)) } else { ok }
      s.node(Select(condition, s.lit(mask(w)), s.lit(0UL)))
    }
    _ => {
      let kind = if w == 32 { @fp.F32 } else { @fp.F64 }
      let action = match op {
        FAdd => @fp.ADD
        FSub => @fp.SUB
        FMul => @fp.MUL
        FDiv => @fp.DIV
        _ => @fp.SQRT
      }
      s.sse(
        @fp.code(action, kind, kind, kind, sse=true),
        if op == FSqrt {
          b
        } else {
          a
        },
        b,
      )
    }
  }
}

///|
fn Step::put_scalar(s : Step, slot : Int32, value : Int32, w : Int32) -> Unit {
  if w == 32 {
    s.put(
      slot,
      s.bin(Or, s.bin(And, slot, s.lit(mask(32).lnot())), s.trim(value, 32)),
    )
  } else {
    s.put(slot, value)
  }
}

///|
fn Step::float_math(
  s : Step,
  op : @x86.FloatOp,
  dst : Int32,
  src : @x86.Operand,
  w : Int32,
  scalar : Bool,
) -> Unit {
  let slot = XMM + 2 * dst
  if scalar {
    let result = s.float_lane(op, w, s.trim(slot, w), s.read(src, w))
    s.put_scalar(slot, result, w)
    return
  }
  let (lo, hi) = s.read_vector(src, true)
  for i, b in [lo, hi] {
    let a = slot + i
    if w == 64 {
      s.put(a, s.float_lane(op, w, a, b))
    } else {
      let shift = s.lit(32UL)
      let x = s.float_lane(op, w, s.trim(a, w), s.trim(b, w))
      let y = s.float_lane(op, w, s.bin(Shr, a, shift), s.bin(Shr, b, shift))
      s.put(a, s.bin(Or, x, s.bin(Shl, y, shift)))
    }
  }
}

///|
/// The status word is consumed immediately after the corresponding
/// calculation. Keep all lanes' sticky exceptions until the final commit.
fn Step::sse(s : Step, desc : Int32, a : Int32, b : Int32) -> Int32 {
  let zero = s.lit(0UL)
  let result = s.node(FloatEval(desc, a, zero, b, zero, MXCSR))
  let info = s.node(FloatMeta(result))
  let flags = s.bin(Shr, info, s.lit(16UL))
  let masks = s.bin(Shr, MXCSR, s.lit(7UL))
  ignore(s.node(TrapIf(s.bin(And, flags, s.bin(Xor, masks, s.lit(63UL))), 19)))
  let mut previous = MXCSR
  for (slot, value) in s.writes {
    if slot == MXCSR {
      previous = value
    }
  }
  s.put(MXCSR, s.bin(Or, previous, flags))
  result
}
