// SPDX-License-Identifier: MIT

///|
/// All reads and writes of one SingleExpression have stable GPR bases.
/// Group only the original masked PE32 operands, retaining the exact
/// displacement and the last effective address for FDP. On any miss
/// the first pointer is zero. Every operand takes its original
/// scalar adapter or the repair's full two-page check.
priv struct FloatWindow {
  first : Int32
  offsets : Map[UInt64, (Int32, Int32)]
  saved_reads : Int32
}

///|
fn Code::fp_window(
  c : Code,
  plan : @optimize.SingleExpression,
  pointer : Int32,
  copies : RegionValues?,
) -> FloatWindow? {
  guard c.low_index() &&
    (c.outline || !c.short_access) &&
    !c.batch &&
    c.aliases is None &&
    !@ir.x87_observation() &&
    plan.values.length() >= 4 else {
    return None
  }
  // A base may name the same physical bytes as another one. This
  // proves access rights only. Never move a read across a write.
  let ranges : Array[(Int32, Int32, Int32)] = []
  let operands = []
  let mut read_bases = 0
  let mut saved_reads = 0
  let mut segments = 0
  fn record(step : @ir.Step, addr : Int32, read : Bool) -> Bool {
    // Repairs keep the segment bias outside the wrapped PE32
    // offset. Ignore it only on the zero-base arm below. FS, GS
    // and narrower address sizes still use the full expression.
    let addr = if !c.short_access &&
      addr >= @ir.SLOTS &&
      step.nodes[addr - @ir.SLOTS] is Bin(Add, seg, inner) &&
      seg >= @ir.DATA_BASES &&
      seg < @ir.DATA_BASES + 4 {
      segments = segments | (1 << (seg - @ir.DATA_BASES))
      inner
    } else {
      addr
    }
    guard private_field(step.nodes, addr) is Some((reg, d)) else {
      return false
    }
    // The region proof may cover a preceding expression as well.
    // Leave those captures and uses to the existing paired lowering.
    if copies is Some(state) && state.uses.contains(step.pc) {
      return false
    }
    let mut group = -1
    for i, (base, low, high) in ranges {
      if reg == base {
        ranges[i] = (base, low.min(d), high.max(d + 4))
        group = i
        break
      }
    }
    if group < 0 {
      guard ranges.length() < 4 else { return false }
      group = ranges.length()
      ranges.push((reg, d, d + 4))
    }
    if read {
      saved_reads += ((read_bases & (1 << group)) != 0).to_int()
      read_bases = read_bases | (1 << group)
    }
    operands.push((step.pc, group, d))
    true
  }
  for v in plan.values {
    if v is Memory(s, id, fmt) {
      guard fmt == @fp.F32 && record(s, id, true) else { return None }
    }
  }
  for stage in plan.stages {
    match stage.exit {
      Write(id, @fp.F32, _) | WriteConstant(id, @fp.F32, _) => {
        guard record(stage.last, id, false) else { return None }
      }
      Write(_, _, _) | WriteConstant(_, _, _) => return None
      _ => ()
    }
  }
  // Amortize the extra control transfer over at least two repeated
  // checks. Isolated reads already have the smaller scalar spelling.
  guard operands.length() >= ranges.length() + 2 else { return None }
  c.raw(b"\x02\x40\x02\x40")
  c.indexed_guard()
  for i in 0..<4 {
    if (segments & (1 << i)) != 0 {
      c.value(@ir.DATA_BASES + i)
      c.raw(b"\x50\x45\x0d\x00")
    }
  }
  for g, (reg, low, high) in ranges {
    let slot = c.slot(pointer + g)
    if reg == @ir.SP &&
      c.stack_fields is Some((bias, lower, upper)) &&
      bias.get(plan.stages[0].last.pc) is Some(d) &&
      d + low >= lower &&
      d + high <= upper {
      // The preheader has checked the entire range against the
      // initial SP, including this stage.
      c.get(STACK_PTR)
      c.raw(b"\x50\x0d\x00")
      c.get(STACK_PTR)
      if d + low != lower {
        c.lit((d + low - lower).to_uint64())
        c.op(0x7c)
      }
    } else {
      c.value(reg)
      if low != 0 {
        c.lit(low.to_int64().reinterpret_as_uint64())
        c.op(0x7c)
      }
      c.raw(b"\xa7\xad")
      c.set(MOVE_ADDRESS)
      c.indexed_pointer(high - low, slot)
    }
    c.set(slot)
  }
  c.raw(b"\x0c\x01\x0b")
  c.lit(0UL)
  c.set(c.slot(pointer))
  c.op(0x0b)
  let offsets = Map([])
  for (pc, g, d) in operands {
    offsets[pc] = (pointer + g, d - ranges[g].1)
  }
  Some({ first: pointer, offsets, saved_reads, })
}

///|
/// There is no callback between the successful probes and the last
/// direct access. On failure a scalar access can revoke the lease, so
/// a successful earlier probe must not survive on that arm.
fn Code::fp_window_move(
  c : Code,
  window : FloatWindow,
  step : @ir.Step,
  write : Bool,
  forwarded : Int32?,
) -> Unit {
  let (span, offset) = window.offsets[step.pc]
  c.value(window.first)
  c.raw(b"\x50\x04\x40")
  if write {
    c.move_call(FP_ADDRESS, 4, Some(FP_BITS), ALIAS, 1, window_miss=true)
  } else {
    c.move_call(FP_ADDRESS, 4, None, FP_BITS, 1, window_miss=true)
  }
  c.op(0x05)
  if write {
    c.value(span)
    c.value(FP_BITS)
    c.mem(0x3e, 0, offset)
    c.lit(0UL)
    c.set(ALIAS)
  } else {
    if forwarded is Some(id) {
      c.value(id)
    } else {
      c.scalar_load(span, offset, 4)
    }
    c.set(c.slot(FP_BITS))
  }
  c.op(0x0b)
}
