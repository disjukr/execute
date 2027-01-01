// SPDX-License-Identifier: MIT

///|
fn fp_bytes(fmt : Int32) -> Int32 {
  match fmt {
    @fp.EXT | @fp.BCD => 10
    @fp.F64 | @fp.I64 => 8
    @fp.I16 => 2
    _ => 4
  }
}

///|
/// Nearest 80-bit images of the x87 load constants. The load and
/// constant-store optimizer both apply RC to these same words.
pub fn x87_constant(i : Int32) -> (UInt64, UInt64) {
  match i {
    0 => (0x8000000000000000UL, 0x3fffUL)
    1 => (0xd49a784bcd1b8afeUL, 0x4000UL)
    2 => (0xb8aa3b295c17f0bcUL, 0x3fffUL)
    3 => (0xc90fdaa22168c235UL, 0x4000UL)
    4 => (0x9a209a84fbcff799UL, 0x3ffdUL)
    5 => (0xb17217f7d1cf79acUL, 0x3ffeUL)
    _ => (0UL, 0UL)
  }
}

///|
fn Step::fp_arg(s : Step, arg : @x86.FloatArg) -> (Int32, Int32, Int32) {
  match arg {
    Stack(i) => (ST + 2 * i, ST + 2 * i + 1, @fp.EXT)
    Constant(i) => {
      let (sig, exp) = x87_constant(i)
      // The five irrational constants are rounded to extended precision
      // using RC alone. FLDL2T rounds down at nearest, the others up.
      // Loading the constant never sets PE or reports an increment.
      let nearest = s.lit(sig)
      let lo = match i {
        1 => {
          let up = s.bin(Eq, s.bin(And, FCW, s.lit(0xc00UL)), s.lit(0x800UL))
          s.bin(Add, nearest, up)
        }
        2..<=5 => s.bin(Sub, nearest, s.bit(FCW, 10))
        _ => nearest
      }
      (lo, s.lit(exp), @fp.EXT)
    }
    Real(addr, fmt) => {
      let p = s.address(addr)
      s.put(FDP, p)
      let bytes = fp_bytes(fmt)
      let ptr = s.node(Check(p, bytes, false, false))
      if fmt == @fp.EXT || fmt == @fp.BCD {
        (s.node(Load(ptr, 0, 8)), s.node(Load(ptr, 8, 2)), fmt)
      } else {
        (s.node(Load(ptr, 0, bytes)), s.lit(0UL), fmt)
      }
    }
  }
}

///|
fn Step::fp_calculate(
  s : Step,
  op : Int32,
  a : (Int32, Int32, Int32),
  b : (Int32, Int32, Int32),
  out : Int32,
) -> (Int32, Int32, Int32) {
  let code = @fp.code(op, a.2, b.2, out)
  let lo = s.node(FloatEval(code, a.0, a.1, b.0, b.1, FCW))
  let high = s.node(FloatMeta(lo))
  (lo, s.trim(high, 16), s.bin(Shr, high, s.lit(16UL)))
}

///|
fn Step::fp_store(s : Step, arg : @x86.FloatArg, truncate : Bool) -> Unit {
  let empty = s.st_empty(0)
  let fault = s.lit(0x41UL)
  match arg {
    Stack(i) => {
      s.fp_status(s.node(Select(empty, fault, s.lit(0UL))))
      s.st_result(i, empty, ST, ST + 1)
    }
    Real(addr, fmt) => {
      let p = s.address(addr)
      s.put(FDP, p)
      let bytes = fp_bytes(fmt)
      if fmt == @fp.EXT || fmt == @fp.BCD {
        let (low, high, status) = if fmt == @fp.BCD {
          let x = (ST, ST + 1, @fp.EXT)
          s.fp_calculate(@fp.COPY, x, x, fmt)
        } else {
          (ST, ST + 1, s.lit(0UL))
        }
        s.fp_status(s.node(Select(empty, fault, status)), suppress=31)
        let ptr = s.node(Check(p, bytes, false, true))
        let lo = s.node(Select(empty, s.lit(0xc000000000000000UL), low))
        let hi = s.node(Select(empty, s.lit(0xffffUL), high))
        s.stores.push({ address: ptr, offset: 0, bytes: 8, value: lo, })
        s.stores.push({ address: ptr, offset: 8, bytes: 2, value: hi, })
      } else {
        let value = (ST, ST + 1, @fp.EXT)
        let (bits, _, status) = s.fp_calculate(
          if truncate {
            @fp.TRUNCATE
          } else {
            @fp.COPY
          },
          value,
          value,
          fmt,
        )
        let indefinite = match fmt {
          @fp.F32 => 0xffc00000UL
          @fp.F64 => 0xfff8000000000000UL
          _ => 1UL << (bytes * 8 - 1)
        }
        s.fp_status(s.node(Select(empty, fault, status)), suppress=31)
        let ptr = s.node(Check(p, bytes, false, true))
        let result = s.node(Select(empty, s.lit(indefinite), bits))
        s.stores.push({ address: ptr, offset: 0, bytes, value: result, })
      }
    }
    Constant(_) => abort("invalid FPU destination")
  }
}

///|
fn Step::fpu(
  s : Step,
  op : @x86.FpuOp,
  opcode : Int32,
  w : Int32,
  long_mode : Bool,
) -> Unit {
  match op {
    Initialize => return s.fp_initialize()
    Clear => return s.fp_clear()
    Status(dst) => return s.write(dst, FSW, 16)
    FxState(addr, load) => return s.fx_state(addr, load, w == 64, long_mode)
    Environment(addr, load, full) => {
      if load {
        s.fp_wait()
      }
      return s.fp_env(addr, load, full, w == 16)
    }
    _ => ()
  }
  s.fp_wait()
  s.x87 = Some((op, opcode))
  s.put(FIP, s.code_address(s.pc))
  s.put(FOP, s.lit(opcode.to_uint64()))
  match op {
    Load(arg) => {
      let x = s.fp_arg(arg)
      let (lo, hi, status) = if x.2 == @fp.EXT {
        (x.0, x.1, s.lit(0UL))
      } else {
        s.fp_calculate(@fp.COPY, x, x, @fp.EXT)
      }
      let room = s.st_empty(7)
      let full = s.bin(Eq, room, s.lit(0UL))
      let (fault, failure) = if arg is Stack(i) {
        s.push_fault(s.st_empty(i), full)
      } else {
        (full, s.lit(0x241UL))
      }
      // An unmasked denormal load still pushes the extended value.
      // Invalid operation (including stack overflow) prevents the push.
      s.fp_status(s.node(Select(fault, failure, status)), suppress=1)
      s.rotate_stack(-1)
      s.st_result(0, fault, lo, hi)
    }
    Store(arg, pop, truncate) => {
      s.fp_store(arg, truncate)
      if pop {
        s.st_pop(1)
      }
    }
    Extract => {
      let x = s.fp_arg(Stack(0))
      let (lo, hi, status) = s.fp_calculate(@fp.EXPONENT, x, x, @fp.EXT)
      let missing = s.st_empty(0)
      let full = s.bin(Eq, s.st_empty(7), s.lit(0UL))
      let (fault, failure) = s.push_fault(missing, full)
      s.fp_status(s.node(Select(fault, failure, status)))
      s.st_result(0, fault, lo, hi)
      s.rotate_stack(-1)
      let (sig, high, _) = s.fp_calculate(@fp.SIGNIFICAND, x, x, @fp.EXT)
      s.st_result(0, fault, sig, high)
    }
    Trig(kind, push) => s.trig(kind, push)
    Arithmetic(kind, dst, src, reverse, pop) => {
      let a = s.fp_arg(Stack(dst))
      let b = s.fp_arg(src)
      let (x, y) = if reverse { (b, a) } else { (a, b) }
      let (lo, hi, status) = s.fp_calculate(kind, x, y, @fp.EXT)
      let missing = s.st_missing(dst, src)
      let bits = s.node(Select(missing, s.lit(0x41UL), status))
      if kind == @fp.REM || kind == @fp.REM_NEAREST {
        // Without a quotient (stack fault, NaN or unmasked input
        // exception), the observed x87 clears C1/C2 and keeps C0/C3.
        let nan = s.bin(Eq, s.trim(hi, 15), s.lit(0x7fffUL))
        let de = s.bin(
          And,
          s.bit(bits, 1),
          s.bin(Xor, s.bit(FCW, 1), s.lit(1UL)),
        )
        let absent = s.bin(Or, s.bin(Or, missing, nan), de)
        let keep = s.bin(And, FSW, s.lit(0x4100UL))
        s.fp_status(
          s.bin(Or, bits, s.node(Select(absent, keep, s.lit(0UL)))),
          compare=true,
        )
      } else {
        s.fp_status(bits)
      }
      s.st_result(dst, missing, lo, hi)
      if pop {
        s.st_pop(1)
      }
    }
    Compare(src, n, quiet, integer) => {
      let (_, _, status) = s.fp_calculate(
        if quiet {
          @fp.UCMP
        } else {
          @fp.CMP
        },
        s.fp_arg(Stack(0)),
        s.fp_arg(src),
        @fp.EXT,
      )
      let missing = s.st_missing(0, src)
      let status = s.node(Select(missing, s.lit(0x4541UL), status))
      if integer {
        s.put(CF, s.bit(status, 8))
        s.put(PF, s.bit(status, 10))
        s.put(ZF, s.bit(status, 14))
        for slot in [OF, SF, AF] {
          s.put(slot, s.lit(0UL))
        }
        // FCOMI and FUCOMI (with or without a pop) preserve C1
        // even on an invalid operand. An empty stack clears it.
        let c1 = s.node(
          Select(missing, s.lit(0UL), s.bin(And, FSW, s.lit(0x200UL))),
        )
        s.fp_status(s.bin(Or, s.trim(status, 7), c1))
      } else {
        s.fp_status(status, compare=true)
      }
      s.st_pop(n)
    }
    MoveIf(i, cc) => {
      // Even an untaken FCMOV checks both tags. A successful move
      // copies all 80 bits, including a signaling NaN, without rounding.
      let missing = s.st_missing(0, Stack(i))
      let c1 = s.bin(And, FSW, s.lit(0x200UL))
      s.fp_status(s.node(Select(missing, s.lit(0x41UL), c1)))
      let take = s.condition(cc)
      s.st_result(
        0,
        missing,
        s.node(Select(take, ST + 2 * i, ST)),
        s.node(Select(take, ST + 2 * i + 1, ST + 1)),
      )
    }
    StorePopUnchecked(i) => {
      // D9 D8+i pops even when the source is empty. In that case
      // the destination retains its old contents and tag.
      s.fp_status(s.lit(0UL))
      let empty = s.st_empty(0)
      let dst = ST + 2 * i
      s.put(dst, s.node(Select(empty, dst, ST)))
      s.put(dst + 1, s.node(Select(empty, dst + 1, ST + 1)))
      s.tag(i, s.classify(ST, ST + 1))
      s.put(FTW, s.node(Select(empty, FTW, s.current(FTW))))
      s.st_pop(1)
    }
    Exchange(i) => {
      let first = s.st_empty(0)
      let second = s.st_empty(i)
      let fault = s.bin(Or, first, second)
      s.fp_status(s.node(Select(fault, s.lit(0x41UL), s.lit(0UL))))
      s.st_result(0, second, ST + 2 * i, ST + 2 * i + 1)
      s.st_result(i, first, ST, ST + 1)
    }
    Sign(abs) => {
      let empty = s.st_empty(0)
      s.fp_status(s.node(Select(empty, s.lit(0x41UL), s.lit(0UL))))
      s.st_result(
        0,
        empty,
        ST,
        if abs {
          s.trim(ST + 1, 15)
        } else {
          s.bin(Xor, ST + 1, s.lit(0x8000UL))
        },
      )
    }
    Free(i) | FreePop(i) => {
      s.put(FSW, s.bin(And, FSW, s.lit(0xfdffUL)))
      s.tag(i, s.lit(3UL))
      if op is FreePop(_) {
        s.st_pop(1)
      }
    }
    Advance(amount) => {
      // FINCSTP and FDECSTP clear C1. A push or pop may have set it.
      s.put(FSW, s.bin(And, FSW, s.lit(0xfdffUL)))
      s.rotate_stack(amount)
    }
    Examine => s.fp_examine()
    _ => abort("unhandled FPU operation")
  }
  if observe_x87.val && op is (Free(_) | FreePop(_) | Examine | Advance(_)) {
    s.observe_status(s.lit(0UL))
  }
}

///|
/// A hole in the input wins over a busy push slot. Both signal IE
/// and SF, but only a stack overflow sets C1.
fn Step::push_fault(s : Step, missing : Int32, full : Int32) -> (Int32, Int32) {
  (
    s.bin(Or, missing, full),
    s.node(Select(missing, s.lit(0x41UL), s.lit(0x241UL))),
  )
}

///|
/// C2 reports an argument outside the reduction interval. On this path
/// even FSINCOS and FPTAN leave the complete stack unchanged.
fn Step::trig(s : Step, kind : Int32, push : Bool) -> Unit {
  let x = s.fp_arg(Stack(0))
  let (lo, hi, status) = s.fp_calculate(kind, x, x, @fp.EXT)
  let missing = s.st_empty(0)
  let full = if push {
    s.bin(Eq, s.st_empty(7), s.lit(0UL))
  } else {
    s.lit(0UL)
  }
  let (fault, failure) = s.push_fault(missing, full)
  let status = s.node(Select(fault, failure, status))
  s.put(FSW, s.bin(And, FSW, s.lit(0xfbffUL)))
  s.fp_status(status)
  s.st_result(0, fault, lo, hi)
  if push {
    let (next, high) = if kind == @fp.TAN {
      // A NaN result occupies both slots. Pushing the usual +1
      // must not discard the tangent's own rounding direction.
      let nan = s.bin(Eq, s.trim(hi, 15), s.lit(0x7fffUL))
      (
        s.node(Select(nan, lo, s.lit(0x8000000000000000UL))),
        s.node(Select(nan, hi, s.lit(16383UL))),
      )
    } else {
      let (next, high, extra) = s.fp_calculate(@fp.COS, x, x, @fp.EXT)
      s.fp_status(s.node(Select(fault, failure, extra)), observe=false)
      (next, high)
    }
    s.rotate_stack(-1)
    s.st_result(0, fault, next, high)
    let out = s.bit(status, 10)
    for i in 0..<16 {
      let slot = ST + i
      s.put(slot, s.node(Select(out, slot, s.current(slot))))
    }
    s.put(FTW, s.node(Select(out, FTW, s.current(FTW))))
    // Reduction failed. Retain TOP, clear C1 and report C2.
    let unchanged = s.bin(And, FSW, s.lit(0xfdffUL))
    s.put(
      FSW,
      s.node(Select(out, s.bin(Or, unchanged, s.lit(1024UL)), s.current(FSW))),
    )
  }
}
