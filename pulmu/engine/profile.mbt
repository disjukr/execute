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
      // The prior visit count is sampled at block entry. Charge the
      // committed prefix only, including any complete batched trips.
      let band = if visits < 4 {
        48
      } else if visits < 16 {
        49
      } else if visits < 64 {
        50
      } else if visits < 256 {
        51
      } else if visits < 512 {
        52
      } else if visits < 1024 {
        53
      } else if visits < 2048 {
        54
      } else {
        55
      }
      counters[band] += retired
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
      @tape.LOAD => 32
      @tape.STORE | @tape.STORE_IMM => 33
      @tape.ALU | @tape.FIELD | @tape.CMOV | @tape.PRODUCT if mem => 32
      @tape.TRANSFER => {
        let length = ((word >> 24).to_int() & 255) >> 3
        counters[34] += length.to_uint64()
        continue i + length * 3
      }
      @tape.PUSH | @tape.POP => 35
      @tape.COPY | @tape.SET | @tape.FIELD => 36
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
      @tape.HANDLER => 39
      @tape.DECODE | @tape.SYSTEM | @tape.TRAP => 40
      @tape.GO
      | @tape.BRANCH
      | @tape.INDIRECT
      | @tape.INDIRECT_MEM
      | @tape.RETURN
      | @tape.CALL
      | @tape.CALL_MEM
      | @tape.PUSH_IP => continue
      _ => 45
    }
    if (index == 32 || index == 33) && ((word >> 32).to_int() & 31) == @ir.SP {
      counters[44] += 1UL
    }
    counters[index] += 1UL
  }
}
