// SPDX-License-Identifier: MIT

///|
/// The branch remains a separate word triple. A partial slice ending
/// between a flag definition and its consumer can resume at that PC.
pub fn mark_zero_consumer(words : Array[UInt64], branch : UInt64) -> Unit {
  if words.length() < 3 {
    return
  }
  let cc = ((branch >> 8) & 15UL).to_int()
  let i = words.length() - 3
  let prev = words[i]
  if (cc == 4 || cc == 5) &&
    (prev & 255UL).to_int() is (@tape.ALU | @tape.TEST_REG) &&
    ((prev >> 44).to_int() & @tape.KEEP_FLAGS) == 0 {
    let flags = @tape.FOLLOW_ZERO |
      (if cc == 5 { @tape.INVERT_ZERO } else { 0 })
    words[i] = prev | (flags.to_uint64() << 44)
  }
}

///|
/// EFLAGS bits read by CMOVcc and SETcc. Inverting a condition does
/// not change which flags it needs.
fn condition_flags(cc : Int32) -> Int32 {
  match cc & 14 {
    0 => 0x800
    2 => 0x001
    4 => 0x040
    6 => 0x041
    8 => 0x080
    10 => 0x004
    12 => 0x880
    _ => 0x8c0
  }
}

///|
/// Walk the register-only stretches of one decoded block backwards.
/// Every exit, call, unclassified handler and possible fault observes
/// all six arithmetic flags. The bound covers every dead flag, even if
/// several different partial writes must run to kill the entire set.
pub fn plan_flags(code : FixedArray[UInt64]) -> Unit {
  let all = 0x8d5
  let mut live = all
  let mut bound = code.length()
  // Only a register ADC/SBB can consume a private carry. No fault,
  // unknown shift or other carry reader can lie on the path.
  let mut carry_use = -1
  for i = code.length() - 3; i >= 0; i = i - 3 {
    let word = code[i]
    let op = @tape.kind(word)
    let bits = @tape.detail(word)
    let register = (bits & (@tape.MEMORY_LEFT | @tape.MEMORY_RIGHT)) == 0
    let writes = match op {
      @tape.ALU if register => {
        if (bits & @tape.KEEP_FLAGS) != 0 {
          continue
        }
        let writes = if (bits & @tape.KEEP_CF) != 0 { all - 1 } else { all }
        let needed = live & writes
        if (needed & 0x41) == needed {
          // A register ALU has no address. Its mode records the last
          // mandatory overwrite. Its displacement records live flags.
          // When only carry is live, require enough fuel to reach the
          // actual consumer, even across any number of INC and DEC.
          let forward = needed == 1 && carry_use >= 0
          let distance = ((if forward { carry_use } else { bound }) - i) / 3
          if forward {
            code[carry_use] = code[carry_use] |
              (@tape.LOCAL_CF.to_uint64() << 44)
          }
          code[i + 1] = if forward {
            @tape.FORWARD_CF
          } else {
            needed.to_uint64()
          }
          code[i] = word |
            (@tape.KEEP_FLAGS.to_uint64() << 44) |
            (distance.to_uint64() << 32)
        }
        if (writes & 1) != 0 {
          carry_use = if (bits & @tape.USE_CF) != 0 { i } else { -1 }
        }
        writes
      }
      @tape.TEST_REG => {
        carry_use = -1
        all
      }
      @tape.PRODUCT if register => {
        carry_use = -1
        0x801
      }
      @tape.SHIFT if register => {
        carry_use = -1
        // CL can be zero. Only a known nonzero count kills the flags.
        let mask = if @tape.bytes(word) == 8 { 63UL } else { 31UL }
        if (bits & @tape.IMMEDIATE) == 0 || (code[i + 2] & mask) == 0UL {
          continue
        }
        all
      }
      @tape.SETCC | @tape.CMOV if register => {
        let reads = condition_flags(bits)
        if (reads & 1) != 0 {
          carry_use = -1
        }
        live = live | reads
        continue
      }
      @tape.FIELD if register => continue
      @tape.COPY | @tape.SET | @tape.NOP | @tape.ADDR => continue
      _ => {
        live = all
        carry_use = -1
        continue
      }
    }
    let preserved = all ^ writes
    if (live & preserved) == preserved {
      bound = i
    }
    live = live & preserved
    if op == @tape.ALU && (bits & @tape.USE_CF) != 0 {
      live = live | 1
    }
  }
}
