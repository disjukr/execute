// SPDX-License-Identifier: MIT

///|
#derive(Eq)
priv enum FloatBase {
  Register(Int32)
  ReadPage(UInt64)
}

///|
/// Addresses in a single expression are relative to an unchanged
/// register or a fixed virtual page. The page contents may change.
/// Group only the original masked PE32 operands, retaining the exact
/// displacement and the last effective address for FDP. On any miss
/// the first pointer is zero. Every operand takes its original
/// scalar adapter or the repair's full two-page check.
priv struct FloatWindow {
  first : Int32
  offsets : Map[UInt64, (Int32, Int32)]
  saved_reads : Int32
  staged : Bool
  read_pages : Int32
}

///|
fn Code::fp_window(
  c : Code,
  plan : @optimize.SingleExpression,
  pointer : Int32,
  copies : RegionValues?,
  double : Bool,
) -> FloatWindow? {
  guard c.low_index() &&
    (c.outline || !c.short_access || !c.shared) &&
    !c.batch &&
    c.aliases is None &&
    !@ir.x87_observation() &&
    plan.values.length() >= 4 else {
    return None
  }
  // The synchronous adapter has no per-operand index shortcut here.
  // It can use only the complete arm with the original slow accesses.
  let staged = !double &&
    plan.stages.length() >= 3 &&
    plan.stages.all(s => {
      s.exit is (Write(_, @fp.F32, _) | Finish | Test(_, _, _))
    })
  guard c.outline || !c.short_access || staged else { return None }
  // A base may name the same physical bytes as another one. This
  // proves access rights only. Never move a read across a write.
  let ranges : Array[(FloatBase, Int32, Int32)] = []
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
    let (anchor, d) = if read &&
      addr >= @ir.SLOTS &&
      step.nodes[addr - @ir.SLOTS] is Literal(n) &&
      n <= 0xffffffffUL &&
      (n & 4095UL) <= 4092UL {
      (FloatBase::ReadPage(n & 0xfffff000UL), (n & 4095UL).to_int())
    } else {
      guard private_field(step.nodes, addr) is Some((reg, offset)) else {
        return false
      }
      (FloatBase::Register(reg), offset)
    }
    // The region proof may cover a preceding expression as well.
    // Leave those captures and uses to the existing paired lowering.
    if copies is Some(state) && state.uses.contains(step.pc) {
      return false
    }
    let mut group = -1
    for i, (base, low, high) in ranges {
      if anchor == base {
        ranges[i] = (base, low.min(d), high.max(d + 4))
        group = i
        break
      }
    }
    if group < 0 {
      guard ranges.length() < 4 else { return false }
      group = ranges.length()
      ranges.push((anchor, d, d + 4))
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
  // A constant may sit on a code page with no data tag. Check
  // fixed pages before computing any register-based address.
  let mut read_pages = 0
  for g, (base, low, _) in ranges {
    guard base is ReadPage(page) else { continue }
    read_pages = read_pages | (1 << g)
    let slot = c.slot(pointer + g)
    c.lit(page)
    c.set(MOVE_ADDRESS)
    c.indexed_pointer(4096, slot, read_cache=true)
    if low != 0 {
      c.lit(low.to_uint64())
      c.op(0x7c)
    }
    c.set(slot)
  }
  for g, (base, low, high) in ranges {
    guard base is Register(reg) else { continue }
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
  Some({ first: pointer, offsets, saved_reads, staged, read_pages, })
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
  // A fixed page can fail before any register was tested. Keep
  // per-operand probes for the dynamic addresses on this path.
  // Repeating the lease probe for a literal rarely helps.
  let fixed = (window.read_pages & (1 << (span - window.first))) != 0
  if !window.staged {
    c.value(window.first)
    c.raw(b"\x50\x04\x40")
  }
  c.move_call(
    FP_ADDRESS,
    4,
    if write {
      Some(FP_BITS)
    } else {
      None
    },
    if write {
      ALIAS
    } else {
      FP_BITS
    },
    (!window.staged).to_int(),
    window_miss=window.read_pages == 0,
    retry_lease=!fixed,
  )
  if window.staged {
    return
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

///|
/// Both paths have one nested block per store checkpoint, followed
/// by the same outer recovery blocks. In each arm:
///
///     block fail1 ... block failN
///       stage N ... br success
///     end br restoreN ... end br restore1
///
/// Closing a local block removes one level and targets the next
/// outer recovery block. The depth of every failure jump is therefore
/// constant. The extra level on both jumps belongs to the if.
fn Code::close_fp_arm(c : Code, count : Int32) -> Unit {
  c.with_index(0x0c, 2 * count + 1)
  for _ in 0..<count {
    c.op(0x0b)
    c.with_index(0x0c, count)
  }
}

///|
/// Look back through writes with the same checked translation. Another
/// base can be a physical alias, even when the guest pages differ.
fn previous_float(
  writes : Array[(Int32, Int32, Int32)],
  ptr : Int32,
  offset : Int32,
) -> Int32? {
  for j = writes.length() - 1; j >= 0; j = j - 1 {
    let (p, d, value) = writes[j]
    guard p == ptr else { break }
    if d == offset {
      return Some(value)
    }
    if d < offset + 4 && offset < d + 4 {
      break
    }
  }
  None
}

///|
/// One test selects all direct accesses. No invocation of a memory
/// service, code alias, observation or lease change can occur on this
/// arm. Issue every store in guest order, never before its numeric
/// guards. A later failing guard cannot roll back a completed store.
fn Code::open_fp_arm(
  c : Code,
  plan : @optimize.SingleExpression,
  w : FloatWindow,
  checks : FixedArray[@optimize.SingleCheck]?,
  changed : Int32,
) -> Unit {
  c.x87_windows += 1
  // The original first-failure label is already open.
  for _ in 1..<plan.stages.length() {
    c.raw(b"\x02\x40")
  }
  c.value(w.first)
  c.raw(b"\x50\x45\x04\x40")
  c.lit(0UL)
  c.set(c.slot(changed))
  let writes = []
  let mut address = None
  let mut start = 0
  for s in plan.stages {
    c.raw(b"\x02\x40")
    for i in start..<s.limit {
      let v = plan.values[i]
      if v is Memory(step, addr, _) {
        let (ptr, offset) = w.offsets[step.pc]
        address = Some((step, addr))
        if previous_float(writes, ptr, offset) is Some(id) {
          c.x87_forwarded += 1
          c.value(FP_VALUE + id)
          c.set(c.slot(FP_VALUE + i))
          // The successful store already proved a finite normal or
          // signed zero. Arithmetic can require a narrower interval.
          if !(checks is Some(row) && row[i] is InputRange(_, _)) {
            continue
          }
        } else {
          c.scalar_load(ptr, offset, 4)
          c.set(c.slot(FP_VALUE + i))
        }
      }
      c.fp_result(i, v, true, false, None, None, checks, None)
    }
    start = s.limit
    if s.exit is Write(a, _, id) {
      let (ptr, offset) = w.offsets[s.last.pc]
      c.value(ptr)
      c.value(FP_VALUE + id)
      c.mem(0x3e, 0, offset)
      writes.push((ptr, offset, id))
      address = Some((s.last, a))
    }
  }
  // Capture the guest address before a comparison can replace AX.
  if address is Some((step, addr)) {
    c.fp_address(step, addr)
    c.set(c.slot(FP_ADDRESS))
  }
  c.lit(0UL)
  c.set(ALIAS)
  c.close_fp_arm(plan.stages.length())
  if c.product is Some((_, home)) {
    c.product = Some((-1, home))
  }
  c.raw(b"\x05\x02\x40") // else: first checkpoint on the slow arm
}
