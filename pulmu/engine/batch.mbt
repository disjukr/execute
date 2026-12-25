// SPDX-License-Identifier: MIT

///|
extern "wasm" fn can_lease() -> Bool = "frame" "canLease"

///|
extern "wasm" fn read_slot(frame : UInt64, slot : Int32) -> UInt64 = "frame" "readSlot"

///|
extern "wasm" fn write_slot(
  frame : UInt64,
  slot : Int32,
  value : UInt64,
) -> Unit = "frame" "writeSlot"

///|
priv enum Repeat {
  Sum(@ir.Induction, Bool)
  Masked(Int32, UInt64)
  Local(UInt64)
}

///|
priv struct Batch {
  words : FixedArray[UInt64]
  kind : Repeat
}

///|
fn kind(word : UInt64) -> Int32 {
  word.to_int() & 255
}

///|
fn dst(word : UInt64) -> Int32 {
  (word.to_int() >> 8) & 255
}

///|
fn bytes(word : UInt64) -> Int32 {
  (word >> 24).to_int() & 255
}

///|
fn base_reg(word : UInt64) -> Int32 {
  (word >> 32).to_int() & 4095
}

///|
fn detail(word : UInt64) -> Int32 {
  (word >> 44).to_int() & 65535
}

///|
/// Only the first instruction is replaced, so an interior PC remains
/// independently executable on short budgets and permission failures.
fn group_transfers(code : FixedArray[UInt64]) -> Unit {
  for start = 0; start + 3 < code.length(); start = start + 3 {
    let head = code[start]
    let op = kind(head)
    let stack = op is (@tape.PUSH | @tape.POP)
    let base = if stack { @ir.SP } else { base_reg(head) }
    if !stack && (!(op is (@tape.LOAD | @tape.STORE)) || base >= 16) {
      continue
    }
    let bias = code[start + 1]
    let mut regs = 0UL
    let mut count = 0
    let mut span = 0
    while count < 16 && start + 3 * count < code.length() {
      let i = start + 3 * count
      let word = code[i]
      let reg = dst(word)
      if kind(word) != op || reg >= 16 || (op == @tape.POP && reg == @ir.SP) {
        break
      }
      if !stack &&
        (
          bytes(word) != 8 ||
          base_reg(word) != base ||
          detail(word) != 0 ||
          (op == @tape.LOAD && reg == base) ||
          code[i + 1] != bias + (count * 8).to_uint64()
        ) {
        break
      }
      span += (word >> 60).to_int()
      regs = regs | (reg.to_uint64() << (count * 4))
      count += 1
    }
    if count < 2 {
      continue
    }
    let end = start + count * 3
    let returning = op == @tape.POP &&
      end < code.length() &&
      kind(code[end]) == @tape.RETURN
    let direction = match op {
      @tape.STORE => 1
      @tape.PUSH => 2
      @tape.POP if returning => 3
      _ => 0
    }
    let adjust = if op == @tape.PUSH { 2 } else { stack.to_int() }
    code[start] = @tape.encode(
      @tape.TRANSFER,
      (head >> 60).to_int(),
      a=base,
      b=count - 1 + returning.to_int(),
      width=(count * 8) | direction,
      mode=adjust,
      detail=span,
    )
    code[start + 1] = if op == @tape.PUSH {
      0UL - (count * 8).to_uint64()
    } else if stack {
      0UL
    } else {
      bias
    }
    code[start + 2] = regs
    continue end
  }
}

///|
/// Only a unit decrement followed by JNZ can summarize an induction.
/// Derive the candidate from the tape and reuse the compiler's proof of
/// width, dependency and counter invariants before applying any change.
fn induction(code : FixedArray[UInt64]) -> Repeat? {
  let tail = code.length() - 6
  guard tail >= 0 && dst(code[tail + 3]) == 5 else { return None }
  let end = code[tail]
  let width = bytes(end) * 8
  guard kind(end) == @tape.ALU && width >= 32 else { return None }
  let flags = detail(end) & (@tape.FOLLOW_ZERO | @tape.INVERT_ZERO).lnot()
  let last = code[tail + 2] & @ir.mask(width)
  guard (
      (flags & @tape.KEEP_CF.lnot()) == (@tape.SUB | @tape.IMMEDIATE) &&
      last == 1UL
    ) ||
    (flags == (@tape.ADD | @tape.IMMEDIATE) && last == @ir.mask(width)) else {
    return None
  }
  let changes : Array[@ir.Increment] = []
  let mut written = 1 << dst(end)
  let mut inputs = 0
  let mut independent = true
  let mut masked = false
  for i = 0; i < tail; i = i + 3 {
    let word = code[i]
    if kind(word) == @tape.NOP {
      independent = false
      continue
    }
    if kind(word) != @tape.ALU || bytes(word) < 4 {
      return None
    }
    let info = detail(word)
    let op = info & (@tape.IMMEDIATE | @tape.KEEP_CF).lnot()
    if !(op is (@tape.ADD | @tape.SUB | @tape.AND | @tape.OR | @tape.XOR)) {
      return None
    }
    let immediate = (info & @tape.IMMEDIATE) != 0
    let src = if immediate { -1 } else { (word.to_int() >> 16) & 255 }
    let bit = 1 << dst(word)
    if (written & bit) != 0 {
      independent = false
    }
    written = written | bit
    if src >= 0 {
      inputs = inputs | (1 << src)
    }
    if op is (@tape.AND | @tape.OR | @tape.XOR) {
      masked = true
      continue
    }
    let scale = if immediate { code[i + 2] } else { 1UL }
    changes.push({
      dst: dst(word),
      src,
      scale: if op == @tape.ADD {
        scale
      } else {
        0UL - scale
      },
      mask: @ir.mask(bytes(word) * 8),
    })
  }
  independent = independent && (inputs & written) == 0
  if masked {
    guard independent else { return None }
    return Some(Masked(dst(end), @ir.mask(width)))
  }
  @ir.Induction::new(dst(end), width, changes).map(fn(plan) {
    Sum(plan, independent)
  })
}

///|
/// No register is written twice or used as a changing source. Leave
/// the final trip to the native handlers for all flags, including the
/// incoming carry preserved by a chain of INC and DEC instructions.
fn Block::fold_masks(self : Block, frame : UInt64, n : UInt64) -> Unit {
  for i = 0; i < self.words.length() - 6; i = i + 3 {
    let word = self.words[i]
    let flags = detail(word)
    let x = read_slot(frame, dst(word))
    let y = if (flags & @tape.IMMEDIATE) != 0 {
      self.words[i + 2]
    } else {
      read_slot(frame, (word.to_int() >> 16) & 255)
    }
    let value = match flags & 7 {
      @tape.ADD => x + n * y
      @tape.SUB => x - n * y
      @tape.OR => x | y
      @tape.AND => x & y
      _ => if (n & 1UL) != 0UL { x ^ y } else { x }
    }
    write_slot(frame, dst(word), value & @ir.mask(bytes(word) * 8))
  }
}

///|
/// No operation in a leased trip can trap or leave a stripe pending on
/// a host call. Every memory reference rechecks the actual page and byte
/// range before the generated loop uses its translation. A changed base
/// may end the lease at any instruction.
fn batch(
  code : FixedArray[UInt64],
  pc : UInt64,
  exit : Exit,
  leases : Bool,
) -> Batch? {
  guard exit is Branch(_, target) &&
    target == pc &&
    kind(code[code.length() - 3]) == @tape.BRANCH else {
    return None
  }
  fn body() -> FixedArray[UInt64] {
    let copy = FixedArray::make(code.length() + 4, 0UL)
    for i, word in code {
      copy[4 + i] = word
    }
    copy
  }
  if induction(code) is Some(repeat) {
    return Some({ words: body(), kind: repeat, })
  }
  let period = @ir.PUBLISH_INTERVAL / (code.length() / 3).to_uint64()
  guard leases && period > 1UL else { return None }
  let mut base = -1
  let mut low = 0L
  let mut high = 0L
  let mut rights = 0
  for i = 0; i < code.length(); i = i + 3 {
    let word = code[i]
    let access = match kind(word) {
      @tape.LOAD => 1
      @tape.STORE | @tape.STORE_IMM => 2
      @tape.ALU | @tape.CMOV | @tape.FIELD if (
          detail(word) & (@tape.MEMORY_LEFT | @tape.MEMORY_RIGHT)
        ) !=
        0 => 1
      @tape.ALU
      | @tape.CMOV
      | @tape.FIELD
      | @tape.TEST_REG
      | @tape.SET
      | @tape.NOP
      | @tape.ADDR
      | @tape.SETCC
      | @tape.SHIFT
      | @tape.COPY
      | @tape.BRANCH => continue
      _ => return None
    }
    let r = base_reg(word)
    if r >= 16 || (base >= 0 && r != base) {
      return None
    }
    let first = code[i + 1].reinterpret_as_int64()
    let last = first + bytes(word).to_int64() - 1L
    if base < 0 || first < low {
      low = first
    }
    if base < 0 || last > high {
      high = last
    }
    rights = rights | access
    base = r
  }
  guard base >= 0 && high - low < 4096L else { return None }
  let words = body()
  words[0] = (base.to_uint64() << 8) | rights.to_uint64()
  words[1] = low.reinterpret_as_uint64()
  words[2] = 4095UL - (high - low).reinterpret_as_uint64()
  Some({ words, kind: Local(period), })
}

///|
fn Block::window(
  self : Block,
  frame : UInt64,
  left : UInt64,
  threshold : Int32,
) -> FixedArray[UInt64] {
  guard self.batch is Some(group) && threshold >= 0 && left >= self.size * 2UL else {
    return self.words
  }
  // After one confirmed back edge, a complete short countdown costs
  // only one final trip. Avoid a compilation solely for its last few
  // iterations. Partial countdowns still respect the promotion credit.
  let cold = plan.visits == 1 && self.taken == 1
  if cold {
    let remaining = match group.kind {
      Sum(add, true) => read_slot(frame, add.counter) & add.mask
      Masked(counter, mask) => read_slot(frame, counter) & mask
      _ => return self.words
    }
    if remaining < 2UL || remaining > left / self.size {
      return self.words
    }
  } else if plan.visits < PREPARE_AFTER && plan.visits != COMPILING {
    return self.words
  }
  let credit = if threshold > 0 && plan.visits != COMPILING {
    let limit = if plan.shared_heat {
      threshold.min(self.check_at)
    } else {
      threshold
    }
    (limit - plan.visits).to_uint64()
  } else {
    0UL
  }
  let limit = @bounds.replay_limit(
    left,
    self.size,
    if cold {
      0UL
    } else {
      credit
    },
  )
  guard limit > 1UL else { return self.words }
  match group.kind {
    Local(period) => group.words[3] = limit.min(period)
    Masked(counter, mask) => {
      let start = read_slot(frame, counter) & mask
      let n = @bounds.induction_prefix(start, limit)
      if n == 0UL {
        return self.words
      }
      self.fold_masks(frame, n)
      write_slot(frame, counter, start - n)
      group.words[3] = n * self.size
    }
    Sum(add, _) => {
      let n = add.fold_prefix(limit, i => read_slot(frame, i), (i, x) => {
        write_slot(frame, i, x)
      })
      if n == 0UL {
        return self.words
      }
      group.words[3] = n * self.size
    }
  }
  plan.batching = true
  // The first visit was charged by plan_block. Saturate the rest at
  // the next heat check even if a cold reduction completed the loop.
  plan.credit = if credit == 0UL { 0UL } else { credit - 1UL }
  group.words
}
