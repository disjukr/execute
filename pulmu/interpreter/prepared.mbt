// SPDX-License-Identifier: MIT

///|
/// A page of warm interpreter entries belongs to exactly one immutable
/// code snapshot. Starts may overlap and need independent visit counts.
pub struct WarmPage {
  priv image : @ir.Image
  priv counts : Map[UInt64, Ref[Int32]]
  priv groups : FixedArray[FixedArray[Run?]?]
  priv mut retained : Int32
  priv mut cursor : Int32
}

///|
pub fn WarmPage::new(
  image : @ir.Image,
  counts : Map[UInt64, Ref[Int32]],
) -> WarmPage {
  { image, counts, groups: FixedArray::make(32, None), retained: 0, cursor: 0, }
}

///|
/// Number of retained instructions, including terminal transfers.
pub fn WarmPage::retained_steps(self : WarmPage) -> Int32 {
  self.retained
}

///|
priv struct Run {
  visits : Ref[Int32]
  tape : Tape?
  mut check_at : Int32
  mut samples : Int32
  mut taken : Int32
  mut trips : UInt64
  steps : FixedArray[Action]
  banks : Int32
  changed : Int32
  work : Int32
  size : UInt64
  branches : Bool
  exit : Exit
  repeat : Repeat?
}

///|
/// Read only the live run for this immutable code window. An entry
/// being compiled or displaced cannot contribute a negative sentinel.
pub fn WarmPage::weight(self : WarmPage, offset : Int32) -> UInt64 {
  guard offset >= 0 &&
    offset < 4096 &&
    self.groups[offset >> 7] is Some(group) &&
    group[offset & 127] is Some(run) &&
    run.visits.val > 0 else {
    return 0UL
  }
  let (taken, samples) = match run.exit {
    Ret(_, _, history) | Indirect(_, _, _, _, _, _, history) =>
      history.bias(self.image.base)
    _ => (run.taken, run.samples)
  }
  let weight : @ir.BlockWeight = {
    visits: run.visits.val,
    size: run.size.to_int(),
    slow: run.work > run.size.to_int(),
    taken,
    samples,
  }
  weight.pack(offset)
}

///|
/// The common branch arm normally qualifies as a root on its own.
/// Prefer an observed side exit just below that threshold. An unobserved
/// arm or an unstable indirect exit cannot sponsor an early request.
pub fn WarmPage::successor(self : WarmPage, offset : Int32) -> UInt64? {
  guard offset >= 0 &&
    offset < 4096 &&
    self.groups[offset >> 7] is Some(group) &&
    group[offset & 127] is Some(run) &&
    run.visits.val >= 16 else {
    return None
  }
  match run.exit {
    Go(dst) | Call(_, _, dst) => Some(dst)
    Branch(next, _, dst) if run.samples >= 8 => {
      let n = run.taken
      let m = run.samples - n
      if n * 8 >= run.samples && n * 4 < run.samples {
        Some(dst)
      } else if m * 8 >= run.samples && m * 4 < run.samples {
        Some(next)
      } else {
        Some(if n > m { dst } else { next })
      }
    }
    Ret(_, _, history) | Indirect(_, _, _, _, _, _, history) =>
      history.frequent()
    _ => None
  }
}

///|
/// The bias of an indirect exit belongs to the last local hint at its
/// instruction PC. Keep that PC separate from the block's first byte.
pub fn WarmPage::indirect_site(self : WarmPage, offset : Int32) -> Int32 {
  guard offset >= 0 &&
    offset < 4096 &&
    self.groups[offset >> 7] is Some(group) &&
    group[offset & 127] is Some(run) else {
    return -1
  }
  match run.exit {
    Ret(pc, _, _) | Indirect(pc, _, _, _, _, _, _) =>
      (pc - self.image.base).to_int()
    _ => -1
  }
}

///|
/// Store the terminal control transfer separately, including when it
/// is the only instruction. Next resumes at a regular instruction or
/// crosses a page boundary without consuming an additional guest step.
priv enum Exit {
  Next(UInt64)
  Go(UInt64)
  Branch(UInt64, Int32, UInt64)
  Call(UInt64, UInt64, UInt64)
  Ret(UInt64, Int32, @ir.BranchHistory)
  Indirect(UInt64, UInt64, Int32, UInt64, Bool, Bool, @ir.BranchHistory)
}

///|
fn prepare_exit(
  image : @ir.Image,
  ins : @x86.Instruction,
  pc : UInt64,
  next : UInt64,
) -> Exit {
  if ins.locked {
    return Next(pc)
  }
  let w = ins.bits
  match ins.op {
    JumpIf(cc, delta) =>
      Branch(next, cc, next + delta.to_int64().reinterpret_as_uint64())
    Jump(delta) => Go(next + delta.to_int64().reinterpret_as_uint64())
    Call(delta) if w == 64 =>
      Call(pc, next, next + delta.to_int64().reinterpret_as_uint64())
    Ret(extra) if w == 64 && image.history(pc) is Some(h) => Ret(pc, extra, h)
    Indirect(Reg(i), call) if w == 64 && image.history(pc) is Some(h) =>
      Indirect(pc, next, i, 0UL, false, call, h)
    Indirect(Mem(a), call) if w == 64 && flat(a) && image.history(pc) is Some(h) =>
      Indirect(pc, next, mode(a), bias(a, next), true, call, h)
    _ => Next(pc)
  }
}

///|
/// Each entry represents one body instruction. Only operations that can
/// fault, stop or branch need to carry a guest PC. Unusual forms keep
/// their original decoder output for the same single-step path.
priv enum Action {
  Load(UInt64, Int32, Int32, UInt64, Int32)
  LoadLane(UInt64, Int32, Int32, UInt64, Int32)
  Wide(UInt64, UInt64, Int32, Int32, UInt64, Bool, Bool)
  CopyWide(Int32, Int32)
  ClearWide(Int32)
  ShuffleDwords(Int32, Int32, Int32, Int32, Int32)
  Store(UInt64, UInt64, Int32, Int32, UInt64, Int32, Int32)
  StoreImmediate(UInt64, UInt64, UInt64, Int32, UInt64, Int32)
  Copy(Int32, Int32, UInt64)
  Set(Int32, UInt64)
  // Destination, high byte, source (-1 for immediate), source shift,
  // immediate, source mask and sign bit, final destination width.
  Field(Int32, Bool, Int32, Int32, UInt64, UInt64, UInt64, Int32)
  Exchange(Int32, Bool, Int32, Bool, Int32)
  Address(Int32, Int32, UInt64, UInt64)
  AluReg(@x86.Alu, Int32, Int32, Int32)
  AluImm(@x86.Alu, Int32, UInt64, Int32)
  CarryAlu(@x86.Alu, Int32, Int32, UInt64, Int32, FlagUse)
  Calculate(@x86.Alu, Int32, Int32, UInt64, Int32)
  TestReg(Int32, UInt64, Int32)
  TestJump(Int32, UInt64, Int32, Bool, UInt64, UInt64)
  ReadJump(
    UInt64,
    Int32,
    UInt64,
    Int32,
    Int32,
    UInt64,
    Int32,
    Bool,
    UInt64,
    UInt64,
  )
  Clear(Int32, UInt64)
  Push(UInt64, UInt64, Int32)
  Pop(UInt64, Int32)
  Transfer(UInt64, Int32, UInt64, Int32, UInt64, UInt64)
  Extend(Int32, Int32, UInt64, UInt64, UInt64)
  ReadExtend(UInt64, Int32, Int32, UInt64, Int32, UInt64, Int32, Bool)
  Unary(@x86.Alu, Int32, Int32)
  AluLoad(UInt64, @x86.Alu, Int32, Int32, UInt64, Int32)
  CompareMem(UInt64, @x86.Alu, Int32, UInt64, Int32, UInt64)
  CompareReg(UInt64, @x86.Alu, Int32, UInt64, Int32, Int32)
  Shift(@x86.ShiftKind, Int32, Int32, Int32, UInt64)
  Multiply(Int32, Int32, Int32, Int32, UInt64)
  MoveIf(Int32, Int32, Int32, Int32)
  Scalar(UInt64, Int32, Int32, Int32, Int32, UInt64)
  Packed(UInt64, Int32, Int32, Int32, UInt64, Bool)
  SetIf(Int32, Int32, Bool)
  Nop
  Lifted(UInt64)
  Other(UInt64, UInt64, @x86.Instruction)
}

///|
fn flat(a : @x86.Address) -> Bool {
  a.address_bits == 64 && a.segment is Flat
}

///|
/// Fold RIP into the constant before recording the address. A simple
/// base register keeps its native slot number (0..15). Bit 4 marks a
/// missing base, bit 5 a scaled index, then four index and two scale bits.
fn mode(a : @x86.Address) -> Int32 {
  let base = if a.base < 0 { 16 } else { a.base }
  if a.index < 0 {
    base
  } else {
    base | 32 | (a.index << 6) | (a.shift << 10)
  }
}

///|
fn bias(a : @x86.Address, next : UInt64) -> UInt64 {
  let d = a.displacement.to_int64().reinterpret_as_uint64()
  if a.base == @ir.PC {
    next + d
  } else {
    d
  }
}

///|
#inline
fn effective(v : FixedArray[UInt64], mode : Int32, d : UInt64) -> UInt64 {
  if mode < 16 {
    return v[mode] + d
  }
  let n = if (mode & 16) == 0 { v[mode & 15] + d } else { d }
  if (mode & 32) != 0 {
    n + (v[(mode >> 6) & 15] << (mode >> 10))
  } else {
    n
  }
}

///|
fn prepare(ins : @x86.Instruction, pc : UInt64, next : UInt64) -> Action {
  if ins.locked {
    return Other(pc, next, ins)
  }
  let w = ins.bits
  match ins.op {
    Move(Reg(i), Mem(a)) if w >= 32 && flat(a) =>
      Load(pc, i, mode(a), bias(a, next), w / 8)
    Move(Reg(i) | High(i) as dst, Mem(a)) if flat(a) =>
      ReadExtend(pc, i, mode(a), bias(a, next), w / 8, 0UL, w, dst is High(_))
    Move(Mem(a), Reg(i) | High(i) as src) if flat(a) =>
      Store(
        pc,
        next,
        i,
        mode(a),
        bias(a, next),
        w / 8,
        if src is High(_) {
          8
        } else {
          0
        },
      )
    Move(Mem(a), Imm(n)) if flat(a) =>
      StoreImmediate(pc, next, n & @ir.mask(w), mode(a), bias(a, next), w / 8)
    Move(Reg(i), Reg(j)) if w >= 32 => Copy(i, j, @ir.mask(w))
    Move(Reg(i), Imm(n)) if w >= 32 => Set(i, n & @ir.mask(w))
    Move(Reg(i) | High(i) as dst, Reg(j) | High(j) as src) =>
      Field(
        i,
        dst is High(_),
        j,
        if src is High(_) {
          8
        } else {
          0
        },
        0UL,
        @ir.mask(w),
        0UL,
        w,
      )
    Move(Reg(i) | High(i) as dst, Imm(n)) =>
      Field(i, dst is High(_), -1, 0, n, @ir.mask(w), 0UL, w)
    Move(Reg(i), Xmm(j)) => Copy(i, @ir.XMM + 2 * j, @ir.mask(w))
    Move(Xmm(i), Mem(a)) | ScalarMove(Xmm(i), Mem(a), _) if flat(a) =>
      LoadLane(pc, @ir.XMM + 2 * i, mode(a), bias(a, next), w / 8)
    Move(Mem(a), Xmm(i)) | ScalarMove(Mem(a), Xmm(i), _) if flat(a) =>
      Store(pc, next, @ir.XMM + 2 * i, mode(a), bias(a, next), w / 8, 0)
    VectorMove(Xmm(i), Xmm(j), _) => CopyWide(@ir.XMM + 2 * i, @ir.XMM + 2 * j)
    PackedOp(Xor, i, Xmm(j)) if i == j => ClearWide(@ir.XMM + 2 * i)
    Shuffle(i, Xmm(j), lo, hi) if dword_lanes(i, j, lo, hi)
      is Some((a, b, c, d)) => ShuffleDwords(@ir.XMM + 2 * i, a, b, c, d)
    VectorMove(Xmm(i), Mem(a), aligned) | VectorMove(Mem(a), Xmm(i), aligned) if flat(
        a,
      ) =>
      Wide(
        pc,
        next,
        @ir.XMM + 2 * i,
        mode(a),
        bias(a, next),
        aligned,
        ins.op is VectorMove(Mem(_), _, _),
      )
    Lea(Reg(i), a) if w >= 32 && flat(a) =>
      Address(i, mode(a), bias(a, next), @ir.mask(w))
    Binary(op, Reg(i), Reg(j)) if op
      is (And | Or | Xor | Add | Sub | Cmp | Test) => AluReg(op, i, j, w)
    Binary(op, Reg(i), Imm(n)) if op
      is (And | Or | Xor | Add | Sub | Cmp | Test) => AluImm(op, i, n, w)
    Binary(op, Reg(i), Reg(j)) if op is (Adc | Sbb) =>
      CarryAlu(op, i, j, 0UL, w, AllFlags)
    Binary(op, Reg(i), Imm(n)) if op is (Adc | Sbb) =>
      CarryAlu(op, i, -1, n, w, AllFlags)
    Push(Reg(i)) if w == 64 => Push(pc, next, i)
    Pop(Reg(i)) if w == 64 => Pop(pc, i)
    Extend(Reg(i), Reg(j), bits, signed) if w >= 32 =>
      Extend(
        i,
        j,
        @ir.mask(bits),
        if signed {
          1UL << (bits - 1)
        } else {
          0UL
        },
        @ir.mask(w),
      )
    Extend(Reg(i), Reg(j) | High(j) as src, bits, signed) =>
      Field(
        i,
        false,
        j,
        if src is High(_) {
          8
        } else {
          0
        },
        0UL,
        @ir.mask(bits),
        if signed {
          1UL << (bits - 1)
        } else {
          0UL
        },
        w,
      )
    Exchange(Reg(i) | High(i) as a, Reg(j) | High(j) as b) =>
      Exchange(i, a is High(_), j, b is High(_), w)
    Extend(Reg(i), Mem(a), bits, false) if w >= 32 && flat(a) =>
      Load(pc, i, mode(a), bias(a, next), bits / 8)
    Extend(Reg(i), Mem(a), bits, signed) if flat(a) =>
      ReadExtend(
        pc,
        i,
        mode(a),
        bias(a, next),
        bits / 8,
        if signed {
          1UL << (bits - 1)
        } else {
          0UL
        },
        w,
        false,
      )
    Unary(op, Reg(i)) if op is (Inc | Dec | Neg | Not) => Unary(op, i, w)
    Binary(op, Reg(i), Mem(a)) if op
      is (And | Or | Xor | Add | Sub | Cmp | Test) &&
      flat(a) => AluLoad(pc, op, i, mode(a), bias(a, next), w)
    Binary(op, Mem(a), Imm(n)) if op is (Cmp | Test) && flat(a) =>
      CompareMem(pc, op, mode(a), bias(a, next), w, n)
    Binary(op, Mem(a), Reg(j)) if op is (Cmp | Test) && flat(a) =>
      CompareReg(pc, op, mode(a), bias(a, next), w, j)
    Shift(kind, Reg(i), Imm(n), None) if kind is (Left | Right | Arithmetic) =>
      Shift(kind, i, w, -1, n)
    Shift(kind, Reg(i), Reg(j), None) if kind is (Left | Right | Arithmetic) =>
      Shift(kind, i, w, j, 0UL)
    SignedProduct(Reg(i), Reg(j), Reg(k)) => Multiply(i, w, j, k, 0UL)
    SignedProduct(Reg(i), Reg(j), Imm(n)) =>
      Multiply(i, w, j, -1, n & @ir.mask(w))
    MoveIf(cc, Reg(i), Reg(j)) => MoveIf(cc, i, j, w)
    FloatMath(op, i, Xmm(j), false) if @ir.packed_arithmetic(op, w)
      is Some(action) =>
      Packed(pc, action, @ir.XMM + 2 * i, @ir.XMM + 2 * j, 0UL, false)
    FloatMath(op, i, Mem(a), false) if flat(a) &&
      @ir.packed_arithmetic(op, w) is Some(action) =>
      Packed(pc, action, @ir.XMM + 2 * i, mode(a), bias(a, next), true)
    FloatMath(op, i, Xmm(j), true) if @ir.scalar_arithmetic(op, w) is Some(desc) => {
      let dst = @ir.XMM + 2 * i
      let src = @ir.XMM + 2 * j
      Scalar(
        pc,
        desc,
        dst,
        if op is FSqrt {
          src
        } else {
          dst
        },
        src,
        @ir.mask(w),
      )
    }
    SetIf(cc, Reg(i) | High(i) as dst) => SetIf(cc, i, dst is High(_))
    Nop => Nop
    _ => Other(pc, next, ins)
  }
}

///|
/// Installing code replaces the counter even if the image is unchanged.
pub fn WarmPage::discard(self : WarmPage, pc : UInt64) -> Unit {
  let pos = pc - self.image.base
  if pos < 4096UL &&
    self.groups[pos.to_int() >> 7] is Some(group) &&
    group[pos.to_int() & 127] is Some(run) {
    self.retained -= run.size.to_int()
    group[pos.to_int() & 127] = None
  }
}

///|
/// A page has at most one distinct instruction start per byte. Without
/// recycling, entering every suffix of a straight line would retain
/// quadratically many actions. Only overlapping runs can exhaust the
/// page's slots. Their decoded instructions and visit counts stay live.
fn WarmPage::remember(self : WarmPage, pos : Int32, run : Run) -> Unit {
  self.retained += run.size.to_int()
  while self.retained > self.groups.length() * 128 {
    let index = self.cursor
    self.cursor = (index + 1) % self.groups.length()
    if self.groups[index] is Some(group) {
      for item in group {
        if item is Some(old) {
          self.retained -= old.size.to_int()
        }
      }
      self.groups[index] = None
    }
  }
  let group = match self.groups[pos >> 7] {
    Some(group) => group
    None => {
      let group = FixedArray::make(128, None)
      self.groups[pos >> 7] = Some(group)
      group
    }
  }
  group[pos & 127] = Some(run)
}

///|
priv enum TransferKind {
  Save
  Restore
  Push
  Pop
}

///|
/// A descriptor holds sixteen four-bit GPR numbers. Longer sequences
/// continue in the next descriptor. Retain instruction indices so a
/// miss can resume at the first unexecuted instruction with no adjustment.
fn combine_transfers(steps : Array[Action], exit : Exit) -> Unit {
  let mut i = 0
  while i + 1 < steps.length() {
    let (pc, kind, base, d) = match steps[i] {
      Push(pc, _, _) => (pc, TransferKind::Push, @ir.SP, 0UL)
      Pop(pc, reg) if reg != @ir.SP => (pc, TransferKind::Pop, @ir.SP, 0UL)
      Store(pc, _, reg, b, disp, 8, 0) if b < 16 && reg < 16 =>
        (pc, TransferKind::Save, b, disp)
      Load(pc, dst, b, disp, 8) if b < 16 && dst != b =>
        (pc, TransferKind::Restore, b, disp)
      _ => {
        i += 1
        continue
      }
    }
    let mut n = 0
    let mut regs = 0UL
    while n < 16 && i + n < steps.length() {
      let reg = match steps[i + n] {
        Push(_, _, reg) if kind is Push => reg
        Pop(_, reg) if kind is Pop && reg != @ir.SP => reg
        Store(_, _, reg, b, disp, 8, 0) if kind is Save &&
          reg < 16 &&
          b == base &&
          disp == d + (8 * n).to_uint64() => reg
        // Loading the base register changes the next effective address.
        Load(_, reg, b, disp, 8) if kind is Restore &&
          b == base &&
          reg != b &&
          disp == d + (8 * n).to_uint64() => reg
        _ => break
      }
      regs = regs | (reg.to_uint64() << (4 * n))
      n += 1
    }
    if n > 1 {
      let returning = kind is Pop &&
        i + n == steps.length() &&
        exit is Ret(_, _, _)
      let bytes = (8 * n).to_uint64()
      let (tag, low, adjust) = match kind {
        Push => (2, 0UL - bytes, 0UL - bytes)
        Pop => (if returning { 3 } else { 0 }, 0UL, bytes)
        Save => (1, d, 0UL)
        Restore => (0, d, 0UL)
      }
      steps[i] = Transfer(pc, base, low, (8 * n) | tag, regs, adjust)
    }
    i += n
  }
}

///|
/// Replay reserves the entire instruction budget. Drop a flag write only
/// if every path to a fault, branch or observer passes through another
/// full flag definition. Even INC and DEC preserve the previous carry.
fn simplify_flags(steps : Array[Action]) -> Unit {
  let mut demand = FlagUse::AllFlags
  for i = steps.length() - 1; i >= 0; i = i - 1 {
    match steps[i] {
      AluReg(op, dst, src, w) => {
        if demand is OnlyCarry {
          steps[i] = CarryAlu(op, dst, src, 0UL, w, OnlyCarry)
        } else if demand is NoFlags {
          steps[i] = if op is (Test | Cmp) {
            Nop
          } else {
            Calculate(op, dst, src, 0UL, w)
          }
        } else if dst == src {
          if op is Test {
            steps[i] = TestReg(dst, @ir.mask(w), w)
          } else if op is (Xor | Sub) {
            let keep = if w >= 32 { 0UL } else { @ir.mask(w).lnot() }
            steps[i] = Clear(dst, keep)
          }
        }
        demand = NoFlags
      }
      AluImm(op, dst, n, w) => {
        if demand is OnlyCarry {
          steps[i] = CarryAlu(op, dst, -1, n, w, OnlyCarry)
        } else if demand is NoFlags {
          steps[i] = if op is (Test | Cmp) {
            Nop
          } else {
            Calculate(op, dst, -1, n, w)
          }
        } else if op is Cmp && n == 0UL {
          // Subtracting zero preserves the value and clears OF/AF/CF.
          steps[i] = TestReg(dst, @ir.mask(w), w)
        }
        demand = NoFlags
      }
      CarryAlu(op, dst, src, n, w, _) => {
        if !(demand is AllFlags) {
          steps[i] = CarryAlu(op, dst, src, n, w, demand)
        }
        demand = OnlyCarry
      }
      Unary(op, dst, w) if op is (Inc | Dec) =>
        if demand is AllFlags {
          demand = OnlyCarry
        } else {
          let kind : @x86.Alu = if op is Inc { Add } else { Sub }
          steps[i] = Calculate(kind, dst, -1, 1UL, w)
        }
      Copy(_, _, _)
      | Field(_, _, _, _, _, _, _, _)
      | Exchange(_, _, _, _, _)
      | CopyWide(_, _)
      | ClearWide(_)
      | ShuffleDwords(_, _, _, _, _)
      | Set(_, _)
      | Address(_, _, _, _)
      | Extend(_, _, _, _, _)
      | Nop
      | Unary(Not, _, _) => ()
      _ => demand = AllFlags
    }
  }
}

///|
let no_actions : FixedArray[Action] = []

///|
/// Only walk instructions already decoded by the normal execution path.
/// A fetch window beyond the current page can finish the last one.
fn WarmPage::record(
  self : WarmPage,
  pc : UInt64,
  visits : Ref[Int32],
  transfers : Bool,
  shared_heat~ : Bool = false,
  tape~ : Tape? = None,
  profile~ : Bool = false,
) -> Bool {
  let pos = (pc - self.image.base).to_int()
  if self.groups[pos >> 7] is Some(group) && group[pos & 127] is Some(_) {
    return false
  }
  let mut at = pc
  let mut tail : Exit? = None
  let steps = []
  let mut graphs = 0
  while at - self.image.base < 4096UL && self.image.known(at) is Some(fetched) {
    if tape is Some(t) && steps.length() * 3 >= t.words.length() {
      break
    }
    match fetched {
      Lifted(step) => {
        if step.branches || step.event is Some(_) {
          break
        }
        // Retain only the address so promotion can release the graph.
        steps.push(Lifted(at))
        graphs = graphs | step.state_banks()
        at = step.next
      }
      Decoded(ins) => {
        let next = at + ins.len.to_uint64()
        if tape is Some(_) && ins.op is (System(_) | Ud2) {
          break
        }
        if ins.op
          is (Jump(_) | JumpIf(_, _) | Ret(_) | Call(_) | Indirect(_, _)) {
          tail = Some(prepare_exit(self.image, ins, at, next))
          break
        }
        steps.push(prepare(ins, at, next))
        at = next
      }
    }
  }
  let exit = match tail {
    Some(e) => e
    None => Next(at)
  }
  let branches = !(exit is Next(_))
  if steps.is_empty() && !branches && tape is None {
    return false
  }
  if transfers {
    combine_transfers(steps, exit)
    if tape is Some(code) {
      code.group_transfers(steps)
    }
  }
  let repeat = repetition(steps, exit, pc, transfers)
  if tape is Some(code) {
    match repeat {
      Some(Local(span)) => code.prepare_span(span)
      Some(Sum(_)) => code.prepare_window(0UL, 0UL, 0UL)
      None => ()
    }
  }
  // The frame loop consumes only its instruction words. Keep actions
  // for reference execution and for the trace sampler. Preserve the
  // same work estimate when there is no register bank to restore.
  let keep = tape is None || profile
  let (banks, changed, complex) = if keep {
    simplify_flags(steps)
    if repeat is None {
      fuse_zero_jump(steps, exit)
    }
    prepared_state(steps, exit, graphs)
  } else {
    (0, 0, graphs != 0 || steps.any(a => a is Other(_, _, _)))
  }
  // The generated interpreter owns the final checked step too. A
  // terminal event, failed decode or IR branch is not a replay action.
  // Keep the whole stream and account for its actual retained size.
  let replay = steps.length() + branches.to_int()
  let size = if tape is Some(t) { t.words.length() / 3 } else { replay }
  let run = {
    visits,
    tape,
    samples: 0,
    taken: 0,
    trips: 0UL,
    check_at: if shared_heat {
      64
    } else {
      0x7fffffff
    },
    steps: if keep {
      FixedArray::makei(steps.length(), i => steps[i])
    } else {
      no_actions
    },
    banks,
    changed,
    work: size + (if complex || size > replay { 8 } else { 0 }),
    size: size.to_uint64(),
    branches,
    exit,
    repeat,
  }
  self.remember(pos, run)
  true
}

///|
/// The caller reserves enough budget for the whole run. Commit PC at
/// the boundary, a faulting instruction, or a store to executable memory.
fn[M : ReplayMemory] Cpu::replay(
  self : Cpu,
  bus : Bus,
  image : @ir.Image,
  run : Run,
  memory : M,
  start : Int32,
) -> UInt64 {
  let mut v = self.values
  for i = start; i < run.steps.length(); i = i + 1 {
    match run.steps[i] {
      Copy(dst, src, mask) => v[dst] = v[src] & mask
      Set(dst, n) => v[dst] = n
      Field(dst, high, src, shift, imm, mask, sign, w) => {
        let x = if src < 0 { imm } else { v[src] >> shift }
        write_field(v, dst, w, high, ((x & mask) ^ sign) - sign)
      }
      Exchange(a, ah, b, bh, w) => exchange_fields(v, a, ah, b, bh, w)
      CopyWide(dst, src) => {
        v[dst] = v[src]
        v[dst + 1] = v[src + 1]
      }
      ShuffleDwords(dst, a, b, c, d) => shuffle_dwords(v, dst, a, b, c, d)
      ClearWide(dst) => {
        v[dst] = 0UL
        v[dst + 1] = 0UL
      }
      LoadLane(pc, dst, base, d, bytes) => {
        let n = self.word(bus, effective(v, base, d), bytes)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        v[dst] = n
        v[dst + 1] = 0UL
      }
      Wide(pc, next, slot, base, d, aligned, store) => {
        let result = self.wide_move(
          bus,
          effective(v, base, d),
          aligned,
          slot,
          store,
        )
        if !(result is FallThrough) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          v[@ir.PC] = next
          return i.to_uint64() + 1UL
        }
      }
      Address(dst, base, d, mask) => v[dst] = effective(v, base, d) & mask
      Load(pc, dst, base, d, bytes) => {
        let n = memory.read_at(bus, effective(v, base, d), bytes)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        v[dst] = n
      }
      Store(pc, next, src, base, d, bytes, shift) => {
        if !memory.write_at(
            bus,
            effective(v, base, d),
            bytes,
            (v[src] >> shift) & @ir.mask(bytes * 8),
          ) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          v[@ir.PC] = next
          return i.to_uint64() + 1UL
        }
      }
      StoreImmediate(pc, next, n, base, d, bytes) => {
        if !memory.write_at(bus, effective(v, base, d), bytes, n) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          v[@ir.PC] = next
          return i.to_uint64() + 1UL
        }
      }
      AluReg(op, dst, src, bits) =>
        binary(v, op, dst, bits, v[dst] & @ir.mask(bits), v[src])
      AluImm(op, dst, n, bits) =>
        binary(v, op, dst, bits, v[dst] & @ir.mask(bits), n)
      CarryAlu(op, dst, src, n, bits, demand) => {
        let rhs = if src < 0 { n } else { v[src] }
        carry_alu(v, op, dst, rhs, bits, demand)
      }
      TestReg(dst, mask, bits) => {
        set_szp(v, v[dst] & mask, bits)
        clear_carries(v)
      }
      TestJump(dst, mask, bits, zero, next, target) =>
        return run.zero_jump(v, v[dst] & mask, bits, zero, next, target)
      ReadJump(pc, base, d, bytes, dst, mask, bits, zero, next, target) => {
        let x = memory.read_at(bus, effective(v, base, d), bytes)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if dst >= 0 {
          v[dst] = x
        }
        return run.zero_jump(v, x & mask, bits, zero, next, target)
      }
      Clear(dst, keep) => {
        v[dst] = v[dst] & keep
        set_szp(v, 0UL, 32)
        clear_carries(v)
      }
      Calculate(op, dst, src, n, bits) => {
        let rhs = if src < 0 { n } else { v[src] }
        write_gpr(v, dst, bits, binary_result(op, v[dst], rhs))
      }
      Extend(dst, src, mask, sign, limit) =>
        v[dst] = (((v[src] & mask) ^ sign) - sign) & limit
      ReadExtend(pc, dst, base, d, bytes, sign, width, high) => {
        let n = memory.read_at(bus, effective(v, base, d), bytes)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        write_field(v, dst, width, high, (n ^ sign) - sign)
      }
      AluLoad(pc, op, dst, base, d, bits) => {
        let n = memory.read_at(bus, effective(v, base, d), bits / 8)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        binary(v, op, dst, bits, v[dst] & @ir.mask(bits), n)
      }
      CompareMem(pc, op, base, d, bits, n) => {
        let x = memory.read_at(bus, effective(v, base, d), bits / 8)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        binary(v, op, -1, bits, x, n)
      }
      CompareReg(pc, op, base, d, bits, src) => {
        let x = memory.read_at(bus, effective(v, base, d), bits / 8)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        binary(v, op, -1, bits, x, v[src])
      }
      Unary(op, dst, bits) => unary(v, op, dst, bits)
      Shift(kind, dst, bits, src, n) =>
        shift(v, kind, dst, bits, if src < 0 { n } else { v[src] })
      Multiply(dst, bits, left, right, n) => {
        let mask = @ir.mask(bits)
        let rhs = if right < 0 { n } else { v[right] & mask }
        signed_product(v, dst, v[left] & mask, rhs, bits)
      }
      MoveIf(cc, dst, src, bits) =>
        write_gpr(v, dst, bits, if taken(v, cc) { v[src] } else { v[dst] })
      SetIf(cc, dst, high) =>
        write_field(v, dst, 8, high, taken(v, cc).to_uint64())
      Packed(pc, op, dst, src, d, load) => {
        let slot = if load {
          let read = self.wide_move(
            bus,
            effective(v, src, d),
            true,
            @ir.SLOTS,
            false,
          )
          if !(read is FallThrough) {
            v[@ir.PC] = pc
            return i.to_uint64()
          }
          @ir.SLOTS
        } else {
          src
        }
        if !self.packed_math(bus, pc, op, dst, slot) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
      }
      Scalar(pc, desc, dst, left, right, mask) =>
        if !self.scalar_math(
            pc,
            desc,
            dst,
            mask,
            v[left] & mask,
            v[right] & mask,
          ) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
      Nop => ()
      Transfer(pc, base, low, code, regs, adjust) => {
        guard bus.transfer is Some(transfer) &&
          transfer(bus.frame, v[base] + low, code, regs, v) != 0UL else {
          // On a split or a cold stack the first POP may still succeed.
          // The remaining POPs and RET retain their own fault PCs.
          if (code & 7) == 3 && self.pop(bus, regs.to_int() & 15, 0) {
            continue i + 1
          }
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if adjust != 0UL {
          v[@ir.SP] += adjust
        }
        if (code & 7) == 3 && run.exit is Ret(_, extra, history) {
          // The helper read the actual return PC under the same lock.
          v[@ir.SP] += (8 + extra).to_uint64()
          history.observe(v[@ir.PC])
          return run.size
        }
        continue i + (code >> 3)
      }
      Push(pc, next, src) => {
        if !self.push(bus, v[src]) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          v[@ir.PC] = next
          return i.to_uint64() + 1UL
        }
      }
      Pop(pc, dst) =>
        if !self.pop(bus, dst, 0) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
      Lifted(pc) => {
        v[@ir.PC] = pc
        guard image.known(pc) is Some(Lifted(step)) else {
          return i.to_uint64()
        }
        let ok = self.execute(step)
        self.release()
        if !ok {
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          return i.to_uint64() + 1UL
        }
        // A larger graph may have grown the temporary register file.
        v = self.values
      }
      Other(pc, next, ins) => {
        v[@ir.PC] = pc
        match self.direct(bus, ins, next) {
          Faulted | Graph => return i.to_uint64()
          Returned | Indirect => {
            if !(self.stop is CodeChanged) {
              image.observe_indirect(pc, v[@ir.PC])
            }
            return i.to_uint64() + 1UL
          }
          Fixed => return i.to_uint64() + 1UL
          FallThrough =>
            if self.stop is CodeChanged {
              return i.to_uint64() + 1UL
            }
        }
      }
    }
  }
  match run.exit {
    Next(pc) | Go(pc) => v[@ir.PC] = pc
    Branch(next, cc, target) => return run.branch(v, taken(v, cc), next, target)
    Call(pc, next, target) => {
      if !self.push(bus, next) {
        v[@ir.PC] = pc
        return run.size - 1UL
      }
      v[@ir.PC] = target
    }
    Ret(pc, extra, history) => {
      if !self.pop(bus, @ir.PC, extra) {
        v[@ir.PC] = pc
        return run.size - 1UL
      }
      history.observe(v[@ir.PC])
    }
    Indirect(pc, next, base, d, load, call, history) => {
      // Both CALL RSP and CALL [RSP] consume the old stack pointer.
      // Re-read the actual target before committing a return address.
      let target = if load {
        let addr = self.word(bus, effective(v, base, d), 8)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return run.size - 1UL
        }
        addr
      } else {
        v[base]
      }
      if call && !self.push(bus, next) {
        v[@ir.PC] = pc
        return run.size - 1UL
      }
      v[@ir.PC] = target
      if !(self.stop is CodeChanged) {
        history.observe(target)
      }
    }
  }
  run.size
}
