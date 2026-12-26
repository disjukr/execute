// SPDX-License-Identifier: MIT

///|
/// No register is written twice or used as a changing source. Leave
/// the final trip to the native handlers for all flags, including the
/// incoming carry preserved by a chain of INC and DEC instructions.
fn Block::fold_masks(self : Block, frame : UInt64, n : UInt64) -> Unit {
  for i = 0; i < self.words.length() - 6; i = i + 3 {
    let word = self.words[i]
    let flags = @tape.detail(word)
    let x = @frame.read_slot(frame, @tape.dst(word))
    let y = if (flags & @tape.IMMEDIATE) != 0 {
      self.words[i + 2]
    } else {
      @frame.read_slot(frame, (word.to_int() >> 16) & 255)
    }
    let value = match flags & 7 {
      @tape.ADD => x + n * y
      @tape.SUB => x - n * y
      @tape.OR => x | y
      @tape.AND => x & y
      _ => if (n & 1UL) != 0UL { x ^ y } else { x }
    }
    @frame.write_slot(
      frame,
      @tape.dst(word),
      value & @ir.mask(@tape.bytes(word) * 8),
    )
  }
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
      Sum(add, true) => @frame.read_slot(frame, add.counter) & add.mask
      Masked(counter, mask) => @frame.read_slot(frame, counter) & mask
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
      let start = @frame.read_slot(frame, counter) & mask
      let n = @bounds.induction_prefix(start, limit)
      if n == 0UL {
        return self.words
      }
      self.fold_masks(frame, n)
      @frame.write_slot(frame, counter, start - n)
      group.words[3] = n * self.size
    }
    Sum(add, _) => {
      let n = add.fold_prefix(limit, i => @frame.read_slot(frame, i), (i, x) => {
        @frame.write_slot(frame, i, x)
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
