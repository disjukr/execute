// SPDX-License-Identifier: MIT

///|
/// x87 has a dense opcode/ModR/M map with many individual exceptions.
/// Ask the decoder for each real operation and substitute only the
/// address. FOP itself is supplied by the decoded instance.
fn fpu_prototype(op : @x86.FpuOp) -> @x86.FpuOp {
  match op {
    Load(Real(_, f)) => Load(Real(location, f))
    Store(Real(_, f), pop, trim) => Store(Real(location, f), pop, trim)
    Arithmetic(k, d, Real(_, f), rev, pop) =>
      Arithmetic(k, d, Real(location, f), rev, pop)
    Compare(Real(_, f), n, q, i) => Compare(Real(location, f), n, q, i)
    Environment(_, load, full) => Environment(location, load, full)
    Status(Mem(_)) => Status(mem)
    _ => op
  }
}

///|
fn floating_point(c : Catalog) -> Unit {
  for op in 0xd8..<0xe0 {
    for m in 0..<256 {
      if m < 192 && (m & 0xc7) != 0 {
        continue
      }
      let bytes = Bytes::from_array([op.to_byte(), m.to_byte()])
      let ins = @x86.decode(bytes, 0) catch { _ => continue }
      if ins.op is X87(k, code) {
        let op = @x86.X87(fpu_prototype(k), code)
        c.add(op, 32)
        if k is Environment(_, _, _) {
          c.add(op, 16)
        }
      }
    }
  }
  for load in [false, true] {
    c.add(FloatControl(mem, load, false), 16)
    c.add(FloatControl(mem, load, true), 32)
    for wide in [false, true] {
      c.add(X87(FxState(location, load), 0), 32, wide~)
    }
    c.add(X87(FxState(location, load), 0), 64)
  }
  for source in [x1, mem] {
    for w in [32, 64] {
      for k in [0x7c, 0x7d, 0xd0] {
        c.add(HorizontalFloat(@handler.FIRST, source, k), w)
      }
      for scalar in [true, false] {
        c.add(CompareFloat(@handler.FIRST, source, scalar), w)
        for mode in 0..<16 {
          c.add(RoundFloat(@handler.FIRST, source, mode, scalar), w)
        }
        for k in @handler.floats {
          if w != 32 && k is (FRcp | FRsqrt) {
            continue
          }
          c.add(FloatMath(k, @handler.FIRST, source, scalar), w)
        }
      }
      for mask in 0..<256 {
        if w == 32 || (mask & 0xcc) == 0 {
          c.add(Dot(@handler.FIRST, source, mask), w)
        }
      }
      let int_type = if w == 64 { @fp.I64 } else { @fp.I32 }
      for real in [@fp.F32, @fp.F64] {
        c.add(
          Convert(
            x0,
            if source == mem {
              mem
            } else {
              r1
            },
            int_type,
            real,
            1,
            false,
          ),
          w,
        )
        for trim in [true, false] {
          c.add(Convert(r0, source, real, int_type, 1, trim), w)
        }
      }
    }
    for n in [1, 2] {
      c.add(Convert(x0, source, @fp.F32, @fp.F64, n, false), 128)
      c.add(Convert(x0, source, @fp.F64, @fp.F32, n, false), 128)
    }
    for (real, count) in [(@fp.F32, 4), (@fp.F64, 2)] {
      c.add(Convert(x0, source, @fp.I32, real, count, false), 128)
      for trim in [false, true] {
        c.add(Convert(x0, source, real, @fp.I32, count, trim), 128)
      }
    }
  }
}
