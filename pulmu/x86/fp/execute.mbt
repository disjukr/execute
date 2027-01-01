// SPDX-License-Identifier: MIT

///|
pub const COPY = 0

///|
pub const ADD = 1

///|
pub const SUB = 2

///|
pub const MUL = 3

///|
pub const DIV = 4

///|
pub const SQRT = 5

///|
pub const CMP = 6

///|
pub const UCMP = 7

///|
pub const TRUNCATE = 8

///|
pub const ATAN = 9

///|
pub const ROUND = 10

///|
pub const LOG = 11

///|
pub const LOG1P = 12

///|
pub const EXP2M1 = 13

///|
pub const SCALE = 14

///|
pub const SIN = 15

///|
pub const COS = 16

///|
pub const TAN = 17

///|
pub const REM = 18

///|
pub const REM_NEAREST = 19

///|
pub const EXPONENT = 20

///|
pub const SIGNIFICAND = 21

///|
/// An operation descriptor is constant in each lifted instruction.
pub fn code(
  op : Int32,
  left : Int32,
  right : Int32,
  dst : Int32,
  sse~ : Bool = false,
) -> Int32 {
  op | (left << 5) | (right << 8) | (dst << 11) | (if sse { 16384 } else { 0 })
}

///|
fn compare(x : Value, y : Value, quiet : Bool) -> Int32 {
  if x.nan() || y.nan() {
    let invalid = !quiet || x.signaling() || y.signaling()
    return 0x4500 | (if invalid { INVALID } else { 0 })
  }
  if x.exp == y.exp && x.sig == y.sig && (x.exp == ZERO || x.neg == y.neg) {
    return 0x4000
  }
  let lt = if x.neg != y.neg {
    x.neg
  } else if x.neg {
    greater_magnitude(x, y)
  } else {
    greater_magnitude(y, x)
  }
  if lt {
    0x100
  } else {
    0
  }
}

///|
fn basic_arithmetic(op : Int32, f : Format, a : Value, b : Value) -> Evaluated {
  match op {
    ADD => add(f, a, b)
    SUB => add(f, a, { ..b, neg: !b.neg, })
    MUL => multiply(f, a, b)
    DIV => divide(f, a, b)
    _ => root(f, a)
  }
}

///|
fn operation(
  op : Int32,
  f : Format,
  a : Value,
  b : Value,
  dst : Int32,
) -> Evaluated {
  if a.nan() || b.nan() {
    let selected = if a.nan() { a } else { b }
    return Evaluated::new(
      selected.quiet(),
      if a.signaling() || b.signaling() {
        INVALID
      } else {
        0
      },
    )
  }
  match op {
    ADD | SUB | MUL | DIV | SQRT => basic_arithmetic(op, f, a, b)
    LOG | LOG1P => log_product({ ..f, precision: 64, }, a, b, op == LOG1P)
    EXP2M1 => exp2m1({ ..f, precision: 64, }, a)
    REM | REM_NEAREST => {
      let result = remainder(a, b, op == REM_NEAREST)
      // The remainder is exact, but an unmasked tiny result still
      // needs a biased exponent. Quotient bits survive this exception.
      // An infinite divisor passes through ST(0) without arithmetic.
      if b.exp != SPECIAL &&
        result.value.exp != ZERO &&
        result.value.exp < 1 - f.limit &&
        (f.traps & UNDERFLOW) != 0 {
        let wrapped = convert({ ..f, precision: 64, }, result.value)
        Evaluated::new(wrapped.value, result.flags | wrapped.flags)
      } else {
        result
      }
    }
    SIN | COS | TAN => trig({ ..f, precision: 64, }, op, a)
    SCALE => scale({ ..f, precision: 64, }, a, b)
    ATAN => atan2({ ..f, precision: 64, }, a, b)
    _ =>
      if dst == EXT || dst >= I16 {
        Evaluated::new(a, 0)
      } else {
        convert(f, a)
      }
  }
}

///|
/// Return the two result words and the optional diagnostic route
/// together. A common FLD, FST or arithmetic operation must not
/// allocate a temporary tuple in the execution engine.
#valtype
pub(all) struct X87Result {
  lo : UInt64
  hi : UInt64
  route : Int32
}

///|
fn X87Result::new(lo : UInt64, hi : UInt64, route : Int32) -> X87Result {
  { lo, hi, route, }
}

///|
/// A zero route identifies stack-only work. Arithmetic helpers report
/// their actual path to the optional x87 instruction trace.
pub fn x87(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  control : UInt64,
) -> (UInt64, UInt64, Int32) {
  let { lo, hi, route, } = x87_result(desc, x, xh, y, yh, control)
  (lo, hi, route)
}

///|
pub fn x87_result(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  control : UInt64,
) -> X87Result {
  let op = desc & 31
  if op == EXPONENT || op == SIGNIFICAND {
    return extract_part(op, x, xh)
  }
  if op == COPY && ((desc >> 5) & 7) == BCD {
    return unpack_decimal(x, xh)
  }
  if op == COPY && ((desc >> 11) & 7) == BCD {
    return pack_decimal(x, xh, control)
  }
  if op == CMP || op == UCMP {
    return x87_compare(desc, x, xh, y, yh, control)
  }
  if op == TRUNCATE || (op == COPY && ((desc >> 11) & 7) >= I16) {
    return x87_integer(desc, x, xh, control)
  }
  if op == COPY {
    return x87_copy(desc, x, xh, control)
  }
  if op >= ADD && op <= SQRT {
    return x87_binary(desc, x, xh, y, yh, control)
  }
  let { lo, hi, } = precise(desc, x, xh, y, yh, control)
  X87Result::new(lo, hi, 4)
}

///|
/// The two words are returned in Wasm registers on the hot path.
/// The tuple entry point remains available to callers of apply.
#valtype
pub struct FPWords {
  lo : UInt64
  hi : UInt64
}

///|
fn FPWords::new(lo : UInt64, hi : UInt64) -> FPWords {
  { lo, hi, }
}

///|
/// Return the result bits and a second word containing the optional
/// extended exponent/sign and the exception and condition-code bits.
pub fn apply(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  control : UInt64,
) -> (UInt64, UInt64) {
  let { lo, hi, } = apply_words(desc, x, xh, y, yh, control)
  (lo, hi)
}

///|
pub fn apply_words(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  control : UInt64,
) -> FPWords {
  let op = desc & 31
  if (desc & 16384) == 0 {
    let { lo, hi, .. } = x87_result(desc, x, xh, y, yh, control)
    return FPWords::new(lo, hi)
  }
  if op >= ADD &&
    op <= SQRT &&
    desc == code(op, F32, F32, F32, sse=true) &&
    (control & 0x6000UL) == 0UL {
    let packed = nearest32(op, x.to_int(), y.to_int())
    if packed != 0xffffffffffffffffUL {
      return FPWords::new(packed & 0xffffffffUL, packed >> 32)
    }
  }
  if op >= ADD &&
    op <= SQRT &&
    desc == code(op, F64, F64, F64, sse=true) &&
    (control & 0x6000UL) == 0UL {
    let { lo: word, hi: flags, } = nearest64(op, x, y)
    if word != 0xffffffffffffffffUL {
      return FPWords::new(word, flags)
    }
  }
  if desc == code(COPY, I32, I32, F64, sse=true) {
    return FPWords::new(x.to_int().to_double().reinterpret_as_uint64(), 0UL)
  }
  if desc == code(COPY, F32, F32, F64, sse=true) {
    let magnitude = x.to_int() & 0x7fffffff
    if magnitude == 0 || (magnitude >= 0x00800000 && magnitude < 0x7f800000) {
      return FPWords::new(
        @float.Float::reinterpret_from_int(x.to_int())
        .to_double()
        .reinterpret_as_uint64(),
        0UL,
      )
    }
  }
  if desc == code(COPY, F64, F64, F32, sse=true) &&
    (control & 0x6000UL) == 0UL &&
    normal_or_zero64(x & 0x7fffffffffffffffUL) {
    let source = x.reinterpret_as_double()
    let result = @float.Float::from_double(source)
    let word = result.reinterpret_as_uint().to_uint64()
    let magnitude = word & 0x7fffffffUL
    if source == 0.0 || (magnitude > 0x00800000UL && magnitude < 0x7f800000UL) {
      return FPWords::new(
        word,
        if result.to_double() == source {
          0UL
        } else {
          INEXACT.to_uint64() << 16
        },
      )
    }
  }
  if (control & 0x6000UL) == 0UL &&
    (
      desc == code(COPY, I32, I32, F32, sse=true) ||
      (
        desc == code(COPY, I64, I64, F32, sse=true) &&
        x.to_int().to_int64().reinterpret_as_uint64() == x
      )
    ) {
    // Compare in binary64, which can represent every signed 32-bit
    // integer, including the positive endpoint rounded up by binary32.
    let source = x.to_int().to_double()
    let value = @float.Float::from_int(x.to_int())
    let status = if value.to_double() == source {
      0UL
    } else {
      INEXACT.to_uint64() << 16
    }
    return FPWords::new(value.reinterpret_as_uint().to_uint64(), status)
  }
  precise(desc, x, xh, y, yh, control)
}

///|
fn precise(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  control : UInt64,
) -> FPWords {
  let op = desc & 31
  let dst = (desc >> 11) & 7
  let sse = (desc & 16384) != 0
  let ctrl = control.to_int()
  let daz = sse && (ctrl & 64) != 0
  let { value: a, flags: fa, } = decode((desc >> 5) & 7, x, xh, daz)
  let { value: b, flags: fb, } = if op == COPY ||
    op == SQRT ||
    op == TRUNCATE ||
    op == ROUND {
    Evaluated::new(zero(false), 0)
  } else {
    decode((desc >> 8) & 7, y, yh, daz)
  }
  let f = format(dst, ctrl, sse)
  if op == CMP || op == UCMP {
    let inputs = if a.nan() || b.nan() {
      (fa | fb) & DENORMAL.lnot()
    } else {
      fa | fb
    }
    let status = compare(a, b, op == UCMP) | inputs
    return FPWords::new(0UL, status.to_uint64() << 16)
  }
  if !sse && dst == EXT && (a.nan() || b.nan()) {
    // An unsupported encoding takes precedence over any NaN. Choose
    // the larger payload (positive on a tie) before quieting an SNaN.
    // A simultaneous denormal operand does not signal in this case.
    let unsupported = ((fa | fb) & INVALID) != 0
    let selected = if unsupported {
      indefinite()
    } else if b.nan() &&
      (!a.nan() || b.sig > a.sig || (b.sig == a.sig && !b.neg)) {
      b.quiet()
    } else {
      a.quiet()
    }
    let { lo, hi, } = extended(selected)
    let invalid = unsupported || a.signaling() || b.signaling()
    return FPWords::new(lo, hi | (invalid.to_uint64() << 16))
  }
  // For FYL2X and FYL2XP1 the logarithm input is b, the factor a.
  let priority = (op == DIV && b.exp == ZERO) ||
    (op == LOG && (b.exp == ZERO || b.neg)) ||
    (op == LOG1P && b.exp == SPECIAL && b.neg) ||
    ((op == REM || op == REM_NEAREST) && (a.exp == SPECIAL || b.exp == ZERO)) ||
    (op == SQRT && a.neg && a.exp != ZERO)
  if !sse &&
    !priority &&
    op != COPY &&
    dst == EXT &&
    (ctrl & DENORMAL) == 0 &&
    ((fa | fb) & DENORMAL) != 0 {
    // An unmasked source exception prevents the operation, including
    // any inexact result it would otherwise produce.
    return FPWords::new(0UL, DENORMAL.to_uint64() << 16)
  }
  let { value: result, flags, } = if op == ROUND {
    let mode = if !sse || (desc & (4 << 15)) != 0 {
      f.mode
    } else {
      (desc >> 15) & 3
    }
    integral(a, mode)
  } else {
    operation(op, f, a, b, dst)
  }
  let mut raised = if sse && op == ROUND {
    if (desc & (8 << 15)) != 0 {
      flags & INEXACT.lnot()
    } else {
      flags
    }
  } else if priority || (sse && (a.nan() || b.nan())) {
    // These invalid operations, division by zero and NaN selection
    // take precedence over a denormal operand in the same lane.
    flags
  } else if !sse && dst != EXT {
    // FST and the integer stores do not signal a denormal operand.
    // The destination may still underflow, round or be invalid.
    (fa & DENORMAL.lnot()) | flags
  } else {
    fa | fb | flags
  }
  let { lo, hi, } = match dst {
    EXT => extended(result)
    F32 | F64 => {
      if !sse &&
        (ctrl & UNDERFLOW) == 0 &&
        result.exp != ZERO &&
        result.exp < 1 - f.limit {
        // Even an exact tiny store is suppressed when UE is unmasked.
        raised = raised | UNDERFLOW
      }
      let flush = sse &&
        (ctrl & 0x8000) != 0 &&
        (
          (raised & UNDERFLOW) != 0 ||
          (result.exp != ZERO && result.exp < 1 - f.limit)
        )
      if flush {
        raised = raised | UNDERFLOW | INEXACT
      }
      FPWords::new(
        pack(if flush { zero(result.neg) } else { result }, dst == F32),
        0UL,
      )
    }
    _ => {
      let { word: n, flags: extra, } = integer(
        result,
        dst,
        if op == TRUNCATE {
          3
        } else {
          f.mode
        },
      )
      raised = raised | extra
      FPWords::new(n, 0UL)
    }
  }
  if !sse && dst != EXT && (raised & ctrl.lnot() & (UNDERFLOW | OVERFLOW)) != 0 {
    raised = raised & (INEXACT | INCREMENT).lnot()
  }
  if sse {
    raised = raised & 63
  }
  FPWords::new(lo, hi | (raised.to_uint64() << 16))
}

///|
/// All representable values with exponent >= 63 are integral. Handle
/// special values before conversion, preserving NaN payload and signed zero.
fn integral(a : Value, mode : Int32) -> Evaluated {
  if a.nan() {
    return Evaluated::new(a.quiet(), if a.signaling() { INVALID } else { 0 })
  }
  if a.exp == ZERO || a.exp >= 63 {
    return Evaluated::new(a, 0)
  }
  let { hi: whole, lo: tail, } = shift(a.sig, 0UL, 63 - a.exp)
  let inc = up(mode, a.neg, tail, (whole & 1UL) != 0UL)
  let flags = if tail == 0UL {
    0
  } else if inc {
    INEXACT | INCREMENT
  } else {
    INEXACT
  }
  Evaluated::new(normalized(a.neg, 63, whole + inc.to_uint64()), flags)
}
