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
  // A NaN outranks a denormal operand. With DAZ, either sign of
  // a subnormal compares as zero and cannot raise DE.
  let one = s.lit(1UL)
  let limit = s.lit(if w == 32 { 0x007fffffUL } else { 0x000fffffffffffffUL })
  fn subnormal(v : Int32) -> Int32 {
    s.bin(Lt, s.bin(Sub, s.trim(v, w - 1), one), limit)
  }
  let da = subnormal(a)
  let db = subnormal(b)
  let daz = s.bit(MXCSR, 6)
  let de = s.bin(
    And,
    s.bin(Or, da, db),
    s.bin(Xor, one, s.bin(Or, daz, unordered)),
  )
  let raised = s.bin(Or, invalid, s.bin(Shl, de, one))
  s.sse_status(raised)
  s.finish_sse()
  let x = s.node(Select(s.bin(And, da, daz), s.lit(0UL), a))
  let y = s.node(Select(s.bin(And, db, daz), s.lit(0UL), b))
  s.put(PF, unordered)
  s.put(ZF, s.bin(Or, unordered, s.node(FloatBinary(Predicate(0), w, x, y))))
  s.put(CF, s.bin(Or, unordered, s.node(FloatBinary(Predicate(1), w, x, y))))
  for f in [OF, AF, SF] {
    s.put(f, s.lit(0UL))
  }
}

///|
/// RCP and RSQRT permit an approximation. Use f32 division and square
/// root for normal inputs, independently of MXCSR rounding and exception
/// flags. Select exceptional results from the original lane bits so the
/// host's NaN payload and subnormal behaviour cannot affect the result.
fn Step::reciprocal(s : Step, b : Int32, root : Bool) -> Int32 {
  let inf = s.lit(0x7f800000UL)
  let abs = s.trim(b, 31)
  let sign = s.bin(And, b, s.lit(0x80000000UL))
  let tiny = s.bin(Lt, abs, s.lit(0x00800000UL))
  let denom = if root { s.node(FloatBinary(FSqrt, 32, b, b)) } else { b }
  let reciprocal = s.node(FloatBinary(FDiv, 32, s.lit(0x3f800000UL), denom))
  let normal = if root {
    s.node(Select(sign, s.lit(0xffc00000UL), reciprocal))
  } else {
    // The reciprocal of a magnitude greater than 2^126 underflows.
    s.node(Select(s.bin(Lt, s.lit(0x7e800000UL), abs), sign, reciprocal))
  }
  let result = s.node(Select(tiny, s.bin(Or, sign, inf), normal))
  let quiet = s.bin(Or, b, s.lit(0x00400000UL))
  s.node(Select(s.bin(Lt, inf, abs), quiet, result))
}

///|
#inline
fn float_action(op : @x86.FloatOp) -> Int32? {
  match op {
    FAdd => Some(@fp.ADD)
    FSub => Some(@fp.SUB)
    FMul => Some(@fp.MUL)
    FDiv => Some(@fp.DIV)
    FSqrt => Some(@fp.SQRT)
    _ => None
  }
}

///|
#inline
pub fn packed_arithmetic(op : @x86.FloatOp, w : Int32) -> Int32? {
  if w == 32 {
    float_action(op)
  } else {
    None
  }
}

///|
/// The decoder and the lifter use the same descriptor and MXCSR rules.
/// Min/max, predicates and approximate reciprocals have separate lowering.
#inline
pub fn scalar_arithmetic(op : @x86.FloatOp, w : Int32) -> Int32? {
  guard float_action(op) is Some(action) else { return None }
  let kind = if w == 32 { @fp.F32 } else { @fp.F64 }
  Some(@fp.code(action, kind, kind, kind, sse=true))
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
    FRcp | FRsqrt => s.reciprocal(b, op == FRsqrt)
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
    _ =>
      s.sse(
        scalar_arithmetic(op, w).unwrap(),
        if op == FSqrt {
          b
        } else {
          a
        },
        b,
      )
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
  s.float_halves(op, w, slot, slot, lo, hi)
}

///|
fn Step::float_halves(
  s : Step,
  op : @x86.FloatOp,
  w : Int32,
  slot : Int32,
  left : Int32,
  lo : Int32,
  hi : Int32,
) -> Unit {
  if packed_arithmetic(op, w) is Some(action) {
    let a = if op == FSqrt { lo } else { left }
    let ah = if op == FSqrt { hi } else { left + 1 }
    let flags = s.node(Float4(action, a, ah, lo, hi, MXCSR))
    s.put(slot, s.node(Float4Half(flags, false)))
    s.put(slot + 1, s.node(Float4Half(flags, true)))
    s.sse_status(flags)
    return
  }
  for i, b in [lo, hi] {
    let a = left + i
    if w == 64 {
      s.put(slot + i, s.float_lane(op, w, a, b))
    } else {
      let shift = s.lit(32UL)
      let x = s.float_lane(op, w, s.trim(a, w), s.trim(b, w))
      let y = s.float_lane(op, w, s.bin(Shr, a, shift), s.bin(Shr, b, shift))
      s.put(slot + i, s.bin(Or, x, s.bin(Shl, y, shift)))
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
  s.sse_status(flags)
  result
}

///|
fn Step::sse_status(s : Step, flags : Int32) -> Unit {
  for i, (slot, value) in s.writes {
    if slot == MXCSR {
      s.writes[i] = (slot, s.bin(Or, value, flags))
      return
    }
  }
  s.writes.push((MXCSR, flags))
}

///|
/// All operands are checked before any lane is evaluated. A step commits
/// atomically, so the union of *new* exceptions needs just one mask test.
/// Sticky bits from earlier instructions must never trigger that test.
fn Step::finish_sse(s : Step) -> Unit {
  for i, (slot, flags) in s.writes {
    if slot == MXCSR {
      let masks = s.bin(Shr, MXCSR, s.lit(7UL))
      let raised = s.bin(And, flags, s.bin(Xor, masks, s.lit(63UL)))
      ignore(s.node(TrapIf(raised, 19)))
      s.writes[i] = (slot, s.bin(Or, MXCSR, flags))
      return
    }
  }
}

///|
pub fn sse_integer(code : Int32) -> Bool {
  let op = code & 31
  let kind = (code >> 5) & 7
  (op == @fp.COPY || op == @fp.TRUNCATE) &&
  (kind == @fp.F32 || kind == @fp.F64) &&
  code == @fp.code(op, kind, kind, @fp.I32, sse=true)
}

///|
pub fn sse_arithmetic(code : Int32) -> Bool {
  let op = code & 31
  let kind = (code >> 11) & 7
  (kind == @fp.F32 || kind == @fp.F64) &&
  op >= @fp.ADD &&
  op <= @fp.SQRT &&
  code == @fp.code(op, kind, kind, kind, sse=true)
}

///|
/// Recognize the register-only form for compiled register chains.
/// Memory operands and square root have different inputs and must
/// not be treated as two-address operations.
pub fn Step::binary_float4(s : Step) -> (Int32, Int32, Int32)? {
  guard s.nodes
    is [
      Float4(op, a, ah, b, bh, ctrl),
      Float4Half(_, false),
      Float4Half(_, true),
      ..,
    ] &&
    op != @fp.SQRT &&
    ctrl == MXCSR &&
    a < MXCSR &&
    b < MXCSR &&
    a >= XMM &&
    b >= XMM &&
    ah == a + 1 &&
    bh == b + 1 &&
    s.writes is [(lo, _), (hi, _), (csr, _), (pc, _)] &&
    lo == a &&
    hi == ah &&
    csr == ctrl &&
    pc == PC &&
    !s.barrier &&
    !s.branches &&
    s.stores.is_empty() else {
    return None
  }
  Some((op, a, b))
}
