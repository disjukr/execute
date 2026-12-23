// SPDX-License-Identifier: MIT

///|
fn fp_bytes(fmt : Int32) -> Int32 {
  match fmt {
    @fp.EXT => 10
    @fp.F64 | @fp.I64 => 8
    @fp.I16 => 2
    _ => 4
  }
}

///|
fn Step::fp_arg(s : Step, arg : @x86.FloatArg) -> (Int32, Int32, Int32) {
  match arg {
    Stack(i) => (ST + 2 * i, ST + 2 * i + 1, @fp.EXT)
    Constant(i) => {
      let (sig, exp) = match i {
        0 => (0x8000000000000000UL, 0x3fffUL)
        1 => (0xd49a784bcd1b8afeUL, 0x4000UL)
        2 => (0xb8aa3b295c17f0bcUL, 0x3fffUL)
        3 => (0xc90fdaa22168c235UL, 0x4000UL)
        4 => (0x9a209a84fbcff799UL, 0x3ffdUL)
        5 => (0xb17217f7d1cf79acUL, 0x3ffeUL)
        _ => (0UL, 0UL)
      }
      (s.lit(sig), s.lit(exp), @fp.EXT)
    }
    Real(addr, fmt) => {
      let p = s.address(addr)
      s.put(FDP, p)
      let bytes = fp_bytes(fmt)
      let ptr = s.node(Check(p, bytes, false, false))
      if fmt == @fp.EXT {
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
  match arg {
    Stack(i) => {
      s.st_write(i, ST, ST + 1)
      s.fp_status(s.lit(0UL))
    }
    Real(addr, fmt) => {
      let p = s.address(addr)
      s.put(FDP, p)
      let bytes = fp_bytes(fmt)
      let ptr = s.node(Check(p, bytes, false, true))
      if fmt == @fp.EXT {
        s.stores.push({ address: ptr, offset: 0, bytes: 8, value: ST, })
        s.stores.push({ address: ptr, offset: 8, bytes: 2, value: ST + 1, })
        s.fp_status(s.lit(0UL))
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
        s.stores.push({ address: ptr, offset: 0, bytes, value: bits, })
        s.fp_status(status)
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
      s.fp_status(status)
      s.rotate_stack(-1)
      s.st_write(0, lo, hi)
    }
    Store(arg, pop, truncate) => {
      s.fp_store(arg, truncate)
      if pop {
        s.st_pop(1)
      }
    }
    Trig(kind, push) => s.trig(kind, push)
    Arithmetic(kind, dst, src, reverse, pop) => {
      let a = s.fp_arg(Stack(dst))
      let b = s.fp_arg(src)
      let (x, y) = if reverse { (b, a) } else { (a, b) }
      let (lo, hi, status) = s.fp_calculate(kind, x, y, @fp.EXT)
      s.fp_status(status, compare=kind == @fp.REM || kind == @fp.REM_NEAREST)
      s.st_write(dst, lo, hi)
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
      if integer {
        s.fp_status(s.trim(status, 6))
        s.put(CF, s.bit(status, 8))
        s.put(PF, s.bit(status, 10))
        s.put(ZF, s.bit(status, 14))
        for slot in [OF, SF, AF] {
          s.put(slot, s.lit(0UL))
        }
      } else {
        s.fp_status(status, compare=true)
      }
      s.st_pop(n)
    }
    Exchange(i) => {
      s.st_write(0, ST + 2 * i, ST + 2 * i + 1)
      s.st_write(i, ST, ST + 1)
      s.fp_status(s.lit(0UL))
    }
    Sign(abs) => {
      s.put(
        ST + 1,
        if abs {
          s.trim(ST + 1, 15)
        } else {
          s.bin(Xor, ST + 1, s.lit(0x8000UL))
        },
      )
      s.fp_status(s.lit(0UL))
    }
    Free(i) => s.tag(i, s.lit(3UL))
    Advance(amount) => s.rotate_stack(amount)
    Examine => s.fp_examine()
    _ => abort("unhandled FPU operation")
  }
}

///|
/// C2 reports an argument outside the reduction interval. On this path
/// even FSINCOS and FPTAN leave the complete stack unchanged.
fn Step::trig(s : Step, kind : Int32, push : Bool) -> Unit {
  let x = s.fp_arg(Stack(0))
  let (lo, hi, status) = s.fp_calculate(kind, x, x, @fp.EXT)
  s.put(FSW, s.bin(And, FSW, s.lit(0xfbffUL)))
  s.fp_status(status)
  s.st_write(0, lo, hi)
  if push {
    let (next, high, extra) = if kind == @fp.TAN {
      (s.lit(0x8000000000000000UL), s.lit(16383UL), s.lit(0UL))
    } else {
      s.fp_calculate(@fp.COS, x, x, @fp.EXT)
    }
    s.fp_status(extra)
    s.rotate_stack(-1)
    s.st_write(0, next, high)
    let out = s.bit(status, 10)
    for i in 0..<16 {
      let slot = ST + i
      s.put(slot, s.node(Select(out, slot, s.current(slot))))
    }
    s.put(FTW, s.node(Select(out, FTW, s.current(FTW))))
    s.put(
      FSW,
      s.node(Select(out, s.bin(Or, FSW, s.lit(1024UL)), s.current(FSW))),
    )
  }
}
