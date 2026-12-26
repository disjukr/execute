// SPDX-License-Identifier: MIT

///|
/// A balanced expression can represent each temporary by a binary32 and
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
  Test(Int32, Int32, Bool)
  Pop
}

///|
pub(all) struct SingleExpression {
  values : Array[SingleValue]
  stages : Array[SingleStage]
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
  mut arithmetic : Bool
}

///|
fn Stack::append_value(s : Stack, v : SingleValue) -> Int32 {
  let n = s.values.length()
  s.values.push(v)
  n
}

///|
/// A cell below the local pushes must be live on entry. It cannot
/// overlap an initially empty slot, including a previous temporary.
fn Stack::slot(s : Stack, i : Int32) -> Int32 {
  let cell = (i - s.height) & 7
  if i >= s.height {
    let bit = 1 << (2 * cell)
    guard (s.empty & bit) == 0 else { return -1 }
    s.occupied = s.occupied | bit
  }
  cell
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
/// Only a store or comparison that overwrites C1 may terminate an
/// arithmetic expression. PE must already be sticky at run time. A
/// sign change and an exact load, store or comparison need no PE guard.
pub fn single_x87(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
  first : Int32,
  x87~ : Map[UInt64, Int32]? = None,
) -> (Int32, SingleExpression)? {
  guard first >= 0 && first + 1 < parts.length() else { return None }
  let start = parts[first].start
  guard steps[start].x87 is Some((Load(_), _)) else { return None }
  let s : Stack = {
    values: [],
    slots: FixedArray::make(8, -1),
    inputs: FixedArray::make(8, -1),
    height: 0,
    empty: 0,
    occupied: 0,
    arithmetic: false,
  }
  let stages : Array[SingleStage] = []
  let mut complete = 0
  let mut wide = false
  for i = first; i < parts.length() && i < first + 12; i = i + 1 {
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
      step.x87 is Some((op, opcode)) else {
      break
    }
    if s.height == 0 && !(op is Load(_)) {
      break
    }
    let exit = match op {
      Load(arg) => {
        let v = s.argument(step, arg)
        guard v >= 0 && s.height < 8 else { break }
        s.height += 1
        let cell = 8 - s.height
        let mask = 3 << (2 * cell)
        guard (mask & s.occupied) == 0 else { break }
        s.empty = s.empty | mask
        s.slots[cell] = v
        continue
      }
      Exchange(j) => {
        let a = s.read(0)
        let b = s.read(j)
        guard a >= 0 && b >= 0 else { break }
        s.slots[s.slot(0)] = b
        s.slots[s.slot(j)] = a
        continue
      }
      Sign(abs) => {
        let a = s.read(0)
        guard a >= 0 else { break }
        s.slots[s.slot(0)] = s.append_value(Sign(a, abs))
        continue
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
        s.slots[s.slot(dst)] = s.append_value(Calculate(kind, left, right))
        if pop {
          s.height -= 1
          guard s.height > 0 else { break }
        }
        continue
      }
      Store(Stack(j), pop, false) => {
        let cell = s.slot(j)
        let a = s.read(0)
        guard cell >= 0 && a >= 0 else { break }
        s.slots[cell] = a
        if pop {
          s.height -= 1
        }
        if s.height != 0 {
          continue
        }
        Pop
      }
      Store(Real(_, fmt), pop, false) if fmt is (@fp.F32 | @fp.F64) => {
        let addr = data_address(step)
        guard s.height > 0 && addr >= 0 else { break }
        let v = s.read(0)
        if pop {
          s.height -= 1
        }
        Write(addr, fmt, v)
      }
      Compare(arg, n, _, integer) => {
        let a = s.read(0)
        let b = s.argument(step, arg)
        guard s.height == n && a >= 0 && b >= 0 else { break }
        s.height = 0
        Test(a, b, integer)
      }
      _ => break
    }
    stages.push({
      count: i + 1 - first,
      height: s.height,
      limit: s.values.length(),
      slots: s.slots.copy(),
      empty: s.empty,
      occupied: s.occupied,
      arithmetic: s.arithmetic,
      exit,
      last: step,
      opcode,
    })
    if s.height == 0 {
      complete = stages.length()
    }
    if !(exit is Write(_, _, _)) || stages.length() == 4 {
      break
    }
  }
  guard complete > 0 else { return None }
  while stages.length() > complete {
    ignore(stages.pop())
  }
  let last = stages[complete - 1]
  while s.values.length() > last.limit {
    ignore(s.values.pop())
  }
  Some((first + last.count, { values: s.values, stages, }))
}
