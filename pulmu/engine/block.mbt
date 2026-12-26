// SPDX-License-Identifier: MIT

///|
priv enum Exit {
  Next
  Jump(UInt64)
  Branch(UInt64, UInt64)
  Call(UInt64)
  Indirect(Bool)
  Return
}

///|
priv struct Block {
  pc : UInt64
  tail : UInt64
  exit : Exit
  mut words : FixedArray[UInt64]
  mut stream : UInt64
  mut batch : Batch?
  count : Ref[Int32]
  size : UInt64
  work : Int32
  mut check_at : Int32
  mut trips : UInt64
  mut samples : Int32
  mut taken : Int32
  mut indirect : @ir.BranchHistory?
}

///|
/// The branch remains a separate word triple. A partial slice ending
/// between a flag definition and its consumer can resume at that PC.
fn mark_zero_consumer(words : Array[UInt64], branch : UInt64) -> Unit {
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
/// Decode exactly one basic block. Common operations go straight to
/// the compact tape. Other operations carry a direct pointer to the
/// handler and operands bound by the decoder.
fn Snapshot::build(
  self : Snapshot,
  pc : UInt64,
  count : Ref[Int32],
  frame : UInt64,
  track : Bool,
  keep : Bool,
) -> Block {
  let set = if keep { decode_set(pc) } else { 0UL }
  if set != 0UL {
    if plan.trace {
      decode_counts[0] += 1UL
    }
    if self.find_tape(set, pc, track) {
      return self.unpack_tape(pc, count, frame)
    }
  }
  let mut hints : Array[Int32]? = None
  let words = []
  let mut at = pc
  let mut exit = Exit::Next
  let mut complex = false
  let mut sample = track
  let mut start = -1
  let mut span = 0
  fn finish_span() -> Unit {
    if span > 0 {
      if set != 0UL {
        let hint = start | (span << 12)
        match hints {
          Some(items) => items.push(hint)
          None => hints = Some([hint])
        }
      }
      self.expression_hint(frame, start, span)
      span = 0
    }
  }
  let mask = if self.wide { 0xffffffffffffffffUL } else { 0xffffffffUL }
  while at - self.base < 4096UL {
    let offset = (at - self.base).to_int()
    let ins = decode(self.code, offset, self.wide) catch {
      e => {
        words.push(@tape.encode(@tape.DECODE, 0))
        words.push(decode_error(e).to_uint64())
        words.push(0UL)
        break
      }
    }
    let next = at + ins.len.to_uint64()
    let (word, a, b) = if next > mask {
      (@tape.encode(@tape.HANDLER, ins.len), 0UL, 0UL)
    } else {
      prepare(ins, next)
    }
    let op = (word & 255UL).to_int()
    if op == @tape.BRANCH {
      mark_zero_consumer(words, word)
    }
    words.push(word)
    // An integer suffix or changed control word ends the expression
    // even when its final result remains in a live ST register.
    if span > 0 && !(ins.op is X87(_, _)) {
      finish_span()
    }
    let mut terminal = false
    if op == @tape.HANDLER {
      if sample {
        match ins.op {
          FloatControl(_, true, false)
          | X87(Initialize | Environment(_, true, _) | FxState(_, true), _) => {
            finish_span()
            sample = false
          }
          X87(action, _) => {
            let end = action is (Compare(_, _, _, _) | Store(_, _, _))
            if end ||
              action
              is (Load(_) | Sign(_) | Exchange(_) | Arithmetic(_, _, _, _, _)) {
              if span == 0 {
                start = offset
              }
              span += 1
              if end {
                finish_span()
              }
            } else {
              finish_span()
            }
          }
          _ => ()
        }
      }
      let record = self.bind(at, ins)
      terminal = (record[0] & TERMINAL) != 0UL
      words.push(words_pointer(record).reinterpret_as_uint().to_uint64())
      complex = true
    } else {
      words.push(if op is (@tape.GO | @tape.BRANCH) { a & mask } else { a })
    }
    words.push(b)
    fn target(delta : Int32) -> UInt64 {
      (next + delta.to_int64().reinterpret_as_uint64()) & mask
    }
    match ins.op {
      Jump(d) => {
        exit = Jump(target(d))
        break
      }
      JumpIf(_, d) | CountBranch(_, d) => {
        exit = Branch(next & mask, target(d))
        break
      }
      Call(d) => {
        exit = Call(target(d))
        break
      }
      Ret(_) => {
        exit = Return
        break
      }
      Indirect(_, call) => {
        exit = Indirect(call)
        break
      }
      System(_) | Ud2 => {
        complex = true
        break
      }
      _ if terminal => break
      _ => at = next & mask
    }
  }
  finish_span()
  let code = FixedArray::makei(words.length(), i => words[i])
  if set != 0UL {
    self.share_tape(set, pc, track, at, exit, complex, code, hints)
  }
  finish_tape(pc, at, exit, count, complex, code)
}

///|
/// The same decoded block can run on a CPU with a different lease.
/// Form private groups only after reconstituting local operands.
fn finish_tape(
  pc : UInt64,
  at : UInt64,
  exit : Exit,
  count : Ref[Int32],
  complex : Bool,
  code : FixedArray[UInt64],
) -> Block {
  let size = code.length() / 3
  let leases = can_lease()
  if leases {
    group_transfers(code)
  }
  let group = batch(code, pc, exit, leases)
  if group is None && code.length() > 3 {
    plan_flags(code)
  }
  {
    pc,
    tail: at,
    exit,
    count,
    words: code,
    batch: group,
    // A single-trip plan can borrow its stream directly until the
    // snapshot releases these words. Batches have a varying window.
    stream: if group is None {
      (code.length().to_uint64() << 32) |
      words_pointer(code).reinterpret_as_uint().to_uint64()
    } else {
      0UL
    },
    size: size.to_uint64(),
    work: size + (if complex { 8 } else { 0 }),
    samples: 0,
    check_at: FIRST_CHECK,
    trips: 0UL,
    taken: 0,
    indirect: None,
  }
}

///|
fn Block::observe(self : Block, pc : UInt64, first : Bool) -> Unit {
  match self.exit {
    Return | Indirect(_) => {
      if first && self.exit is Return {
        selected.val.unwrap().image.unwrap().history.note_return()
      }
      // A tail shared by overlapping entry windows has one live
      // history. Keep the cell, never a copy of its two targets.
      if self.indirect is Some(cell) {
        cell.observe(pc)
      } else {
        let history = selected.val.unwrap().image.unwrap().history
        history.observe_indirect(self.tail, pc)
        self.indirect = history.history(self.tail)
      }
    }
    Branch(_, dst) if self.samples < 255 => {
      self.samples += 1
      if pc == dst {
        self.taken += 1
      }
    }
    _ => ()
  }
}

///|
fn Block::weight(self : Block, image : Snapshot) -> UInt64 {
  if self.count.val <= 0 {
    return 0UL
  }
  let (taken, samples) = match image.history.history(self.tail) {
    Some(h) => h.bias(image.base)
    None => (self.taken, self.samples)
  }
  let w : @ir.BlockWeight = {
    visits: self.count.val,
    size: self.size.to_int(),
    slow: self.work > self.size.to_int(),
    taken,
    samples,
  }
  w.pack((self.pc - image.base).to_int())
}

///|
fn Block::successor(self : Block, image : Snapshot) -> UInt64? {
  guard self.count.val >= 16 else { return None }
  match self.exit {
    Jump(dst) | Call(dst) => Some(dst)
    Branch(next, dst) if self.samples >= 8 => {
      let n = self.taken
      let m = self.samples - n
      if n * 8 >= self.samples && n * 4 < self.samples {
        Some(dst)
      } else if m * 8 >= self.samples && m * 4 < self.samples {
        Some(next)
      } else {
        Some(if n > m { dst } else { next })
      }
    }
    Indirect(_) | Return if image.history.history(self.tail) is Some(h) =>
      h.frequent()
    _ => None
  }
}

///|
/// Return the overwrite bound on a prepared register ALU. The
/// inspection surface is stripped from the production engine.
#export_name("inspectFlagDistance")
pub fn inspect_flag_distance(offset : Int32, index : Int32) -> Int32 {
  guard selected.val is Some({ image: Some(image), .. }) &&
    image.block(offset) is Some(b) &&
    index >= 0 &&
    index < b.words.length() / 3 else {
    return -1
  }
  let word = b.words[index * 3]
  if kind(word) == @tape.ALU && (detail(word) & @tape.KEEP_FLAGS) != 0 {
    base_reg(word)
  } else {
    -1
  }
}

///|
/// Which flags can be calculated directly on a long enough slice.
#export_name("inspectFlagPlan")
pub fn inspect_flag_plan(offset : Int32, index : Int32) -> Int32 {
  if inspect_flag_distance(offset, index) > 0 &&
    selected.val is Some({ image: Some(image), .. }) &&
    image.block(offset) is Some(b) {
    b.words[index * 3 + 1].to_int()
  } else {
    -1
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
fn plan_flags(code : FixedArray[UInt64]) -> Unit {
  let all = 0x8d5
  let mut live = all
  let mut bound = code.length()
  // Only a register ADC/SBB can consume a private carry. No fault,
  // unknown shift or other carry reader can lie on the path.
  let mut carry_use = -1
  for i = code.length() - 3; i >= 0; i = i - 3 {
    let word = code[i]
    let op = kind(word)
    let bits = detail(word)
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
        let mask = if bytes(word) == 8 { 63UL } else { 31UL }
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
