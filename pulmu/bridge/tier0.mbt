// SPDX-License-Identifier: MIT

///|
priv struct Tier0 {
  run : FrameEntry
  stream : @interpreter.Stream
  mut page : Page?
  mut sweep : Bool
  mut stop : UInt64
  mut pc : UInt64
  counters : FixedArray[UInt64]?
}

///|
let upper_lane : Ref[UInt64] = Ref(0UL)

///|
let pending_status : Ref[UInt64] = Ref(0UL)

///|
/// An assist receives values, never a CPU. The generated caller checks
/// the combined status before writing either half of the destination.
#export_name("tier0Sse")
pub fn tier0_sse(
  code : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  control : UInt64,
) -> UInt64 {
  if code < 0 {
    let (lo, hi, status) = @interpreter.eval_float4(
      code.lnot(),
      a,
      ah,
      b,
      bh,
      control,
    )
    upper_lane.val = hi
    pending_status.val = status
    return lo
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
#export_name("tier0Upper")
pub fn tier0_upper() -> UInt64 {
  upper_lane.val
}

///|
#export_name("tier0Status")
pub fn tier0_status() -> UInt64 {
  pending_status.val
}

///|
#export_name("buildTier0")
pub fn build_tier0(maximum : UInt64) -> Int32 {
  product.bytes = @wasm.tier0(maximum)
  product.bytes.length()
}

///|
#export_name("connectTier0")
pub fn connect_tier0(run : FrameEntry) -> Unit {
  guard live.val is Some(l) else { abort("CPU not connected") }
  l.direct = Some({
    run,
    stream: @interpreter.Stream::new(),
    page: None,
    sweep: false,
    stop: 0UL,
    pc: 0UL,
    counters: if l.counters is Some(_) {
      Some(FixedArray::make(10, 0UL))
    } else {
      None
    },
  })
}

///|
#export_name("directMetric")
pub fn direct_metric(index : Int32) -> UInt64 {
  if live.val is Some({ direct: Some({ counters: Some(c), .. }), .. }) {
    c[index]
  } else {
    0UL
  }
}

///|
#export_name("tier0Plan")
pub fn tier0_plan(
  pc : UInt64,
  remaining : UInt64,
  threshold : Int32,
) -> FixedArray[UInt64] {
  let l = live.val.unwrap()
  let t = l.direct.unwrap()
  let page = t.page.unwrap()
  let warm = page.warm.unwrap()
  t.stream.finish(warm, l.bus, pc, remaining, 0UL)
  if threshold >= 0 &&
    t.stream.ready(
      warm,
      pc,
      remaining,
      threshold,
      match page.packed {
        Some(p) => Some(p.bits)
        None => None
      },
      t.counters is Some(_),
    )
    is Some(code) {
    return code
  }
  tier0_prepare(pc, remaining, threshold)
}

///|
/// Keep decoding and first-sweep checks out of the hot lookup.
#export_name("tier0Prepare")
pub fn tier0_prepare(
  pc : UInt64,
  remaining : UInt64,
  threshold : Int32,
) -> FixedArray[UInt64] {
  let l = live.val.unwrap()
  let t = l.direct.unwrap()
  let page = t.page.unwrap()
  t.stream.plan(
    page.warm.unwrap(),
    l.bus,
    pc,
    remaining,
    threshold,
    if t.sweep {
      l.sweep_after
    } else {
      -1
    },
    match page.packed {
      Some(p) => Some(p.bits)
      None => None
    },
    t.counters,
  )
}

///|
#export_name("tier0Step")
pub fn tier0_step(pc : UInt64) -> UInt64 {
  let l = live.val.unwrap()
  let t = l.direct.unwrap()
  let n = l.cpu.frame_step(l.bus, t.page.unwrap().image.unwrap(), pc)
  let stop = reason(l.cpu.stop)
  if stop != 0 {
    ignore(
      (l.bus.store)(
        l.bus.frame + ((@ir.SLOTS + 1) * 8).to_uint64(),
        8,
        fault_address(l.cpu.stop),
      ),
    )
  }
  if t.counters is Some(c) {
    c[2] += n
  }
  (stop.to_uint64() << 1) | n
}

///|
#export_name("tier0Done")
pub fn tier0_done(pc : UInt64, remaining : UInt64, stop : UInt64) -> Unit {
  let l = live.val.unwrap()
  let t = l.direct.unwrap()
  t.stream.finish(t.page.unwrap().warm.unwrap(), l.bus, pc, remaining, stop)
  t.pc = pc
  t.stop = stop
}

///|
/// Constrain each pass to one immutable snapshot. The generated function
/// owns the frame throughout. A private step cannot outlive this call.
fn Live::execute_frame(
  l : Live,
  t : Tier0,
  page : Page,
  image : @ir.Image,
  budget : UInt64,
  threshold : Int32,
  sweep : Bool,
  linked : Bool,
) -> UInt64 {
  t.page = Some(page)
  t.sweep = sweep
  page.interpreted = true
  let n = (t.run)(
    l.bus.frame,
    image.base,
    page.epoch,
    threshold.reinterpret_as_uint().to_uint64() | (linked.to_uint64() << 32),
    budget,
  )
  t.page = None
  if t.counters is Some(c) {
    c[0] += 1UL
    c[1] += n
  }
  if n != 0UL && sweep && t.stop == 1UL {
    page.has_exit = true
    page.exit_pc = t.pc
  }
  if n != 0UL &&
    t.stop == 22UL &&
    (linked || (sweep && page.lookup(t.pc) is Some(_))) {
    // Promotion at another page belongs to the outer dispatcher.
    ignore((l.bus.store)(l.bus.frame + (@ir.SLOTS * 8).to_uint64(), 8, 1UL))
    if !linked {
      t.stop = 1UL
    }
  } else if linked && t.stop == 2UL && image.code.length() == 4096 {
    ignore((l.bus.store)(l.bus.frame + (@ir.SLOTS * 8).to_uint64(), 8, 10UL))
    ignore(
      (l.bus.store)(
        l.bus.frame + ((@ir.SLOTS + 1) * 8).to_uint64(),
        8,
        image.base + 4096UL,
      ),
    )
  }
  n
}
