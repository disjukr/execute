// SPDX-License-Identifier: MIT

///|
pub(all) enum Repeat {
  Sum(@ir.Induction, Bool)
  Masked(Int32, UInt64)
  Local(UInt64)
}

///|
pub(all) struct Batch {
  words : FixedArray[UInt64]
  kind : Repeat
}

///|
/// Only the first instruction is replaced, so an interior PC remains
/// independently executable on short budgets and permission failures.
pub fn group_transfers(code : FixedArray[UInt64]) -> Unit {
  for start = 0; start + 3 < code.length(); start = start + 3 {
    let head = code[start]
    let op = @tape.kind(head)
    let push = op is (@tape.PUSH | @tape.PUSH32)
    let stack = push || op is (@tape.POP | @tape.POP32)
    let address = @tape.base_reg(head)
    let narrow = if stack {
      op is (@tape.PUSH32 | @tape.POP32)
    } else {
      guard op is (@tape.LOAD | @tape.STORE) else { continue }
      // A single register with no scaled index. Keep the complete
      // mode for comparing sources, and only a frame slot for execution.
      if address < 16 {
        false
      } else if address >= @tape.BASE32 && address < @tape.NO_BASE32 {
        true
      } else {
        continue
      }
    }
    let stride = if narrow { 4 } else { 8 }
    let base = if stack {
      @ir.SP
    } else if narrow {
      address & 7
    } else {
      address
    }
    let bias = code[start + 1]
    // Comparing -4, 0, 4 in the packed form must not carry a bit
    // into the segment slot. A real offset wrap is checked at runtime.
    let mask = if narrow { 0xffffffffUL } else { 0xffffffffffffffffUL }
    let mut regs = 0UL
    let mut count = 0
    let mut span = 0
    while count < 16 && start + 3 * count < code.length() {
      let i = start + 3 * count
      let word = code[i]
      let reg = @tape.dst(word)
      if @tape.kind(word) != op ||
        reg >= 16 ||
        (stack && (narrow || !push) && reg == @ir.SP) {
        break
      }
      if !stack &&
        (
          @tape.bytes(word) != stride ||
          @tape.base_reg(word) != address ||
          @tape.detail(word) != 0 ||
          (op == @tape.LOAD && reg == base) ||
          code[i + 1] !=
          (
            (bias & mask.lnot()) |
            ((bias + (count * stride).to_uint64()) & mask)
          )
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
      @tape.kind(code[end]) == @tape.RETURN
    let direction = match op {
      @tape.STORE => 1
      @tape.PUSH | @tape.PUSH32 => 2
      @tape.POP if returning => 3
      _ => 0
    }
    let adjust = if push { 2 } else { stack.to_int() }
    // Width counts frame slots in bytes. The low three bits are
    // direction and the dword tag, matching the adapter's ABI.
    code[start] = @tape.encode(
      if narrow {
        @tape.TRANSFER32
      } else {
        @tape.TRANSFER
      },
      (head >> 60).to_int(),
      a=base,
      b=count - 1 + returning.to_int(),
      width=(count * 8) | direction | (narrow.to_int() << 2),
      mode=adjust,
      detail=span,
    )
    if stack {
      let d = if push { 0UL - (count * stride).to_uint64() } else { 0UL }
      code[start + 1] = if narrow {
        segmented_bias(@ir.DATA_BASES + 2, d)
      } else {
        d
      }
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
  guard tail >= 0 && @tape.dst(code[tail + 3]) == 5 else { return None }
  let end = code[tail]
  let width = @tape.bytes(end) * 8
  guard @tape.kind(end) == @tape.ALU && width >= 32 else { return None }
  let flags = @tape.detail(end) & (@tape.FOLLOW_ZERO | @tape.INVERT_ZERO).lnot()
  let last = code[tail + 2] & @ir.mask(width)
  guard (
      (flags & @tape.KEEP_CF.lnot()) == (@tape.SUB | @tape.IMMEDIATE) &&
      last == 1UL
    ) ||
    (flags == (@tape.ADD | @tape.IMMEDIATE) && last == @ir.mask(width)) else {
    return None
  }
  let changes : Array[@ir.Increment] = []
  let mut written = 1 << @tape.dst(end)
  let mut inputs = 0
  let mut independent = true
  let mut masked = false
  for i = 0; i < tail; i = i + 3 {
    let word = code[i]
    if @tape.kind(word) == @tape.NOP {
      independent = false
      continue
    }
    if @tape.kind(word) != @tape.ALU || @tape.bytes(word) < 4 {
      return None
    }
    let info = @tape.detail(word)
    let op = info & (@tape.IMMEDIATE | @tape.KEEP_CF).lnot()
    if !(op is (@tape.ADD | @tape.SUB | @tape.AND | @tape.OR | @tape.XOR)) {
      return None
    }
    let immediate = (info & @tape.IMMEDIATE) != 0
    let src = if immediate { -1 } else { (word.to_int() >> 16) & 255 }
    let bit = 1 << @tape.dst(word)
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
      dst: @tape.dst(word),
      src,
      scale: if op == @tape.ADD {
        scale
      } else {
        0UL - scale
      },
      mask: @ir.mask(@tape.bytes(word) * 8),
    })
  }
  independent = independent && (inputs & written) == 0
  if masked {
    guard independent else { return None }
    return Some(Masked(@tape.dst(end), @ir.mask(width)))
  }
  @ir.Induction::new(@tape.dst(end), width, changes).map(fn(plan) {
    Sum(plan, independent)
  })
}

///|
/// No operation in a leased trip can trap or leave a stripe pending on
/// a host call. Every memory reference rechecks the actual page and byte
/// range before the generated loop uses its translation. A changed base
/// may end the lease at any instruction.
pub fn batch(
  code : FixedArray[UInt64],
  back_edge : Bool,
  leases : Bool,
) -> Batch? {
  fn body() -> FixedArray[UInt64] {
    let copy = FixedArray::make(code.length() + 4, 0UL)
    for i, word in code {
      copy[4 + i] = word
    }
    copy
  }
  if leases &&
    code.length() == 3 &&
    @tape.kind(code[0]) == @tape.HANDLER &&
    @tape.bytes(code[0]) != 0 {
    let words = body()
    words[1] = @tape.bytes(code[0]).to_uint64()
    return Some({ words, kind: Local(@ir.PUBLISH_INTERVAL), })
  }
  guard back_edge && @tape.kind(code[code.length() - 3]) == @tape.BRANCH else {
    return None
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
  let mut bias = 0UL
  for i = 0; i < code.length(); i = i + 3 {
    let word = code[i]
    let access = match @tape.kind(word) {
      @tape.LOAD => 1
      @tape.STORE | @tape.STORE_IMM => 2
      @tape.ALU | @tape.CMOV | @tape.FIELD if (
          @tape.detail(word) & (@tape.MEMORY_LEFT | @tape.MEMORY_RIGHT)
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
    let r = @tape.base_reg(word)
    // A dword offset wraps independently of its segment. The
    // descriptor is only a prediction. Each access checks the actual
    // translated address, including a changing base or wrapped index.
    let selector = r & 31
    let segmented = selector >= @tape.BASE32 && selector <= @tape.NO_BASE32
    if (!segmented && r >= 16) ||
      (
        base >= 0 &&
        (r != base || (segmented && code[i + 1] >> 32 != bias >> 32))
      ) {
      return None
    }
    let first = if segmented {
      code[i + 1].to_int().to_int64()
    } else {
      code[i + 1].reinterpret_as_int64()
    }
    let last = first + @tape.bytes(word).to_int64() - 1L
    if base < 0 || first < low {
      low = first
      bias = code[i + 1]
    }
    if base < 0 || last > high {
      high = last
    }
    rights = rights | access
    base = r
  }
  guard base >= 0 && high - low < 4096L else { return None }
  let words = body()
  words[0] = (base.to_uint64() << 32) | rights.to_uint64()
  words[1] = bias
  words[2] = 4095UL - (high - low).reinterpret_as_uint64()
  Some({ words, kind: Local(period), })
}
