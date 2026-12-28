// SPDX-License-Identifier: MIT

///|
/// An expression can represent each temporary in a local and
/// defer TOP, tags and all eight physical register images until the last
/// operation. Slot numbers are relative to the incoming TOP throughout.
pub(all) enum SingleValue {
  Source(Int32)
  Number(UInt64)
  Memory(@ir.Step, Int32, Int32)
  Sign(Int32, Bool)
  Calculate(Int32, Int32, Int32)
}

///|
pub(all) enum SingleExit {
  Write(Int32, Int32, Int32)
  WriteConstant(Int32, Int32, Int32)
  Test(Int32, Int32, Bool)
  Finish
  Rounded(Int32, Int32, Int32, Int32)
}

///|
pub(all) struct SingleExpression {
  values : Array[SingleValue]
  stages : Array[SingleStage]
  status_before_pop : Bool
}

///|
/// A store is externally visible as soon as it succeeds. Keep the SSA
/// names at that boundary for a later guard exit or a code-alias exit.
pub(all) struct SingleStage {
  count : Int32
  height : Int32
  limit : Int32
  // SSA index of the most recent write, including a popped slot.
  slots : FixedArray[Int32]
  empty : Int32
  occupied : Int32
  vacant : Int32
  arithmetic : Bool
  exit : SingleExit
  last : @ir.Step
  opcode : Int32
}

///|
priv struct Stack {
  values : Array[SingleValue]
  slots : FixedArray[Int32]
  inputs : FixedArray[Int32]
  mut height : Int32
  mut empty : Int32
  mut occupied : Int32
  mut live : Int32
  mut vacant : Int32
  mut arithmetic : Bool
}

///|
fn Stack::append_value(s : Stack, v : SingleValue) -> Int32 {
  let n = s.values.length()
  s.values.push(v)
  n
}

///|
/// Each even bit represents a physical cell relative to the incoming
/// TOP. Empty and occupied describe the entry guard. Vacant and live
/// describe changes made by this expression, including a pop followed
/// by a new push into the very same physical register.
fn Stack::slot(s : Stack, i : Int32) -> Int32 {
  let cell = (i - s.height) & 7
  let bit = 1 << (2 * cell)
  guard (s.vacant & bit) == 0 else { return -1 }
  if (s.live & bit) == 0 {
    s.occupied = s.occupied | bit
    s.live = s.live | bit
  }
  cell
}

///|
fn Stack::push_value(s : Stack, v : Int32) -> Bool {
  let cell = (-s.height - 1) & 7
  let bit = 1 << (2 * cell)
  guard (s.live & bit) == 0 else { return false }
  if (s.vacant & bit) == 0 {
    s.empty = s.empty | (3 * bit)
  }
  s.height += 1
  s.live = s.live | bit
  s.vacant = s.vacant & bit.lnot()
  s.slots[cell] = v
  true
}

///|
fn Stack::pop_value(s : Stack) -> Bool {
  let cell = s.slot(0)
  guard cell >= 0 else { return false }
  let bit = 1 << (2 * cell)
  s.live = s.live & bit.lnot()
  s.vacant = s.vacant | bit
  s.height -= 1
  true
}

///|
fn Stack::read(s : Stack, i : Int32) -> Int32 {
  let cell = s.slot(i)
  guard cell >= 0 else { return -1 }
  if s.slots[cell] >= 0 {
    return s.slots[cell]
  }
  if s.inputs[cell] < 0 {
    s.inputs[cell] = s.append_value(Source(cell))
  }
  s.inputs[cell]
}

///|
/// Use the effective address computed by the lifter. Templates, if
/// present, keep their normal path and parameter bindings.
fn data_address(step : @ir.Step) -> Int32 {
  for (slot, id) in step.writes {
    if slot == @ir.FDP {
      return id
    }
  }
  -1
}

///|
fn Stack::argument(s : Stack, step : @ir.Step, arg : @x86.FloatArg) -> Int32 {
  match arg {
    Stack(i) => s.read(i)
    Constant(0) => s.append_value(Number(0x3f800000UL))
    Constant(6) => s.append_value(Number(0UL))
    Real(_, fmt) if fmt is (@fp.F32 | @fp.F64 | @fp.I16 | @fp.I32) => {
      let addr = data_address(step)
      guard addr >= 0 else { return -1 }
      s.append_value(Memory(step, addr, fmt))
    }
    _ => -1
  }
}

///|
fn single_candidate(step : @ir.Step) -> Bool {
  match step.x87 {
    Some(
      (
        Load(Real(_, @fp.F32 | @fp.F64 | @fp.I16 | @fp.I32))
        | Store(Real(_, @fp.F32 | @fp.F64 | @fp.I16 | @fp.I32 | @fp.I64), _, _)
        | Store(Stack(_), true, false)
        | Arithmetic(
          @fp.ADD
          | @fp.SUB
          | @fp.MUL
          | @fp.DIV
          | @fp.SQRT,
          _,
          _,
          _,
          _,
        )
        | Compare(_, _, _, _),
        _,
      ),
    ) => true
    _ => false
  }
}

///|
/// Require the exact lifted word projection. An environment store,
/// FWAIT or an unrelated integer step must keep its own fault boundary.
fn reads_status_ax(step : @ir.Step) -> Bool {
  let b = @ir.SLOTS
  !step.barrier &&
  !step.branches &&
  step.event is None &&
  step.stores.is_empty() &&
  step.nodes
  is [
    Literal(0xffffUL),
    Bin(And, @ir.FSW, mask),
    Literal(0xffffffffffff0000UL),
    Bin(And, 0, keep),
    Bin(Or, high, low),
    CodeAddress(pc),
  ] &&
  mask == b &&
  keep == b + 2 &&
  high == b + 3 &&
  low == b + 1 &&
  pc == step.next &&
  step.writes is [(0, ax), (@ir.PC, next)] &&
  ax == b + 4 &&
  next == b + 5
}

///|
/// An already guarded comparison can supply AX without publishing
/// the physical stack first. The next pop copies ST0 to ST1, then
/// exposes ST1. Both cells, including the popped image, retain the
/// same exact value. Earlier stores keep their own recovery stages.
fn status_pop(
  stage : SingleStage,
  steps : Array[@ir.Step],
  parts : Array[Fragment],
  next : Int32,
) -> SingleStage? {
  guard stage.exit is Test(_, _, false) &&
    stage.last.x87 is Some((Compare(_, 0, _, false), _)) &&
    stage.height >= 2 &&
    next + 1 < parts.length() else {
    return None
  }
  let i = parts[next].start
  guard parts[next].end == i + 1 &&
    parts[next + 1].start == i + 1 &&
    parts[next + 1].end == i + 2 else {
    return None
  }
  let word = steps[i]
  let pop = steps[i + 1]
  guard word.pc == stage.last.next &&
    reads_status_ax(word) &&
    pop.pc == word.next &&
    pop.x87 is Some((Store(Stack(1), true, false), opcode)) &&
    !pop.barrier &&
    !pop.branches &&
    pop.event is None else {
    return None
  }
  let top = -stage.height & 7
  let to = (top + 1) & 7
  guard stage.slots[top] >= 0 &&
    stage.slots[to] >= 0 &&
    (stage.vacant & ((1 << (2 * top)) | (1 << (2 * to)))) == 0 else {
    return None
  }
  let slots = stage.slots.copy()
  slots[to] = slots[top]
  Some({
    ..stage,
    count: stage.count + 2,
    height: stage.height - 1,
    slots,
    vacant: stage.vacant | (1 << (2 * top)),
    last: pop,
    opcode,
  })
}

///|
/// A final arithmetic result needs its own C1. Earlier results can
/// omit the direction when a later instruction will overwrite it.
/// Arithmetic requires PE to be sticky at run time.
pub fn single_x87(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
  first : Int32,
  x87~ : Map[UInt64, Int32]? = None,
  comparison_tail~ : Bool = false,
) -> (Int32, SingleExpression)? {
  guard first >= 0 && first < parts.length() else { return None }
  let start = parts[first].start
  guard steps[start].x87 is Some((initial, _)) else { return None }
  let entry = start == 0 || steps[start - 1].x87 is None
  guard initial is (Load(_) | Sign(_) | Exchange(_) | Arithmetic(_, _, _, _, _)) ||
    (entry && initial is (Store(_, _, _) | Compare(_, _, _, _))) else {
    return None
  }
  let s : Stack = {
    values: [],
    slots: FixedArray::make(8, -1),
    inputs: FixedArray::make(8, -1),
    height: 0,
    empty: 0,
    occupied: 0,
    live: 0,
    vacant: 0,
    arithmetic: false,
  }
  let stages : Array[SingleStage] = []
  let mut pending = None
  let mut wide = false
  let mut constant = None
  let limit = first + 12
  for i = first
      i < parts.length() && i < limit + comparison_tail.to_int()
      i = i + 1 {
    let index = start + i - first
    let part = parts[i]
    guard part.start == index && part.end == index + 1 else { break }
    let step = steps[index]
    if x87 is Some(table) && table.get(step.pc) is Some(evidence) {
      if (evidence & @ir.X87_REJECTED) != 0 {
        break
      }
      wide = wide || (evidence & @ir.X87_WIDE) != 0
    }
    guard !step.barrier &&
      !step.branches &&
      step.event is None &&
      (i == first || step.pc == steps[index - 1].next) &&
      step.x87 is Some((op, opcode)) &&
      (i < limit || op is Compare(_, _, _, _)) else {
      break
    }
    // Irrational constants have no exact binary32 or binary64 local.
    // Accept only the adjacent popping store and retain its 80-bit
    // image separately. No arithmetic can read a narrowed constant.
    if constant is Some(_) &&
      !(op is Store(Real(_, @fp.F32 | @fp.F64), true, false)) {
      break
    }
    let exit = match op {
      Load(Constant(k)) if i == first && k >= 1 && k <= 5 => {
        guard s.push_value(-1) else { break }
        constant = Some(k)
        Finish
      }
      Load(arg) => {
        let v = s.argument(step, arg)
        guard v >= 0 && s.push_value(v) else { break }
        Finish
      }
      Exchange(j) => {
        let a = s.read(0)
        let b = s.read(j)
        guard a >= 0 && b >= 0 else { break }
        s.slots[s.slot(0)] = b
        s.slots[s.slot(j)] = a
        Finish
      }
      Sign(abs) => {
        let a = s.read(0)
        guard a >= 0 else { break }
        s.slots[s.slot(0)] = s.append_value(Sign(a, abs))
        Finish
      }
      Arithmetic(kind, dst, arg, reverse, pop) if kind
        is (@fp.ADD | @fp.SUB | @fp.MUL | @fp.DIV | @fp.SQRT) => {
        if wide {
          break
        }
        let a = s.read(dst)
        let b = s.argument(step, arg)
        guard a >= 0 && b >= 0 else { break }
        s.arithmetic = true
        let (left, right) = if reverse { (b, a) } else { (a, b) }
        let id = s.append_value(Calculate(kind, left, right))
        s.slots[s.slot(dst)] = id
        if pop && !s.pop_value() {
          break
        }
        Rounded(id, kind, left, right)
      }
      Store(Stack(0), true, false) => {
        // A pop to itself exposes the old physical image, even when
        // the input cannot be represented as a binary32.
        guard s.pop_value() else { break }
        Finish
      }
      Store(Stack(j), pop, false) => {
        let a = s.read(0)
        guard a >= 0 else { break }
        // FST only reads ST0. Its destination may be empty on entry
        // or may have just been popped by an earlier stage.
        let cell = (j - s.height) & 7
        let bit = 1 << (2 * cell)
        s.live = s.live | bit
        s.vacant = s.vacant & bit.lnot()
        s.slots[cell] = a
        if pop && !s.pop_value() {
          break
        }
        Finish
      }
      Store(Real(_, fmt), true, false) if constant is Some(k) && fmt != @fp.BCD => {
        let addr = data_address(step)
        guard addr >= 0 && s.pop_value() else { break }
        WriteConstant(addr, fmt, k)
      }
      Store(Real(_, fmt), pop, _) if fmt
        is (@fp.F32 | @fp.F64 | @fp.I16 | @fp.I32 | @fp.I64) => {
        let addr = data_address(step)
        let v = s.read(0)
        guard v >= 0 && addr >= 0 else { break }
        if pop && !s.pop_value() {
          break
        }
        Write(addr, fmt, v)
      }
      Compare(arg, n, _, integer) => {
        let a = s.read(0)
        let b = s.argument(step, arg)
        guard a >= 0 && b >= 0 else { break }
        if n > 0 && !s.pop_value() {
          break
        }
        if n == 2 && !s.pop_value() {
          break
        }
        Test(a, b, integer)
      }
      _ => break
    }
    let stage : SingleStage = {
      count: i + 1 - first,
      height: s.height,
      limit: s.values.length(),
      slots: s.slots.copy(),
      empty: s.empty,
      occupied: s.occupied,
      vacant: s.vacant,
      arithmetic: s.arithmetic,
      exit,
      last: step,
      opcode,
    }
    if exit is WriteConstant(_, _, _) {
      pending = None
      stages.push(stage)
      break
    }
    if exit is (Write(_, _, _) | Test(_, _, _)) {
      pending = None
      stages.push(stage)
      // An inexact integer conversion adds sticky PE. End the plan
      // here so a later store cannot hide that exception or its C1.
      if exit is (Test(_, _, _) | Write(_, @fp.I16 | @fp.I32 | @fp.I64, _)) ||
        stages.length() == 4 {
        break
      }
    } else {
      pending = Some(stage)
    }
  }
  if pending is Some(stage) {
    stages.push(stage)
  }
  guard !stages.is_empty() else { return None }
  let last = stages[stages.length() - 1]
  // Keep an unsupported or profiled-out run together for masked_x87.
  // An isolated operation still publishes its own C1 or comparison.
  if last.count == 1 {
    guard entry &&
      (start + 1 == steps.length() || steps[start + 1].x87 is None) &&
      single_candidate(steps[start]) else {
      return None
    }
  }
  while s.values.length() > last.limit {
    ignore(s.values.pop())
  }
  if comparison_tail &&
    x87 is None &&
    status_pop(last, steps, parts, first + last.count) is Some(end) {
    stages[stages.length() - 1] = end
    return Some(
      (
        first + end.count,
        { values: s.values, stages, status_before_pop: true, },
      ),
    )
  }
  Some(
    (
      first + last.count,
      { values: s.values, stages, status_before_pop: false, },
    ),
  )
}

///|
/// A run of loads within one store-free part of an x87 expression.
/// Each entry has its original SSA id, displacement and byte width.
/// No instructions in a single expression can change an address input.
pub(all) struct SingleReads {
  segment : Int32
  extent : Int32
  loads : Array[(Int32, Int32, Int32)]
}

///|
/// A 16 or 32 bit address can wrap, but the wrap boundary coincides
/// with a page boundary. A one-page proof from the first effective
/// address applies to matching trims before segment addition. Check
/// the segmented span separately. Keep FS, GS and RIP-relative loads
/// on their regular paths.
fn single_terms(
  step : @ir.Step,
  id : Int32,
) -> (Int32, Int32, Int32, Int32, UInt64, UInt64)? {
  let (segment, id) = if id >= @ir.SLOTS &&
    step.nodes[id - @ir.SLOTS] is Bin(Add, seg, inner) &&
    seg >= @ir.DATA_BASES &&
    seg < @ir.DATA_BASES + 4 {
    (seg, inner)
  } else {
    (-1, id)
  }
  let (address, mask) = if id >= @ir.SLOTS &&
    step.nodes[id - @ir.SLOTS] is Bin(And, a, m) &&
    m >= @ir.SLOTS &&
    step.nodes[m - @ir.SLOTS] is Literal(k) &&
    k is (0xffffUL | 0xffffffffUL) {
    (a, k)
  } else {
    (id, 0xffffffffffffffffUL)
  }
  guard address_terms(step, address) is Some((base, index, scale, d)) else {
    return None
  }
  Some((segment, base, index, scale, d, mask))
}

///|
pub fn single_reads(
  values : Array[SingleValue],
  first : Int32,
  limit : Int32,
) -> SingleReads? {
  guard first + 1 < limit &&
    values[first] is Memory(step, id, _) &&
    single_terms(step, id) is Some((segment, base, index, scale, start, mask)) else {
    return None
  }
  let loads = []
  let mut extent = 0
  for i = first; i < limit; i = i + 1 {
    guard values[i] is Memory(s, a, fmt) else { continue }
    let offset = if i == first {
      0
    } else {
      guard single_terms(s, a) is Some((seg, b, x, shift, d, m)) &&
        seg == segment &&
        b == base &&
        x == index &&
        shift == scale &&
        m == mask else {
        break
      }
      let delta = (d - start) & mask
      guard delta < 4096UL else { break }
      delta.to_int()
    }
    let width = match fmt {
      @fp.I16 => 2
      @fp.F64 => 8
      _ => 4
    }
    guard offset + width <= 4096 else { break }
    extent = extent.max(offset + width)
    loads.push((i, offset, width))
  }
  if loads.length() >= 2 {
    Some({ segment, extent, loads, })
  } else {
    None
  }
}

///|
/// Every binary32 value accepted by the expression is a finite
/// normal word or signed zero. Its immediately forwarded reload
/// cannot take a numerical exit. Keep both stores if any other
/// input, conversion or calculation could need an intermediate
/// checkpoint. In particular a second load can form a read group
/// which no longer uses the first store's local.
pub fn SingleExpression::overwritten_word(
  plan : SingleExpression,
  k : Int32,
  location : (@ir.Step, Int32) -> Int32?,
) -> Bool {
  guard k + 1 < plan.stages.length() else { return false }
  let first = plan.stages[k]
  let next = plan.stages[k + 1]
  guard first.exit is Write(a, @fp.F32, _) &&
    next.exit is Write(b, @fp.F32, _) &&
    location(first.last, a) is Some(offset) &&
    location(next.last, b) == Some(offset) else {
    return false
  }
  let mut forwarded = false
  for i = first.limit; i < next.limit; i = i + 1 {
    match plan.values[i] {
      Sign(_, _) | Number(_) => ()
      Memory(step, id, @fp.F32) if !forwarded &&
        location(step, id) == Some(offset) => forwarded = true
      _ => return false
    }
  }
  true
}

///|
/// A transfer or comparison need not narrow its inputs to binary32.
/// Every signed dword is exact in binary64. Restrict this representation
/// to expressions with no rounded result, including intermediate stores.
pub fn SingleExpression::double_transfers(plan : SingleExpression) -> Bool {
  plan.stages.all(s => {
    !s.arithmetic && s.exit is (Write(_, @fp.F64, _) | Finish | Test(_, _, _))
  }) &&
  plan.values.any(v => v is (Source(_) | Memory(_, _, @fp.I32 | @fp.F64)))
}
