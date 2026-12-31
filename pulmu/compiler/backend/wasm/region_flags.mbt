// SPDX-License-Identifier: MIT

///|
/// Public entries and internal branches share this label. A zero
/// tag still denotes the incoming frame. Assigning the PF
/// local marks the bank ready. Later labels must observe complete
/// or partial updates from this invocation.
fn Code::open_flags32(c : Code) -> Unit {
  c.get(FLAG_TAG)
  c.raw(b"\x50\x04\x40")
  for slot in @ir.CF..<(@ir.OF + 1) {
    if !c.in_frame(slot) {
      c.get(FRAME)
      c.mem(0x29, 3, slot * 8)
      c.set(VALUE + slot)
    }
  }
  c.op(0x0b)
}

///|
/// Zero means the original flags are still in the frame. After a full
/// assignment use -1 for ordinary locals and a positive recipe index
/// for a lazy value. Partial writers are fences in the region analysis.
/// All complete assignments write PF, including the scalar replay arm.
/// An edge that elides PF but carries another bit marks it explicitly.
fn Code::discard_flags(c : Code, id : Int32) -> Unit {
  if id == VALUE + @ir.PF && c.recipes is Some(_) {
    c.lit(0xffffffffffffffffUL)
    c.with_index(0x21, c.local_index(FLAG_TAG))
  }
}

///|
/// One tag and one capture bank hold the last committed arithmetic
/// definition. The first tags may cross a successful RET. Higher
/// tags are local to this body and resolve before its private results
/// are read. Identical expressions can have different lifetimes.
fn Code::return_tags(c : Code) -> Int32 {
  match c.role {
    Private({ delayed: Some(flags), .. }) => flags.programs.length()
    _ => 0
  }
}

///|
/// No architectural assignment or tag change until all faulting work
/// has completed. Capture the old register values before a parallel
/// assignment can overwrite them. Identical exit programs share code.
fn Code::delay_flags(
  c : Code,
  plan : @optimize.DeferredFlags,
  returned~ : Bool = false,
) -> Unit {
  let (cases, base) = match c.role {
    Private({ delayed: Some(flags), .. }) if returned => (flags.programs, 0)
    _ => (c.recipes.unwrap(), c.return_tags())
  }
  let mut tag = 0
  for i, existing in cases {
    if existing == plan.recover {
      tag = i + 1
      break
    }
  }
  if tag == 0 {
    cases.push(plan.recover)
    tag = cases.length()
  }
  for i, id in plan.capture {
    c.value(id)
    c.set(FLAG_COPY + i)
  }
  c.assign(plan.live)
  c.lit((base + tag).to_uint64())
  c.set(FLAG_TAG)
}

///|
/// All observable exits converge here, including a budget cut, a page
/// fault, a failed code guard and a mismatched return address. Only
/// pure integer expressions consume the frozen operands.
fn Code::recover_flags(c : Code) -> Unit {
  guard c.recipes is Some(cases) && !cases.is_empty() else { return }
  c.recipes = None
  let count = cases.length()
  for _ in 0..<(count + 1) {
    c.raw(b"\x02\x40")
  }
  c.get(FLAG_TAG)
  let base = c.return_tags()
  if base > 0 {
    c.lit(base.to_uint64())
    c.op(0x7d)
  }
  c.op(0xa7)
  c.with_index(0x0e, count + 1)
  c.uint(count)
  for i in 0..<count {
    c.uint(i)
  }
  c.uint(count)
  for i, program in cases {
    c.op(0x0b)
    c.flag_values(program, FLAG_COPY)
    if i + 1 < count {
      c.with_index(0x0c, count - i - 1)
    }
  }
  c.op(0x0b)
}

///|
fn Code::flag_values(
  c : Code,
  program : @optimize.FlagRecovery,
  captures : Int32,
) -> Unit {
  for j, node in program.nodes {
    match node {
      Parameter(arg) => c.get(captures + arg)
      _ => c.node(node, 0, @ir.SLOTS + j)
    }
    c.set(c.slot(@ir.SLOTS + j))
  }
  c.assign(program.writes)
}

///|
/// Both a completed code-aliasing store and a failed next operand
/// arrive here. At either exit the same prefix has committed.
fn Code::retire_prefix(
  c : Code,
  plan : @optimize.Prefix32,
  pc : UInt64,
  depth : Int32,
) -> Unit {
  c.raw(b"\x0c\x01\x0b")
  c.address(pc)
  c.set(VALUE + @ir.PC)
  c.retire(plan.count)
  c.with_index(0x0c, if plan.pending { 1 } else { depth + 1 })
  c.op(0x0b)
  if plan.restore is Some(program) {
    // This cold expression has its own SSA numbering. Only frozen
    // operands reach it, before the next definition can replace them.
    let constants = c.constants
    let stack = c.stack
    c.constants = None
    c.stack = None
    c.raw(b"\x0c\x01\x0b")
    c.flag_values(program, FLAG_COPY)
    c.with_index(0x0c, depth + 1)
    c.op(0x0b)
    c.constants = constants
    c.stack = stack
  }
}

///|
fn Code::begin_prefix(
  c : Code,
  plan : @optimize.Prefix32,
  s : @ir.Step,
) -> Unit {
  let writes = match plan.flags {
    Some(flags) => {
      for i, id in flags.capture {
        c.value(id)
        c.set(FLAG_COPY + i)
      }
      c.raw(b"\x02\x40\x02\x40")
      flags.live
    }
    None => s.writes
  }
  c.assign(writes.filter(w => w.0 != @ir.PC))
  c.raw(b"\x02\x40\x02\x40")
}

///|
/// Keep the actual PC for faults and side exits. A proved Jcc can use
/// its live predicate instead of comparing two relocated addresses.
fn Code::compare_pc(
  c : Code,
  target : UInt64,
  branch : @optimize.BranchFlag?,
  equal : Bool,
) -> Unit {
  if branch is Some(b) &&
    b.set != b.clear &&
    (target == b.set || target == b.clear) {
    c.value(b.slot)
    c.op(0x50)
    if (target == b.set) == equal {
      c.op(0x45)
    }
  } else {
    c.value(@ir.PC)
    c.address(target)
    c.op(if equal { 0x51 } else { 0x52 })
  }
}
