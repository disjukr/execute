// SPDX-License-Identifier: MIT

///|
/// The result and condition codes belong to one instruction and one
/// execution instance. No memory or host object crosses the call.
let fp_extra : Ref[UInt64] = Ref(0UL)

///|
#export_name("fp")
pub fn calculate(
  code : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> UInt64 {
  let desc = if code < 0 { code.lnot() } else { code }
  if (desc & 16384) == 0 {
    let op = desc & 31
    let { lo, hi, route, } = if op == @fp.LOG ||
      op == @fp.LOG1P ||
      op == @fp.EXP2M1 {
      power_result(desc, x, xh, y, yh, ctrl)
    } else if op == @fp.SIN || op == @fp.COS {
      @fp.x87_trig_result(desc, x, xh, y, yh, ctrl)
    } else {
      @fp.x87_result(desc, x, xh, y, yh, ctrl)
    }
    if plan.trace {
      floating.desc = desc
      floating.route = route
      floating.x = x
      floating.xh = xh
      floating.y = y
      floating.yh = yh
    }
    fp_extra.val = hi
    return lo
  }
  let { lo, hi, } = @fp.apply_words(desc, x, xh, y, yh, ctrl)
  if code < 0 {
    // The emitter requested both halves of an SSE binary32 pair.
    return lo | (hi << 32)
  }
  fp_extra.val = hi
  lo
}

///|
#export_name("fpMeta")
pub fn fp_meta() -> UInt64 {
  fp_extra.val
}

///|
#export_name("assist")
pub fn assist(
  code : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  n : UInt64,
  m : UInt64,
) -> UInt64 {
  if code == @ir.OBSERVE_X87 && plan.trace {
    floating.observe(ah, b, bh, n, m)
    return a
  }
  @ir.assist(code, a, ah, b, bh, n, m)
}

///|
let fp_low : Ref[UInt64] = Ref(0UL)

///|
let fp_high : Ref[UInt64] = Ref(0UL)

///|
/// One status covers four lanes. A trap is checked before committing
/// either destination half.
#export_name("handlerFloat4")
pub fn float4(
  op : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  ctrl : UInt64,
) -> UInt64 {
  let desc = @fp.code(op, @fp.F32, @fp.F32, @fp.F32, sse=true)
  let { lo: l0, hi: f0, } = @fp.apply_words(desc, a, 0UL, b, 0UL, ctrl)
  let { lo: l1, hi: f1, } = @fp.apply_words(
    desc,
    a >> 32,
    0UL,
    b >> 32,
    0UL,
    ctrl,
  )
  let { lo: l2, hi: f2, } = @fp.apply_words(desc, ah, 0UL, bh, 0UL, ctrl)
  let { lo: l3, hi: f3, } = @fp.apply_words(
    desc,
    ah >> 32,
    0UL,
    bh >> 32,
    0UL,
    ctrl,
  )
  fp_low.val = l0 | (l1 << 32)
  fp_high.val = l2 | (l3 << 32)
  (f0 | f1 | f2 | f3) >> 16
}

///|
#export_name("handlerLow")
pub fn low() -> UInt64 {
  fp_low.val
}

///|
#export_name("handlerHigh")
pub fn high() -> UInt64 {
  fp_high.val
}

///|
#export_name("handlerFloat")
pub fn handler_float(
  kind : Int32,
  width : Int32,
  a : UInt64,
  b : UInt64,
) -> UInt64 {
  @ir.float_binary(@handler.floats[kind], width, a, b)
}

///|
#export_name("handlerDouble")
pub fn handler_double(a : UInt64, high : Bool) -> UInt64 {
  @ir.int32_to_double(a, high)
}

///|
#export_name("handlerSwap")
pub fn handler_swap(a : UInt64, width : Int32) -> UInt64 {
  @ir.swap(a, width)
}

///|
#export_name("handlerNarrow")
pub fn handler_narrow(
  width : Int32,
  signed : Bool,
  a : UInt64,
  b : UInt64,
) -> UInt64 {
  @ir.narrow(width, signed, a, b)
}

///|
#export_name("handlerMask")
pub fn handler_mask(width : Int32, a : UInt64, b : UInt64) -> UInt64 {
  @ir.move_mask(width, a, b)
}

///|
#export_name("handlerShift")
pub fn handler_shift(
  kind : Int32,
  width : Int32,
  a : UInt64,
  b : UInt64,
) -> UInt64 {
  @ir.packed_shift(@handler.shifts[kind], width, a, b)
}

///|
#export_name("handlerLanes")
pub fn handler_lanes(
  kind : Int32,
  width : Int32,
  a : UInt64,
  b : UInt64,
) -> UInt64 {
  @ir.lanes(@handler.packed[kind], width, a, b)
}

///|
#export_name("handlerCarry")
pub fn handler_carry(
  a : UInt64,
  b : UInt64,
  mask : UInt64,
  c : UInt64,
) -> UInt64 {
  @flags.carry(a, b, mask, c != 0UL).to_uint64()
}

///|
#export_name("handlerBorrow")
pub fn handler_borrow(a : UInt64, b : UInt64, c : UInt64) -> UInt64 {
  @flags.borrow(a, b, c != 0UL).to_uint64()
}

///|
#export_name("handlerQuotient")
pub fn handler_quotient(a : UInt64, b : UInt64, c : UInt64) -> UInt64 {
  @ir.quotient(a, b, c)
}

///|
#export_name("handlerSwizzle")
pub fn handler_swizzle(a : UInt64, b : UInt64, c : UInt64) -> UInt64 {
  @ir.swizzle(a, b, c)
}

///|
#export_name("handlerShuffle")
pub fn shuffle(
  a : UInt64,
  b : UInt64,
  c : UInt64,
  d : UInt64,
  m : UInt64,
) -> UInt64 {
  @ir.shuffle(a, b, c, d, m)
}

///|
let pending_status : Ref[UInt64] = Ref(0UL)

///|
#export_name("handlerSingle")
pub fn handler_single(packed : UInt64, op : Int32, control : UInt64) -> UInt64 {
  @fp.single_directed(packed, op, control)
}

///|
#export_name("frameSse")
pub fn frame_sse(
  code : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  control : UInt64,
) -> UInt64 {
  if code < 0 {
    let packed = code.lnot()
    if (packed & 16384) != 0 {
      let { lo, hi: f0, } = @fp.apply_words(packed, a, 0UL, b, 0UL, control)
      let { lo: hi, hi: f1, } = @fp.apply_words(
        packed, ah, 0UL, bh, 0UL, control,
      )
      fp_high.val = hi
      pending_status.val = (f0 | f1) >> 16
      return lo
    }
    pending_status.val = float4(packed, a, ah, b, bh, control)
    return fp_low.val
  }
  let fast = @fp.sticky_result(code, a, b, control)
  if fast != 0xffffffffffffffffUL {
    pending_status.val = 0UL
    return fast
  }
  let { lo: result, hi: meta, } = @fp.apply_words(code, a, 0UL, b, 0UL, control)
  pending_status.val = meta >> 16
  result
}

///|
#export_name("sseStatus")
pub fn sse_status() -> UInt64 {
  pending_status.val
}
