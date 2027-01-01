// SPDX-License-Identifier: MIT

///|
/// Account actual work, including partial runs, in the same public trace
/// slots as the dispatcher. Register bank traffic remains zero.
fn Block::record(
  b : Block,
  retired : UInt64,
  next : UInt64,
  visits : Int32,
) -> Unit {
  if visits != 0 {
    counters[12] += retired
    if visits == COMPILING {
      counters[13] += retired
    } else {
      // One tape can cover visits in several sampling bands.
      // Split at each band it actually entered. When visits saturate,
      // any remaining work belongs to the final charged visit.
      let mut at = visits
      let mut left = retired
      while true {
        let (band, limit) = if at < 4 {
          (48, 4)
        } else if at < 16 {
          (49, 16)
        } else if at < 64 {
          (50, 64)
        } else if at < 256 {
          (51, 256)
        } else if at < 512 {
          (52, 512)
        } else if at < 1024 {
          (53, 1024)
        } else if at < 2048 {
          (54, 2048)
        } else {
          (55, 0)
        }
        if limit == 0 || b.count.val <= limit {
          counters[band] += left
          break
        }
        let n = (limit - at).to_uint64() * b.size
        counters[band] += n
        left -= n
        at = limit
      }
    }
    counters[17] += 1UL
    if retired < b.size {
      counters[18] += 1UL
    }
    if retired == b.size && counters[17] % 1021UL == 1UL {
      b.sample()
    }
  }
  if b.exit is Branch(_, dst) && dst == b.pc {
    if retired < b.size || retired % b.size != 0UL {
      b.trips = 0UL
      return
    }
    b.trips += retired / b.size
    if next != b.pc {
      counters[21] += 1UL
      counters[22] += b.trips
      counters[23] = counters[23].max(b.trips)
      b.trips = 0UL
    }
  }
  if retired >= b.size {
    counters[46] += if next == b.pc { retired } else { retired - b.size }
  }
}

///|
fn Block::sample(b : Block) -> Unit {
  counters[24] += 1UL
  counters[25] += b.size
  match b.exit {
    Next => ()
    Jump(_) => counters[26] += 1UL
    Branch(_, _) => counters[27] += 1UL
    Call(_) => counters[28] += 1UL
    Return => {
      counters[29] += 1UL
      if b.size <= 4UL {
        counters[43] += 1UL
      }
    }
    Indirect(call) => {
      counters[30] += 1UL
      counters[31] += call.to_uint64()
    }
  }
  for i = 0; i < b.words.length(); i = i + 3 {
    let word = b.words[i]
    let op = word.to_int() & 255
    let detail = (word >> 44).to_int() & 65535
    let mem = (detail & (@tape.MEMORY_LEFT | @tape.MEMORY_RIGHT)) != 0
    if b.exit is Branch(_, _) &&
      i + 6 == b.words.length() &&
      (
        op == @tape.TEST_REG ||
        (op == @tape.ALU && (detail & @tape.FLAGS_ONLY) != 0)
      ) {
      counters[if mem { 42 } else { 41 }] += 1UL
    }
    let index = match op {
      @tape.CONTROL_LOAD
      | @tape.LOAD
      | @tape.FLD32
      | @tape.FLD64
      | @tape.FILD32 => 32
      @tape.CONTROL_STORE
      | @tape.UPDATE32
      | @tape.STORE
      | @tape.STORE_IMM
      | @tape.FIST
      | @tape.FST32
      | @tape.FST64 => 33
      @tape.ALU | @tape.FIELD | @tape.CMOV | @tape.PRODUCT if mem => 32
      @tape.TRANSFER | @tape.TRANSFER32 => {
        let length = ((word >> 24).to_int() & 255) >> 3
        counters[34] += length.to_uint64()
        continue i + length * 3
      }
      @tape.PUSH
      | @tape.POP
      | @tape.PUSH32
      | @tape.PUSH_IMM32
      | @tape.PUSH_MEM32
      | @tape.POP32 => 35
      @tape.COPY | @tape.SET | @tape.FIELD | @tape.X87_REG => 36
      @tape.ADDR => 37
      @tape.WIDE_LOAD
      | @tape.WIDE_STORE
      | @tape.WIDE_COPY
      | @tape.LANE_LOAD
      | @tape.LANE_COPY
      | @tape.SHUFFLE
      | @tape.VECTOR_LOGIC
      | @tape.FLOAT
      | @tape.FLOAT4
      | @tape.COMPARE_FLOAT => 38
      @tape.X87_ARITH => if @tape.bytes(word) != 0 { 32 } else { 45 }
      @tape.HANDLER => 39
      @tape.DECODE | @tape.SYSTEM | @tape.TRAP => 40
      @tape.GO
      | @tape.BRANCH
      | @tape.INDIRECT
      | @tape.INDIRECT_MEM
      | @tape.INDIRECT32
      | @tape.INDIRECT_MEM32
      | @tape.CALL_MEM32
      | @tape.RETURN32
      | @tape.CALL32
      | @tape.PUSH_IP32
      | @tape.RETURN
      | @tape.CALL
      | @tape.CALL_MEM
      | @tape.PUSH_IP => continue
      _ => 45
    }
    let base = @tape.base_reg(word) & 31
    if (index == 32 || index == 33) &&
      (base == @ir.SP || base == (@tape.BASE32 | @ir.SP)) {
      counters[44] += 1UL
    }
    counters[index] += 1UL
  }
}
