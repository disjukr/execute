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
  mut batch : @prepare.Batch?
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
  let set = if keep { @cache.decode_set(pc) } else { 0UL }
  if set != 0UL {
    if @cache.find_tape(
        set,
        pc,
        self.decode_mode(track),
        self.code,
        (pc - self.base).to_int(),
        decoded,
        plan.trace,
      ) {
      return self.unpack_tape(pc, count, frame)
    }
  }
  // A shared tape can reach a CPU with different page tags. Publish
  // portable arithmetic operations and check availability again when
  // executing. On checked-only private tapes, keep a bound memory handler.
  let cached = set != 0UL || @frame.can_lease()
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
    let ins = @decoder.decode(self.code, offset, self.wide) catch {
      e => {
        words.push(@tape.encode(@tape.DECODE, 0))
        words.push(@decoder.reason(e).to_uint64())
        words.push(0UL)
        break
      }
    }
    let next = at + ins.len.to_uint64()
    let (word, a, b) = if next > mask {
      (@tape.encode(@tape.HANDLER, ins.len), 0UL, 0UL)
    } else {
      @prepare.encode(ins, next, pe32=!self.wide, cached~)
    }
    let op = (word & 255UL).to_int()
    if op == @tape.BRANCH {
      @prepare.mark_zero_consumer(words, word)
    }
    words.push(word)
    // An integer suffix or changed control word ends the expression
    // even when its final result remains in a live ST register.
    if span > 0 && !(ins.op is X87(_, _)) {
      finish_span()
    }
    let mut terminal = false
    // The same x87 observations and heat credit must reach a later
    // baseline even when the tape can complete the common case.
    if op
      is (@tape.HANDLER
      | @tape.CONTROL_LOAD
      | @tape.CONTROL_STORE
      | @tape.FWAIT
      | @tape.UPDATE32
      | @tape.FLD32
      | @tape.FIST
      | @tape.FST32
      | @tape.FLD64
      | @tape.FST64
      | @tape.FILD32
      | @tape.X87_REG
      | @tape.X87_ARITH) {
      complex = true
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
    }
    if op == @tape.HANDLER {
      let record = self.bind(at, ins)
      terminal = (record[0] & TERMINAL) != 0UL
      words.push(@frame.words_pointer(record).reinterpret_as_uint().to_uint64())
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
  let leases = @frame.can_lease()
  if leases {
    @prepare.group_transfers(code)
  }
  let back_edge = exit is Branch(_, target) && target == pc
  let group = @prepare.batch(code, back_edge, leases)
  if group is None && code.length() > 3 {
    @prepare.plan_flags(code)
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
      @frame.words_pointer(code).reinterpret_as_uint().to_uint64()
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
  if @tape.kind(word) == @tape.ALU &&
    (@tape.detail(word) & @tape.KEEP_FLAGS) != 0 {
    @tape.base_reg(word)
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
