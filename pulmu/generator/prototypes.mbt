// SPDX-License-Identifier: MIT

///|
/// Use real x86 operation constructors to describe instruction forms.
/// Only the generator builds these representatives and calls the lifter.
/// GPR and SIMD numbers starting at FIRST denote explicit operands.
/// Implicit inputs remain in their architectural slots.
priv struct Catalog {
  forms : Map[UInt64, (@x86.Instruction, Bool)]
  args : FixedArray[UInt64]
}

///|
const BASE_PC = 0x1000000UL

///|
const RELATIVE = 17

///|
const EXTRA = 0x16789

///|
const FIELD = 0x5a53UL

///|
const SELECTOR = 0x6385

///|
let location : @x86.Address = {
  base: -1,
  index: -1,
  shift: 0,
  displacement: 0,
  address_bits: 0,
  segment: Flat,
}

///|
let mem : @x86.Operand = Mem(location)

///|
let r0 : @x86.Operand = Reg(@handler.FIRST)

///|
let r1 : @x86.Operand = Reg(@handler.FIRST + 1)

///|
let r2 : @x86.Operand = Reg(@handler.FIRST + 2)

///|
let x0 : @x86.Operand = Xmm(@handler.FIRST)

///|
let x1 : @x86.Operand = Xmm(@handler.FIRST + 1)

///|
let x2 : @x86.Operand = Xmm(@handler.FIRST + 2)

///|
let mm0 : @x86.Operand = Mm(@handler.FIRST)

///|
let mm1 : @x86.Operand = Mm(@handler.FIRST + 1)

///|
fn Catalog::add(
  self : Catalog,
  op : @x86.Op,
  w : Int32,
  wide~ : Bool = true,
) -> Unit {
  let ins : @x86.Instruction = { op, bits: w, locked: false, len: 1, }
  let key = @handler.bind(self.args, ins, BASE_PC, wide)
  if !self.forms.contains(key) {
    self.forms[key] = (ins, wide)
  }
}

///|
fn integers(c : Catalog, w : Int32) -> Unit {
  let dest = [r0, mem]
  let sources = [r1, mem]
  if w == 8 {
    dest.push(High(@handler.FIRST))
    sources.push(High(@handler.FIRST + 1))
  }
  for seg in @handler.segments {
    for store in [false, true] {
      c.add(MoveOffset(FIELD, seg, store), w)
    }
  }
  for d in dest {
    for s in sources {
      if d == mem && s == mem {
        continue
      }
      c.add(Move(d, s), w)
      for i in 0..<9 {
        c.add(Binary(@handler.alus[i], d, s), w)
      }
      if s != mem {
        c.add(Exchange(d, s), w)
        c.add(ExchangeAdd(d, s), w)
        c.add(CompareExchange(d, s), w)
        if d != mem {
          c.add(CompareExchange(Reg(0), s), w)
          if w == 8 {
            c.add(CompareExchange(High(0), s), w)
          }
        }
      }
    }
    for i in 9..<@handler.alus.length() {
      c.add(Unary(@handler.alus[i], d), w)
    }
    for signed in [false, true] {
      c.add(Divide(d, signed), w)
      c.add(Multiply(d, signed), w)
    }
    for k in @handler.shifts {
      if k is (DoubleLeft | DoubleRight) {
        if w != 8 {
          c.add(Shift(k, d, r1, Some(r2)), w)
        }
      } else {
        c.add(Shift(k, d, r1, None), w)
      }
    }
    if w == 8 {
      for cc in 0..<16 {
        c.add(SetIf(cc, d), w)
      }
    } else {
      for k in @handler.bits {
        c.add(BitTest(k, d, r1), w)
        c.add(BitTest(k, d, Imm(FIELD)), w)
      }
      for seg in 0..<6 {
        for load in [false, true] {
          c.add(SegmentMove(seg, d, load), w)
        }
      }
    }
  }
  for s in sources {
    c.add(Crc32(r0, s), w)
    if w == 8 {
      continue
    }
    c.add(SignedProduct(r0, r1, if s == mem { mem } else { r2 }), w)
    c.add(SignedProduct(r0, s, r2), w)
    for from in [8, 16, 32] {
      if from <= w {
        for signed in [false, true] {
          c.add(Extend(r0, s, from, signed), w)
          if from == 8 {
            c.add(Extend(r0, High(@handler.FIRST + 1), from, signed), w)
          }
        }
      }
    }
    for k in @handler.scans {
      c.add(Scan(k, r0, s), w)
    }
    for cc in 0..<16 {
      c.add(MoveIf(cc, r0, s), w)
    }
  }
  if w == 8 {
    let high = @x86.High(@handler.FIRST)
    for (a, b) in [(high, r0), (r0, high)] {
      c.add(Exchange(a, b), w)
      c.add(ExchangeAdd(a, b), w)
    }
  } else {
    c.add(Lea(r0, location), w)
    c.add(ByteSwap(r0), w)
    c.add(MoveSwap(r0, mem), w)
    c.add(MoveSwap(mem, r1), w)
    if w == 16 {
      c.add(AdjustPrivilege(r0, r1), w, wide=false)
      c.add(AdjustPrivilege(mem, r1), w, wide=false)
    }
    c.add(ExtendPair, w)
    c.add(FarJump(location), w)
  }
}

///|
fn stack_and_strings(c : Catalog, wide : Bool) -> Unit {
  for w in [16, 32, 64] {
    if !wide && w == 64 {
      continue
    }
    for d in [r0, mem] {
      c.add(Push(d), w, wide~)
      c.add(Pop(d), w, wide~)
      for call in [false, true] {
        c.add(Indirect(d, call), w, wide~)
      }
    }
    c.add(Pop(Reg(@ir.SP)), w, wide~)
    c.add(Pop(Mem({ ..location, base: @ir.SP, })), w, wide~)
    c.add(Leave, w, wide~)
    c.add(Call(RELATIVE), w, wide~)
    c.add(Ret(EXTRA), w, wide~)
    for pop in [false, true] {
      if !wide {
        c.add(StackAll(pop), w, wide~)
      }
      c.add(FlagMove(pop, true), w, wide~)
      c.add(FarReturn(EXTRA, pop), w, wide~)
      for seg in 0..<6 {
        c.add(SegmentStack(seg, pop), w, wide~)
      }
    }
  }
  for v in [false, true] {
    c.add(FlagMove(v, false), 8, wide~)
    c.add(Vzero(v), 128, wide~)
  }
  for ab in (if wide { [32, 64] } else { [16, 32] }) {
    for w in [8, 16, 32, 64] {
      if !wide && w == 64 {
        continue
      }
      for k in @handler.strings {
        for seg in @handler.segments {
          if wide && !(seg is (Flat | FS | GS)) {
            continue
          }
          for rep in [0, 0xf2, 0xf3] {
            c.add(StringOp(k, ab, seg, rep), w, wide~)
          }
        }
      }
    }
  }
}

///|
fn prototypes() -> Catalog {
  let c : Catalog = { forms: {}, args: FixedArray::make(@handler.WORDS, 0UL), }
  for
    op in [
      @x86.Nop,
      Ud2,
      Fence,
      WaitFpu,
      ReadXcr,
      Emms,
      Jump(RELATIVE),
      FarImmediate(FIELD, SELECTOR),
    ] {
    c.add(op, 32)
  }
  for ev in @handler.events {
    c.add(System(ev), 32)
  }
  for cc in 0..<16 {
    c.add(JumpIf(cc, RELATIVE), 32)
  }
  for kind in 0..<4 {
    for width in [16, 32, 64] {
      c.add(CountBranch(kind, RELATIVE), width)
    }
  }
  c.add(Xlat(location), 8)
  c.add(Salc, 8, wide=false)
  for flag in [false, true] {
    c.add(AdjustRadix(flag, FIELD), 8, wide=false)
    for subtract in [false, true] {
      c.add(DecimalAdjust(flag, subtract), 8, wide=false)
    }
  }
  for flag in [-1, 0, 1] {
    c.add(CarryFlag(flag), 1)
  }
  for w in [8, 16, 32, 64] {
    integers(c, w)
  }
  for w in [64, 128] {
    c.add(ComparePair(location), w)
  }
  for wide in [false, true] {
    c.add(Direction(wide), 32)
    stack_and_strings(c, wide)
  }
  floating_point(c)
  vectors(c)
  c
}

///|
#export_name("handlerCount")
pub fn handler_count() -> Int32 {
  prototypes().forms.length()
}

///|
#export_name("traceX87")
pub fn trace_x87() -> Unit {
  @ir.enable_x87_observation()
}
