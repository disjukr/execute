// SPDX-License-Identifier: MIT

///|
/// Both execution tiers periodically release data locks, measured
/// in guest instructions, even if a polling loop keeps branching.
pub const PUBLISH_INTERVAL = 1024UL

///|
/// Scalar slots are unsigned 64-bit values. Flags that frequently have
/// different lifetimes are separate. Each XMM occupies two adjacent slots.
pub const SP = 4

///|
pub const PC = 16

///|
pub const CF = 17

///|
pub const PF = 18

///|
pub const AF = 19

///|
pub const ZF = 20

///|
pub const SF = 21

///|
pub const OF = 22

///|
pub const REST = 23

///|
pub const FS_BASE = 24

///|
pub const GS_BASE = 25

///|
pub const XMM = 26

///|
pub const MXCSR = 58

///|
pub const FCW = 59

///|
pub const FSW = 60

///|
pub const FTW = 61

///|
/// ES, CS, SS, DS, FS and GS in x86 segment-register order.
pub const SEGMENTS = 62

///|
pub const FIP = 68

///|
pub const FDP = 69

///|
pub const FOP = 70

///|
/// Compatibility and long-mode code selectors in the low two words.
/// The high dword is the complement of the compatibility CS limit.
/// A flat Windows code segment has a zero bias.
pub const CODE_SELECTORS = 71

///|
/// The eight physical x87 registers retain all 80 bits in two slots each.
pub const ST = 72

///|
/// Upper 128 bits of each YMM register. XMM aliases the low half.
pub const YMM_HIGH = 88

///|
pub const DATA_BASES = 120

///|
pub const SLOTS = 124

///|
/// Register banks for the typed interpreter adapter. Keep PC separate
/// so a warm link can supply it without reloading the frame.
pub const LOW_GPRS = 1

///|
pub const VECTOR_STATE = 2

///|
pub const SYSTEM_STATE = 4

///|
pub const HIGH_GPRS = 8

///|
pub const PC_STATE = 16

///|
pub const FLAG_STATE = 32

///|
pub const EXTRA_STATE = 64

///|
pub const SCALAR_STATE = 121

///|
pub const ALL_STATE = 127

///|
/// Return zero for an absent operand or an SSA temporary. Vector
/// state includes MXCSR. Extended state includes the high YMM lanes.
pub fn state_group(slot : Int32) -> Int32 {
  if slot < 0 || slot >= SLOTS {
    0
  } else if slot < 8 {
    LOW_GPRS
  } else if slot < PC {
    HIGH_GPRS
  } else if slot == PC {
    PC_STATE
  } else if slot < REST {
    FLAG_STATE
  } else if slot < XMM {
    EXTRA_STATE
  } else if slot < FCW {
    VECTOR_STATE
  } else {
    SYSTEM_STATE
  }
}

///|
#derive(Eq, Hash)
pub(all) enum Binary {
  Add
  Mul
  Sub
  And
  Or
  Xor
  Shl
  Shr
  Sar
  Eq
  Lt
}

///|
/// Inputs 0..SLOTS-1 are the incoming state. Each node defines one
/// new value. Check translates the entire access before the first load
/// or store, including both halves of a 128-bit access.
#derive(Eq, Hash)
pub(all) enum Node {
  Literal(UInt64)
  // A compiler input. Entry templates bind a register or a constant.
  // Tier 0 address templates bind an effective address plus an
  // optional SSA adjustment before address-size truncation.
  Parameter(Int32)
  // Relative to the image when code is relocated. Never an ordinary integer constant.
  CodeAddress(UInt64)
  Assist(Int32, Int32, Int32, Int32, Int32, Int32, Int32)
  FloatEval(Int32, Int32, Int32, Int32, Int32, Int32)
  FloatMeta(Int32)
  // One packed SSE arithmetic operation. Its value is the combined
  // exception mask. Adjacent projections read the two XMM halves.
  Float4(Int32, Int32, Int32, Int32, Int32, Int32)
  Float4Half(Int32, Bool)
  FloatBinary(@x86.FloatOp, Int32, Int32, Int32)
  Int32ToDouble(Int32, Bool)
  SignExtend(Int32, Int32) // source, width of the low field (8, 16 or 32)
  Quotient(Int32, Int32, Int32)
  Bin(Binary, Int32, Int32)
  Select(Int32, Int32, Int32)
  Bit(Int32, Int32) // source, immediate bit index
  EvenParity(Int32)
  // Left operand, right operand, truncated result. Overflow also
  // carries the sign-bit position and subtraction mode.
  Auxiliary(Int32, Int32, Int32)
  Overflow(Int32, Int32, Int32, Int32, Bool)
  Count(@x86.ScanKind, Int32)
  Swizzle(Int32, Int32, Int32)
  Shuffle(Int32, Int32, Int32, Int32, UInt64)
  Narrow(Int32, Bool, Int32, Int32)
  MoveMask(Int32, Int32, Int32)
  PackedShift(@x86.ShiftKind, Int32, Int32, Int32)
  Lanes(@x86.Packed, Int32, Int32, Int32)
  ByteSwap(Int32, Int32)
  Carry(Int32, Int32, UInt64, Int32)
  Borrow(Int32, Int32, Int32)
  SkipIfZero(Int32, UInt64)
  // Alternate retirement before the normal destinations and stores.
  // The write list, including the resume PC, is a parallel assignment.
  CommitIf(Int32, Array[(Int32, Int32)])
  TrapIf(Int32, Int32)
  Check(Int32, Int32, Bool, Bool)
  Load(Int32, Int32, Int32)
}

///|
pub(all) struct Store {
  address : Int32
  offset : Int32
  bytes : Int32
  value : Int32
}

///|
/// Commit only after every possible fault. Register assignments at this
/// boundary are simultaneous (including exchanges and indirect calls).
pub(all) struct Step {
  nodes : Array[Node]
  writes : Array[(Int32, Int32)]
  stores : Array[Store]
  pc : UInt64
  next : UInt64
  branches : Bool
  barrier : Bool
  event : @x86.Event?
  // Original instruction for guarded x87 expression selection. Only
  // meaningful on an individual, unmodified lift.
  mut x87 : (@x86.FpuOp, Int32)?
  // Builder-only handle for a writable operand already translated by read.
  mut rmw : (@x86.Address, Int32, Int32)?
}

///|
/// One checked address, one read and a store back to the same bytes.
/// Holding the writer's stripe across this instruction is safe only if
/// nothing in the interval can exit, call the host or take another lock.
pub fn Step::single_update(self : Step) -> Bool {
  guard self.stores.length() == 1 else { return false }
  let store = self.stores[0]
  let p = store.address - SLOTS
  guard store.offset == 0 &&
    store.bytes is (1 | 2 | 4 | 8) &&
    p >= 0 &&
    p + 1 < self.nodes.length() &&
    self.nodes[p] is Check(_, width, _, true) &&
    width == store.bytes &&
    self.nodes[p + 1] is Load(ptr, 0, len) &&
    ptr == store.address &&
    len == width else {
    return false
  }
  for i, n in self.nodes {
    if i == p || i == p + 1 {
      continue
    }
    match n {
      Literal(_)
      | Parameter(_)
      | CodeAddress(_)
      | Bin(_, _, _)
      | Bit(_, _)
      | Select(_, _, _)
      | SignExtend(_, _)
      | EvenParity(_)
      | Auxiliary(_, _, _)
      | Overflow(_, _, _, _, _)
      | Carry(_, _, _, _)
      | Borrow(_, _, _) => ()
      _ => return false
    }
  }
  true
}

///|
pub fn mask(bits : Int32) -> UInt64 {
  0xffffffffffffffffUL >> (64 - bits)
}

///|
fn Step::node(self : Step, op : Node) -> Int32 {
  let id = SLOTS + self.nodes.length()
  self.nodes.push(op)
  id
}

///|
fn Step::code_address(self : Step, value : UInt64) -> Int32 {
  self.node(CodeAddress(value))
}

///|
fn Step::lit(self : Step, n : UInt64) -> Int32 {
  self.node(Literal(n))
}

///|
fn Step::bin(self : Step, op : Binary, a : Int32, b : Int32) -> Int32 {
  self.node(Bin(op, a, b))
}

///|
fn Step::trim(self : Step, v : Int32, bits : Int32) -> Int32 {
  if bits == 64 {
    return v
  }
  let keep = mask(bits)
  // Loads and earlier truncations already yield zero-extended values.
  if v >= SLOTS {
    match self.nodes[v - SLOTS] {
      Literal(n) if (n & keep) == n => return v
      Load(_, _, width) if width * 8 <= bits => return v
      Bin(And, _, k) if k >= SLOTS &&
        self.nodes[k - SLOTS] is Literal(n) &&
        (n & keep) == n => return v
      Bin(Eq, _, _) | Bin(Lt, _, _) | Bit(_, _) | EvenParity(_) => return v
      _ => ()
    }
  }
  self.bin(And, v, self.lit(keep))
}

///|
fn Step::put(self : Step, slot : Int32, value : Int32) -> Unit {
  for i, update in self.writes {
    if update.0 == slot {
      self.writes[i] = (slot, value)
      return
    }
  }
  self.writes.push((slot, value))
}

///|
fn Step::address(
  self : Step,
  addr : @x86.Address,
  lea~ : Bool = false,
  delta~ : Int32? = None,
) -> Int32 {
  // Only a build-time handler prototype has a symbolic address size.
  // The x86 decoder always supplies 16, 32 or 64. Retain the lifter's
  // signed bit-string adjustment and the post-POP stack increment.
  if addr.address_bits == 0 {
    return self.node(Parameter(delta.unwrap_or(-1)))
  }
  // Keep a bare register as an input. Rebuilding it as 0 + base
  // costs two nodes on every ordinary load and store.
  let displacement = addr.displacement.to_int64().reinterpret_as_uint64()
  let mut v = if addr.base >= 0 {
    let base = if addr.base == PC {
      self.code_address(self.next)
    } else {
      addr.base
    }
    if displacement == 0UL {
      base
    } else {
      self.bin(Add, self.lit(displacement), base)
    }
  } else {
    self.lit(displacement)
  }
  if addr.index >= 0 {
    let idx = if addr.shift == 0 {
      addr.index
    } else {
      self.bin(Shl, addr.index, self.lit(addr.shift.to_uint64()))
    }
    v = self.bin(Add, v, idx)
  }
  if delta is Some(extra) {
    v = self.bin(Add, v, extra)
  }
  v = self.trim(v, addr.address_bits)
  if lea {
    return v
  }
  self.segment(v, addr.segment)
}

///|
/// The lifter and both kinds of prepared operand address the same
/// frame. A flat address has no segment contribution.
pub fn segment_slot(segment : @x86.Segment) -> Int32? {
  match segment {
    Flat => None
    ES => Some(DATA_BASES)
    CS => Some(DATA_BASES + 1)
    SS => Some(DATA_BASES + 2)
    DS => Some(DATA_BASES + 3)
    FS => Some(FS_BASE)
    GS => Some(GS_BASE)
  }
}

///|
fn Step::segment(self : Step, v : Int32, segment : @x86.Segment) -> Int32 {
  match segment_slot(segment) {
    None => v
    Some(slot) => self.bin(Add, slot, v)
  }
}

///|
fn Step::read(
  self : Step,
  operand : @x86.Operand,
  bits : Int32,
  write~ : Bool = false,
) -> Int32 {
  match operand {
    Reg(i) => self.trim(i, bits)
    High(i) => self.trim(self.bin(Shr, i, self.lit(8UL)), 8)
    Imm(n) => self.lit(n & mask(bits))
    Mm(i) => self.trim(self.current(ST + i * 2), bits)
    Xmm(i) => self.trim(XMM + 2 * i, bits)
    Mem(a) => {
      let ptr = self.node(Check(self.address(a), bits / 8, false, write))
      if write {
        self.rmw = Some((a, bits, ptr))
      }
      self.node(Load(ptr, 0, bits / 8))
    }
  }
}

///|
fn Step::write(
  self : Step,
  operand : @x86.Operand,
  value : Int32,
  bits : Int32,
) -> Unit {
  let v = self.trim(value, bits)
  match operand {
    Reg(i) if bits >= 32 => self.put(i, v)
    Reg(i) | High(i) => {
      // Two writes to AL and AH in the same instruction must compose.
      let mut old = i
      for (slot, updated) in self.writes {
        if slot == i {
          old = updated
        }
      }
      let shift = if operand is High(_) { 8 } else { 0 }
      let kept = self.bin(And, old, self.lit((mask(bits) << shift).lnot()))
      let inserted = if shift == 0 {
        v
      } else {
        self.bin(Shl, v, self.lit(8UL))
      }
      self.put(i, self.bin(Or, kept, inserted))
    }
    Mm(i) => {
      self.put(ST + 2 * i, v)
      self.put(ST + 2 * i + 1, self.lit(65535UL))
    }
    Xmm(i) => {
      self.put(XMM + 2 * i, v)
      self.put(XMM + 2 * i + 1, self.lit(0UL))
    }
    Mem(a) => {
      let address = match self.rmw {
        Some((addr, width, ptr)) if addr == a && width == bits => ptr
        _ => self.node(Check(self.address(a), bits / 8, false, true))
      }
      self.stores.push({ address, offset: 0, bytes: bits / 8, value: v, })
    }
    Imm(_) => abort("immediate destination")
  }
}
