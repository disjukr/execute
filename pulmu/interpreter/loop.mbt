// SPDX-License-Identifier: MIT

///|
priv enum Repeat {
  Sum(@ir.Induction)
  Local(Span)
}

///|
/// A base may change after the last field access, or be replaced
/// by a leading load. The latter needs a check before the first
/// dependent access, while the stripe is held.
priv enum Cursor {
  Fixed
  Advance
  Follow(UInt64, Int32)
}

///|
/// low and high are inclusive displacements. No translation is
/// saved here, even for a second visit at the same guest address.
priv struct Span {
  base : Int32
  cursor : Cursor
  low : UInt64
  high : UInt64
  access : UInt64
  period : UInt64
}

///|
fn repetition(
  steps : Array[Action],
  exit : Exit,
  pc : UInt64,
  leases : Bool,
) -> Repeat? {
  guard exit is Branch(_, cc, target) && target == pc else { return None }
  if cc == 5 && induction(steps) is Some(sum) {
    return Some(Sum(sum))
  }
  guard leases else { return None }
  let period = @ir.PUBLISH_INTERVAL / (steps.length() + 1).to_uint64()
  guard period > 1UL else { return None }
  let mut written = 0
  let mut base = -1
  let mut low = 0L
  let mut high = 0L
  let mut access = 0
  let mut cursor = Cursor::Fixed
  for i, op in steps {
    let before = written
    let (reg, d, n, kind) = match op {
      Load(_, dst, r, d, n) if i == 0 && dst == r => {
        cursor = Follow(d, n)
        (r, d, n, @mmu.READ)
      }
      Load(_, dst, r, d, n) | ReadExtend(_, dst, r, d, n, _, _, _) => {
        written = written | (1 << dst)
        (r, d, n, @mmu.READ)
      }
      Store(_, _, _, r, d, n, _) | StoreImmediate(_, _, _, r, d, n) =>
        (r, d, n, @mmu.WRITE)
      AluLoad(_, alu, dst, r, d, bits) => {
        if !(alu is (Test | Cmp)) {
          written = written | (1 << dst)
        }
        (r, d, bits / 8, @mmu.READ)
      }
      CompareMem(_, _, r, d, bits, _) | CompareReg(_, _, r, d, bits, _) =>
        (r, d, bits / 8, @mmu.READ)
      AluReg(Test | Cmp, _, _, _) | AluImm(Test | Cmp, _, _, _) | Nop =>
        continue
      Exchange(a, _, b, _, _) => {
        written = written | (1 << a) | (1 << b)
        continue
      }
      Copy(dst, _, _)
      | Field(dst, _, _, _, _, _, _, _)
      | Set(dst, _)
      | AluReg(_, dst, _, _)
      | AluImm(_, dst, _, _)
      | Unary(_, dst, _)
      | Address(dst, _, _, _)
      | Extend(dst, _, _, _, _)
      | Shift(_, dst, _, _, _)
      | MoveIf(_, dst, _, _)
      | SetIf(_, dst, _)
      | Multiply(dst, _, _, _, _) => {
        written = written | (1 << dst)
        continue
      }
      // Reject other transfers, calls, helpers, barriers and traps.
      _ => return None
    }
    guard reg < 16 && (base < 0 || reg == base) && (before & (1 << reg)) == 0 else {
      return None
    }
    let first = d.reinterpret_as_int64()
    let last = first + n.to_int64() - 1L
    if base < 0 || first < low {
      low = first
    }
    if base < 0 || last > high {
      high = last
    }
    access = access | kind
    base = reg
  }
  guard base >= 0 && high - low < 4096L else { return None }
  if (written & (1 << base)) != 0 {
    guard cursor is Fixed else { return None }
    cursor = Advance
  }
  Some(
    Local({
      base,
      cursor,
      low: low.reinterpret_as_uint64(),
      high: high.reinterpret_as_uint64(),
      access: access.to_uint64(),
      period,
    }),
  )
}

///|
/// Only a live process lease for the whole span can bypass a page
/// callback. An executable alias or a miss resumes ordinary replay.
/// Publish periodically even on a back edge so a polling peer can run.
/// Return the exact instruction count. A miss retires nothing and
/// leaves both the guest frame and the visit count unchanged.
fn Cpu::repeat_local(
  self : Cpu,
  bus : Bus,
  image : @ir.Image,
  run : Run,
  pc : UInt64,
  span : Span,
  limit : UInt64,
  count_visits : Bool,
) -> UInt64 {
  guard limit > 1UL && bus.probe is Some(probe) else { return 0UL }
  let base = self.values[span.base]
  let page = (base + span.low) & @mmu.PAGE_MASK
  guard ((base + span.high) & @mmu.PAGE_MASK) == page else { return 0UL }
  let host = probe(bus.frame, page | span.access)
  guard (host & 4095UL) == 0UL else { return 0UL }
  self.values[@ir.SLOTS] = host
  self.second[@ir.SLOTS] = host
  self.acquire(bus, @ir.SLOTS)
  let cap = if limit < span.period { limit } else { span.period }
  let lease = Lease(host - page)
  let mut count = 0UL
  let mut retired = 0UL
  let last = 4095UL - (span.high - span.low)
  while count < cap {
    let start = match span.cursor {
      Fixed => 0
      Advance => {
        if self.values[span.base] + span.low - page > last {
          break
        }
        0
      }
      Follow(d, width) => {
        // The current cursor was checked on entry or by the previous
        // trip. Leave it unchanged on a miss and replay the whole
        // instruction under its ordinary mapping and fault rules.
        let next = ReplayMemory::read_at(
          lease,
          bus,
          self.values[span.base] + d,
          width,
        )
        if next + span.low - page > last {
          break
        }
        self.values[span.base] = next
        1
      }
    }
    // Every accepted action above is non-faulting once the page has
    // been checked. Run the same operations and branch on live flags.
    let n = self.replay(bus, image, run, lease, start)
    retired += n
    count += 1UL
    if n != run.size || !(self.stop is Budget) || self.values[@ir.PC] != pc {
      break
    }
  }
  self.release()
  if count_visits {
    run.visits.val += count.to_int()
  }
  retired
}

///|
/// Specialize the same instruction semantics at build time. The normal
/// path must not pay a per-operand cost for the loop-only translation.
priv trait ReplayMemory {
  fn read_at(Self, Bus, UInt64, Int32) -> UInt64
  fn write_at(Self, Bus, UInt64, Int32, UInt64) -> Bool
}

///|
impl ReplayMemory for Cpu with fn read_at(self, bus, addr, width) {
  self.word(bus, addr, width)
}

///|
impl ReplayMemory for Cpu with fn write_at(self, bus, addr, width, n) {
  self.put_word(bus, addr, width, n)
}

///|
/// The displacement from the current guest page to its host mapping
/// is valid only while holding the proven span's stripe.
priv struct Lease(UInt64)

///|
impl ReplayMemory for Lease with fn read_at(self, bus, addr, width) {
  (bus.load)(addr + self.0, width)
}

///|
impl ReplayMemory for Lease with fn write_at(self, bus, addr, width, n) {
  ignore((bus.store)(addr + self.0, width, n))
  true
}
