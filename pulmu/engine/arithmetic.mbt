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
  let (lo, hi) = @fp.apply(desc, x, xh, y, yh, ctrl)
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
  @ir.assist(code, a, ah, b, bh, n, m)
}

///|
let fp_low : Ref[UInt64] = Ref(0UL)

///|
let fp_high : Ref[UInt64] = Ref(0UL)

///|
/// One status covers four lanes. A trap is checked before committing
/// either destination half.
#export_name("microFloat4")
pub fn float4(
  op : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  ctrl : UInt64,
) -> UInt64 {
  let desc = @fp.code(op, @fp.F32, @fp.F32, @fp.F32, sse=true)
  let (l0, f0) = @fp.apply(desc, a, 0UL, b, 0UL, ctrl)
  let (l1, f1) = @fp.apply(desc, a >> 32, 0UL, b >> 32, 0UL, ctrl)
  let (l2, f2) = @fp.apply(desc, ah, 0UL, bh, 0UL, ctrl)
  let (l3, f3) = @fp.apply(desc, ah >> 32, 0UL, bh >> 32, 0UL, ctrl)
  fp_low.val = l0 | (l1 << 32)
  fp_high.val = l2 | (l3 << 32)
  (f0 | f1 | f2 | f3) >> 16
}

///|
#export_name("microLow")
pub fn low() -> UInt64 {
  fp_low.val
}

///|
#export_name("microHigh")
pub fn high() -> UInt64 {
  fp_high.val
}

///|
#export_name("microPair")
pub fn pair(
  op : Int32,
  width : Int32,
  kind : Int32,
  a : UInt64,
  b : UInt64,
) -> UInt64 {
  match op {
    @micro.BINARY_FLOAT => @ir.float_binary(@micro.floats[kind], width, a, b)
    @micro.DOUBLE => @ir.int32_to_double(a, kind != 0)
    @micro.BSWAP => @ir.swap(a, width)
    @micro.NARROW => @ir.narrow(width, kind != 0, a, b)
    @micro.MOVE_MASK => @ir.move_mask(width, a, b)
    @micro.PACKED_SHIFT => @ir.packed_shift(@micro.shifts[kind], width, a, b)
    @micro.LANES => @ir.lanes(@micro.packed[kind], width, a, b)
    _ => abort("unknown pair operation")
  }
}

///|
#export_name("microTriple")
pub fn triple(
  op : Int32,
  a : UInt64,
  b : UInt64,
  c : UInt64,
  literal : UInt64,
) -> UInt64 {
  match op {
    @micro.CARRY => @flags.carry(a, b, literal, c != 0UL).to_uint64()
    @micro.BORROW => @flags.borrow(a, b, c != 0UL).to_uint64()
    @micro.QUOTIENT => @ir.quotient(a, b, c)
    @micro.SWIZZLE => @ir.swizzle(a, b, c)
    _ => abort("unknown triple operation")
  }
}

///|
#export_name("microShuffle")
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
    pending_status.val = float4(code.lnot(), a, ah, b, bh, control)
    return fp_low.val
  }
  let fast = @fp.sticky_result(code, a, b, control)
  if fast != 0xffffffffffffffffUL {
    pending_status.val = 0UL
    return fast
  }
  let (result, meta) = @fp.apply(code, a, 0UL, b, 0UL, control)
  pending_status.val = meta >> 16
  result
}

///|
#export_name("sseStatus")
pub fn sse_status() -> UInt64 {
  pending_status.val
}
