// SPDX-License-Identifier: MIT

///|
/// Immutable, CPU-local operands for one block. Slot numbers refer to
/// the Memory64 frame. They remain valid across frame rebinding.
priv struct Tape {
  words : FixedArray[UInt64]
  mut window : FixedArray[UInt64]?
  pc : UInt64
  end : UInt64
  indirect : Bool
  returns : Bool
}

///|
/// Mutable state belongs to one dispatch invocation. Do not pin a cold
/// page through the last completed block.
pub struct Stream {
  priv mut current : Tape?
  priv mut run : Run?
  priv mut remaining : UInt64
  priv mut visits : Int32
  priv mut tracked : Bool
  priv mut batching : Bool
  priv mut counting : Bool
  priv cache : @ir.DecodeCache
}

///|
pub fn Stream::new() -> Stream {
  {
    current: None,
    run: None,
    remaining: 0UL,
    visits: 0,
    tracked: false,
    batching: false,
    counting: false,
    cache: @ir.DecodeCache::new(),
  }
}

///|
fn encode_integer(
  ins : @x86.Instruction,
  next : UInt64,
  opcode : Int32,
  operation : Int32,
  lhs : @x86.Operand,
  rhs : @x86.Operand,
) -> (UInt64, UInt64, UInt64) {
  let mut detail = operation
  let mut base = 0
  let mut displacement = 0UL
  let mut immediate = 0UL
  let slow = (@tape.encode(@tape.STEP, ins.len), 0UL, 0UL)
  let a = match lhs {
    Reg(i) => i
    High(i) => {
      detail = detail | @tape.HIGH_LEFT
      i
    }
    Mem(addr) if flat(addr) && (operation & @tape.FLAGS_ONLY) != 0 => {
      detail = detail | @tape.MEMORY_LEFT
      base = mode(addr)
      displacement = bias(addr, next)
      0
    }
    _ => return slow
  }
  let b = match rhs {
    Reg(i) => i
    High(i) => {
      detail = detail | @tape.HIGH_RIGHT
      i
    }
    Imm(x) => {
      detail = detail | @tape.IMMEDIATE
      immediate = x
      0
    }
    Mem(addr) if flat(addr) => {
      detail = detail | @tape.MEMORY_RIGHT
      base = mode(addr)
      displacement = bias(addr, next)
      0
    }
    _ => return slow
  }
  (
    @tape.encode(
      opcode,
      ins.len,
      a~,
      b~,
      mode=base,
      width=ins.bits / 8,
      detail~,
    ),
    displacement,
    immediate,
  )
}

///|
fn encode_scalar(
  op : Int32,
  n : Int32,
  dst : Int32,
  src : @x86.Operand,
  next : UInt64,
  bytes : Int32,
  detail : Int32,
  aux : UInt64,
) -> (UInt64, UInt64, UInt64) {
  match src {
    Xmm(j) =>
      (
        @tape.encode(op, n, a=dst, b=@ir.XMM + j * 2, width=bytes, detail~),
        0UL,
        aux,
      )
    Reg(j) => (@tape.encode(op, n, a=dst, b=j, width=bytes, detail~), 0UL, aux)
    Mem(addr) if flat(addr) =>
      (
        @tape.encode(
          op,
          n,
          a=dst,
          mode=mode(addr),
          width=bytes,
          detail=detail | @tape.MEMORY_RIGHT,
        ),
        bias(addr, next),
        aux,
      )
    _ => (@tape.encode(@tape.STEP, n), 0UL, 0UL)
  }
}

///|
fn encode_action(
  ins : @x86.Instruction,
  pc : UInt64,
  next : UInt64,
) -> (UInt64, UInt64, UInt64) {
  let n = ins.len
  let slow = (@tape.encode(@tape.STEP, n), 0UL, 0UL)
  if ins.locked {
    return slow
  }
  match ins.op {
    SignedProduct(Reg(dst), Reg(lhs), Reg(rhs)) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          b=lhs,
          width=ins.bits / 8,
          detail=rhs,
        ),
        0UL,
        0UL,
      )
    SignedProduct(Reg(dst), Reg(lhs), Imm(x)) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          b=lhs,
          width=ins.bits / 8,
          detail=@tape.IMMEDIATE,
        ),
        0UL,
        x,
      )
    SignedProduct(Reg(dst), Reg(lhs), Mem(addr)) if flat(addr) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          b=lhs,
          width=ins.bits / 8,
          mode=mode(addr),
          detail=@tape.MEMORY_RIGHT,
        ),
        bias(addr, next),
        0UL,
      )
    SignedProduct(Reg(dst), Mem(addr), Imm(x)) if flat(addr) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          width=ins.bits / 8,
          mode=mode(addr),
          detail=@tape.MEMORY_LEFT | @tape.IMMEDIATE,
        ),
        bias(addr, next),
        x,
      )
    CompareFloat(i, src, quiet) =>
      encode_scalar(
        @tape.COMPARE_FLOAT,
        n,
        @ir.XMM + 2 * i,
        src,
        next,
        ins.bits / 8,
        quiet.to_int(),
        0UL,
      )
    Convert(dst, src, from, to, 1, truncate) if from
      is (@fp.F32 | @fp.F64 | @fp.I32 | @fp.I64) &&
      to is (@fp.F32 | @fp.F64 | @fp.I32 | @fp.I64) => {
      let dest = match dst {
        Xmm(i) => @ir.XMM + 2 * i
        Reg(i) => i
        _ => return slow
      }
      let code = @fp.code(
        if truncate {
          @fp.TRUNCATE
        } else {
          @fp.COPY
        },
        from,
        from,
        to,
        sse=true,
      )
      let bytes = if from is (@fp.F32 | @fp.I32) { 4 } else { 8 }
      // Read both inputs from src. Preserve the upper XMM lanes, or
      // zero-extend a dword converted to an integer register.
      let detail = 1 |
        (if to == @fp.F32 { 2 } else { 4 }) |
        (if to == @fp.I32 { 8 } else { 0 })
      encode_scalar(
        @tape.FLOAT,
        n,
        dest,
        src,
        next,
        bytes,
        detail,
        code.to_uint64(),
      )
    }
    System(event) =>
      (@tape.encode(@tape.SYSTEM, n), event.code().to_uint64(), 0UL)
    Ud2 => (@tape.encode(@tape.TRAP, n), 23UL, 0UL)
    MoveIf(cc, Reg(i), Reg(j)) =>
      (
        @tape.encode(@tape.CMOV, n, a=i, b=j, width=ins.bits / 8, detail=cc),
        0UL,
        0UL,
      )
    MoveIf(cc, Reg(i), Mem(a)) if flat(a) =>
      (
        @tape.encode(
          @tape.CMOV,
          n,
          a=i,
          width=ins.bits / 8,
          mode=mode(a),
          detail=cc | @tape.MEMORY_RIGHT,
        ),
        bias(a, next),
        0UL,
      )
    SetIf(cc, Reg(i) | High(i) as dst) =>
      (
        @tape.encode(
          @tape.SETCC,
          n,
          a=i,
          width=1,
          detail=cc | (if dst is High(_) { @tape.HIGH_LEFT } else { 0 }),
        ),
        0UL,
        0UL,
      )
    ScalarMove(Xmm(i), Xmm(j), clear) =>
      (
        @tape.encode(
          @tape.LANE_COPY,
          n,
          a=@ir.XMM + i * 2,
          b=@ir.XMM + j * 2,
          width=ins.bits / 8,
          detail=clear.to_int(),
        ),
        0UL,
        0UL,
      )
    Move(Xmm(i), Reg(j)) =>
      (
        @tape.encode(
          @tape.LANE_COPY,
          n,
          a=@ir.XMM + i * 2,
          b=j,
          width=ins.bits / 8,
          detail=1,
        ),
        0UL,
        0UL,
      )
    Shuffle(i, Xmm(j), lo, hi) =>
      (
        @tape.encode(@tape.SHUFFLE, n, a=@ir.XMM + i * 2, b=@ir.XMM + j * 2),
        lo & 0x1f1f1f1f1f1f1f1fUL,
        hi & 0x1f1f1f1f1f1f1f1fUL,
      )
    FloatMath(op, i, src, scalar) => {
      let desc = if scalar {
        @ir.scalar_arithmetic(op, ins.bits)
      } else {
        @ir.packed_arithmetic(op, ins.bits)
      }
      guard desc is Some(code) else { return slow }
      let opcode = if scalar { @tape.FLOAT } else { @tape.FLOAT4 }
      let detail = (op is FSqrt).to_int()
      let dst = @ir.XMM + i * 2
      encode_scalar(
        opcode,
        n,
        dst,
        src,
        next,
        ins.bits / 8,
        detail,
        code.to_uint64(),
      )
    }
    PackedOp(op, i, src) if op is (Xor | And | Or | AndNot) => {
      let detail = match op {
        Xor => 0
        And => 1
        Or => 2
        _ => 3
      }
      let dst = @ir.XMM + i * 2
      match src {
        Xmm(j) =>
          (
            @tape.encode(
              @tape.VECTOR_LOGIC,
              n,
              a=dst,
              b=@ir.XMM + j * 2,
              detail~,
            ),
            0UL,
            0UL,
          )
        Mem(addr) if flat(addr) =>
          (
            @tape.encode(
              @tape.VECTOR_LOGIC,
              n,
              a=dst,
              mode=mode(addr),
              detail=detail | @tape.MEMORY_RIGHT,
            ),
            bias(addr, next),
            0UL,
          )
        _ => slow
      }
    }
    Binary(Test, Reg(i), Reg(j)) if i == j =>
      (@tape.encode(@tape.TEST_REG, n, a=i, width=ins.bits / 8), 0UL, 0UL)
    Binary(Cmp, Reg(i), Imm(0UL)) =>
      (@tape.encode(@tape.TEST_REG, n, a=i, width=ins.bits / 8), 0UL, 0UL)
    Binary(op, lhs, rhs) => {
      let detail = match op {
        Add => @tape.ADD
        Sub => @tape.SUB
        Adc => @tape.ADD | @tape.USE_CF
        Sbb => @tape.SUB | @tape.USE_CF
        And => @tape.AND
        Test => @tape.AND | @tape.FLAGS_ONLY
        Cmp => @tape.SUB | @tape.FLAGS_ONLY
        Or => @tape.OR
        Xor => @tape.XOR
        _ => return slow
      }
      encode_integer(ins, next, @tape.ALU, detail, lhs, rhs)
    }
    Unary(op, dst) => {
      let detail = match op {
        Inc => @tape.ADD | @tape.KEEP_CF
        Dec => @tape.SUB | @tape.KEEP_CF
        Not => @tape.XOR | @tape.KEEP_FLAGS
        Neg => @tape.SUB | @tape.NEGATE
        _ => return slow
      }
      let x = if op is Not { @ir.mask(ins.bits) } else { 1UL }
      encode_integer(ins, next, @tape.ALU, detail, dst, Imm(x))
    }
    Shift(kind, dst, count, None) if kind is (Left | Right | Arithmetic) => {
      let detail = match kind {
        Left => 0
        Right => 1
        _ => 2
      }
      encode_integer(ins, next, @tape.SHIFT, detail, dst, count)
    }
    Jump(d) =>
      (
        @tape.encode(@tape.GO, n),
        next + d.to_int64().reinterpret_as_uint64(),
        0UL,
      )
    JumpIf(cc, d) =>
      (
        @tape.encode(@tape.BRANCH, n, a=cc),
        next + d.to_int64().reinterpret_as_uint64(),
        0UL,
      )
    Call(d) if ins.bits == 64 =>
      (
        @tape.encode(@tape.CALL, n),
        next + d.to_int64().reinterpret_as_uint64(),
        0UL,
      )
    Ret(delta) if ins.bits == 64 =>
      (@tape.encode(@tape.RETURN, n), (delta + 8).to_uint64(), 0UL)
    Indirect(Reg(i), call) if ins.bits == 64 =>
      (
        @tape.encode(if call { @tape.PUSH_IP } else { @tape.INDIRECT }, n, a=i),
        0UL,
        0UL,
      )
    Indirect(Mem(a), call) if ins.bits == 64 && flat(a) =>
      (
        @tape.encode(
          if call {
            @tape.CALL_MEM
          } else {
            @tape.INDIRECT_MEM
          },
          n,
          mode=mode(a),
        ),
        bias(a, next),
        0UL,
      )
    _ =>
      match prepare(ins, pc, next) {
        Field(dst, high, src, shift, x, mask, sign, w) => {
          let flags = (if src < 0 { @tape.IMMEDIATE } else { 0 }) |
            (if high { @tape.HIGH_LEFT } else { 0 }) |
            (if shift == 8 { @tape.HIGH_RIGHT } else { 0 })
          (
            @tape.encode(
              @tape.FIELD,
              n,
              a=dst,
              b=if src < 0 { 0 } else { src },
              detail=flags | (w / 8),
            ),
            mask,
            if src < 0 {
              x
            } else {
              sign
            },
          )
        }
        Extend(dst, src, mask, sign, limit) =>
          (
            @tape.encode(
              @tape.FIELD,
              n,
              a=dst,
              b=src,
              detail=if limit == 0xffffffffUL { 4 } else { 8 },
            ),
            mask,
            sign,
          )
        ReadExtend(_, dst, base, d, bytes, sign, w, high) => {
          let flags = @tape.MEMORY_RIGHT |
            (if high { @tape.HIGH_LEFT } else { 0 })
          (
            @tape.encode(
              @tape.FIELD,
              n,
              a=dst,
              width=bytes,
              mode=base,
              detail=flags | (w / 8),
            ),
            d,
            sign,
          )
        }
        Wide(_, _, slot, base, d, aligned, store) =>
          (
            @tape.encode(
              if store {
                @tape.WIDE_STORE
              } else {
                @tape.WIDE_LOAD
              },
              n,
              a=slot,
              mode=base,
              detail=aligned.to_int(),
            ),
            d,
            0UL,
          )
        LoadLane(_, dst, base, d, bytes) =>
          (
            @tape.encode(@tape.LANE_LOAD, n, a=dst, width=bytes, mode=base),
            d,
            0UL,
          )
        CopyWide(dst, src) =>
          (@tape.encode(@tape.WIDE_COPY, n, a=dst, b=src), 0UL, 0UL)
        Copy(dst, src, mask) =>
          (@tape.encode(@tape.COPY, n, a=dst, b=src), mask, 0UL)
        Set(dst, x) => (@tape.encode(@tape.SET, n, a=dst), x, 0UL)
        Nop => (@tape.encode(@tape.NOP, n), 0UL, 0UL)
        Load(_, dst, base, d, w) =>
          (@tape.encode(@tape.LOAD, n, a=dst, width=w, mode=base), d, 0UL)
        Store(_, _, src, base, d, w, shift) =>
          (
            @tape.encode(
              @tape.STORE,
              n,
              a=src,
              width=w,
              mode=base,
              detail=shift,
            ),
            d,
            0UL,
          )
        StoreImmediate(_, _, x, base, d, w) =>
          (@tape.encode(@tape.STORE_IMM, n, width=w, mode=base), d, x)
        Address(dst, base, d, mask) =>
          (@tape.encode(@tape.ADDR, n, a=dst, mode=base), d, mask)
        Push(_, _, src) => (@tape.encode(@tape.PUSH, n, a=src), 0UL, 0UL)
        Pop(_, dst) => (@tape.encode(@tape.POP, n, a=dst), 8UL, 0UL)
        _ => slow
      }
  }
}

///|
fn Stream::decode(
  self : Stream,
  image : @ir.Image,
  pc : UInt64,
  retain : Bool,
) -> Tape {
  let words = []
  let mut at = pc
  let mut indirect = false
  let mut returns = false
  while at - image.base < 4096UL {
    let fetched = image.fetch(at, retain, cache=Some(self.cache)) catch {
      e => {
        // Report a bad instruction only if execution reaches its slot.
        let reason = match e {
          Truncated => 2UL
          TooLong => 3UL
          Unsupported => 4UL
          Invalid => 5UL
        }
        words.push(@tape.encode(@tape.DECODE, 0))
        words.push(reason)
        words.push(0UL)
        break
      }
    }
    let next = match fetched {
      Decoded(ins) => at + ins.len.to_uint64()
      Lifted(step) => step.next
    }
    // The scalar register operations are mode-independent. Compatibility
    // addressing and stack operations fail the flat/64-bit guards and
    // use a checked step. Let that step also handle EIP wrapping to zero.
    let (word, a, b) = match fetched {
      Decoded(ins) if image.long_mode || next <= 0xffffffffUL =>
        encode_action(ins, at, next)
      _ => (@tape.encode(@tape.STEP, (next - at).to_int()), 0UL, 0UL)
    }
    let opcode = (word & 255UL).to_int()
    // Keep the branch in the stream. A short slice can end after the
    // flags, and a checked memory operation still needs to resume there.
    if opcode == @tape.BRANCH && words.length() >= 3 {
      let cc = ((word >> 8) & 15UL).to_int()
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
    words.push(word)
    words.push(
      if !image.long_mode && (opcode == @tape.GO || opcode == @tape.BRANCH) {
        a & 0xffffffffUL
      } else {
        a
      },
    )
    words.push(b)
    if fetched is Decoded(ins) && ins.op is (Ret(_) | Indirect(_, _)) {
      indirect = true
      returns = ins.op is Ret(_)
    }
    if opcode == @tape.STEP {
      let step = image.resolve(at, fetched, retain, None)
      if step.branches || step.event is Some(_) {
        break
      }
    } else if fetched is Decoded(ins) &&
      ins.op
      is (Jump(_)
      | JumpIf(_, _)
      | Call(_)
      | Ret(_)
      | Indirect(_, _)
      | System(_)
      | Ud2) {
      break
    }
    at = next
  }
  {
    words: FixedArray::makei(words.length(), i => words[i]),
    window: None,
    pc,
    end: at,
    indirect,
    returns,
  }
}

///|
/// Rewrite the first operation only, before publishing a retained
/// stream. Later PCs stay individually executable after a short
/// budget or a translation miss. The encoded width carries the byte
/// count and direction. A terminal RET retains its own stack delta.
fn Tape::group_transfers(self : Tape, steps : Array[Action]) -> Unit {
  let words = self.words
  for i, action in steps {
    guard action is Transfer(_, base, low, code, regs, adjust) else { continue }
    let count = code >> 3
    let returning = (code & 7) == 3
    let start = i * 3
    let end = start + count * 3
    guard end <= words.length() &&
      (
        !returning ||
        (end < words.length() && (words[end] & 255UL).to_int() == @tape.RETURN)
      ) else {
      continue
    }
    let mut span = 0
    for j in 0..<count {
      span += (words[start + j * 3] >> 60).to_int()
    }
    let stack = if adjust == 0UL { 0 } else if (code & 7) == 2 { 2 } else { 1 }
    words[start] = @tape.encode(
      @tape.TRANSFER,
      (words[start] >> 60).to_int(),
      a=base,
      b=count - 1 + returning.to_int(),
      width=code,
      mode=stack,
      detail=span,
    )
    words[start + 1] = low
    words[start + 2] = regs
  }
}

///|
/// The first three words describe the checked record. Only the fourth
/// belongs to the current invocation. The planner writes a trip cap and
/// the interpreter returns the number of instructions executed under it.
fn Tape::prepare_span(self : Tape, span : Span) -> Unit {
  for i = 0; i < self.words.length(); i = i + 3 {
    match (self.words[i] & 255UL).to_int() {
      @tape.LOAD
      | @tape.STORE
      | @tape.STORE_IMM
      | @tape.ALU
      | @tape.TEST_REG
      | @tape.FIELD
      | @tape.SET
      | @tape.NOP
      | @tape.ADDR
      | @tape.SETCC
      | @tape.CMOV
      | @tape.SHIFT
      | @tape.COPY
      | @tape.BRANCH => ()
      _ => return
    }
  }
  self.prepare_window(
    (span.base.to_uint64() << 8) | span.access,
    span.low,
    4095UL - (span.high - span.low),
  )
}

///|
/// A zero access descriptor marks a register-only folded prefix.
fn Tape::prepare_window(
  self : Tape,
  descriptor : UInt64,
  low : UInt64,
  room : UInt64,
) -> Unit {
  let body = FixedArray::make(self.words.length() + 4, 0UL)
  body[0] = descriptor
  body[1] = low
  body[2] = room
  for i, word in self.words {
    body[4 + i] = word
  }
  self.window = Some(body)
}

///|
fn Stream::batch(
  self : Stream,
  t : Tape,
  r : Run,
  threshold : Int32,
  bus : Bus,
) -> FixedArray[UInt64] {
  guard t.window is Some(body) &&
    r.repeat is Some(series) &&
    (self.visits >= PREPARE_AFTER || self.visits == COMPILING) &&
    self.remaining >= r.size * 2UL else {
    return t.words
  }
  let counting = threshold > 0 && self.visits != COMPILING
  let credit = if counting {
    (threshold.min(r.check_at) - self.visits).to_uint64()
  } else {
    0UL
  }
  let limit = @bounds.replay_limit(self.remaining, r.size, credit)
  match series {
    Local(span) => {
      let trips = limit.min(span.period)
      if trips < 2UL {
        return t.words
      }
      body[3] = trips
    }
    Sum(add) => {
      // Leave the last trip for exact flags and the exit branch. No
      // fault, memory operand or intermediate promotion is possible.
      let skipped = add.fold_prefix(
        limit,
        i => (bus.load)(bus.frame + (i * 8).to_uint64(), 8),
        (i, x) => ignore((bus.store)(bus.frame + (i * 8).to_uint64(), 8, x)),
      )
      if skipped == 0UL {
        return t.words
      }
      body[3] = skipped * r.size
    }
  }
  self.batching = true
  self.counting = counting
  body
}

///|
fn WarmPage::at(self : WarmPage, pc : UInt64) -> Run? {
  let offset = (pc - self.image.base).to_int()
  guard self.groups[offset >> 7] is Some(group) else { return None }
  group[offset & 127]
}

///|
pub fn Stream::finish(
  self : Stream,
  page : WarmPage,
  bus : Bus,
  pc : UInt64,
  remaining : UInt64,
  stop : UInt64,
) -> Unit {
  guard self.current is Some(t) else { return }
  let n = self.remaining - remaining
  let full = n == (t.words.length() / 3).to_uint64() && stop <= 1UL
  if full && self.tracked && t.indirect {
    if self.visits == 0 && t.returns {
      page.image.note_return()
    }
    // The prepared exit already owns the history for this instruction
    // in the immutable image. A cold or checked exit can lack that cell.
    match self.run {
      Some({ exit: Ret(_, _, h) | Indirect(_, _, _, _, _, _, h), .. }) =>
        h.observe(pc)
      _ => page.image.observe_indirect(t.end, pc)
    }
  }
  if self.run is Some(run) {
    let batched = if self.batching { t.window.unwrap()[3] } else { 0UL }
    if self.batching && n > run.size {
      // Charge each block entered, including the last partial trip.
      let extra = (n - 1UL) / run.size
      if self.counting {
        run.visits.val += extra.to_int()
      }
      let sampled = extra.min((255 - run.samples).to_uint64()).to_int()
      run.samples += sampled
      run.taken += sampled
    }
    if (
        full ||
        (self.batching && n > run.size && n % run.size == 0UL && stop <= 1UL)
      ) &&
      run.samples < 255 &&
      run.exit is Branch(_, _, target) {
      run.samples += 1
      if target == pc {
        run.taken += 1
      }
    }
    if bus.copies is Some(counters) &&
      (self.visits >= PREPARE_AFTER || self.visits == COMPILING) {
      record_replay(counters, self.visits, run, n, batched, t.pc, pc)
    }
  }
  self.run = None
  self.current = None
  self.batching = false
}

///|
let promote_tape : FixedArray[UInt64] = [22UL]

///|
/// A retained run owns the same counter used by promotion, deferred
/// compilation and installation. Re-read it even on a cache hit.
pub fn Stream::ready(
  self : Stream,
  page : WarmPage,
  pc : UInt64,
  remaining : UInt64,
  threshold : Int32,
  packed : FixedArray[UInt64]?,
  bus : Bus,
) -> FixedArray[UInt64]? {
  guard page.at(pc) is Some(r) && r.tape is Some(code) else { return None }
  let count = r.visits.val
  if count == INSTALLED ||
    (threshold > 0 && count >= threshold) ||
    (packed is Some(bits) && linked(bits, pc)) {
    return Some(promote_tape)
  }
  if threshold > 0 &&
    ((count <= 1 && count != COMPILING) || count >= r.check_at) {
    return None
  }
  if count != COMPILING && (threshold > 0 || count < PREPARE_AFTER) {
    r.visits.val = count + 1
  }
  // Branch bias saturates, but an indirect target can always change.
  // With no outstanding observation or batched trips, the frame alone
  // describes the whole exit (even on a partial budget or a fault).
  if bus.copies is None &&
    !code.indirect &&
    code.window is None &&
    (r.samples >= 255 || !(r.exit is Branch(_, _, _))) {
    return Some(code.words)
  }
  self.run = Some(r)
  self.current = Some(code)
  self.remaining = remaining
  self.visits = count
  self.tracked = true
  Some(
    if code.window is Some(_) {
      self.batch(code, r, threshold, bus)
    } else {
      code.words
    },
  )
}

///|
pub fn Stream::plan(
  self : Stream,
  page : WarmPage,
  bus : Bus,
  pc : UInt64,
  remaining : UInt64,
  threshold : Int32,
  sweep_after : Int32,
  packed : FixedArray[UInt64]?,
  counters : FixedArray[UInt64]?,
) -> FixedArray[UInt64] {
  let tracked = threshold >= 0
  let mut run = page.at(pc)
  let slot = if run is Some(r) { Some(r.visits) } else { page.counts.get(pc) }
  let count = if slot is Some(v) { v.val } else { 0 }
  if tracked &&
    (
      count == INSTALLED ||
      (packed is Some(bits) && linked(bits, pc)) ||
      (
        threshold > 0 &&
        (
          count >= threshold ||
          (
            count == 1 &&
            sweep_after >= 0 &&
            page.counts.length() >= sweep_after &&
            first_sweep(page.counts, page.image)
          )
        )
      )
    ) {
    return promote_tape
  }
  if threshold > 0 &&
    run is Some(r) &&
    count >= r.check_at &&
    bus.heat is Some(charge) {
    let next = charge(pc, count, r.work, threshold)
    if next <= count {
      return promote_tape
    }
    r.check_at = next
  }
  let stream = if run is Some({ tape: Some(code), .. }) {
    code
  } else {
    let retain = tracked && count != 0
    let decoded = self.decode(page.image, pc, retain)
    if retain &&
      run is None &&
      slot is Some(cell) &&
      page.record(
        pc,
        cell,
        bus.transfer is Some(_),
        shared_heat=bus.heat is Some(_),
        tape=Some(decoded),
        profile=counters is Some(_),
      ) {
      run = page.at(pc)
    }
    if counters is Some(c) {
      c[3] += 1UL
      c[4] += (decoded.words.length() / 3).to_uint64()
      if !tracked {
        c[5] += 1UL
      } else if !retain {
        c[6] += 1UL
      } else if run is Some({ tape: Some(_), .. }) {
        c[7] += 1UL
      } else {
        c[8] += 1UL
        c[9] += (decoded.words.length() / 3).to_uint64()
      }
    }
    decoded
  }
  if tracked {
    if slot is Some(v) {
      if count != COMPILING && (threshold > 0 || count < PREPARE_AFTER) {
        v.val = count + 1
      }
    } else {
      page.counts[pc] = Ref(1)
    }
  }
  self.current = Some(stream)
  self.remaining = remaining
  self.visits = count
  self.tracked = tracked
  if tracked && run is Some(r) && r.tape is Some(_) {
    self.run = run
    if stream.window is Some(_) {
      return self.batch(stream, r, threshold, bus)
    }
  }
  stream.words
}

///|
/// The slow operation runs one checked IR instruction, including a
/// crossing operand that the outlined memory helper could not handle.
pub fn Cpu::frame_step(
  self : Cpu,
  bus : Bus,
  image : @ir.Image,
  pc : UInt64,
) -> UInt64 {
  self.stop = Budget
  let step = image.step(pc, retain=false, scratch=self.scratch) catch {
    e => {
      self.stop = Decode(e)
      return 0UL
    }
  }
  let ok = self.interpret_step(step, bus)
  self.release()
  if !ok {
    return 0UL
  }
  if step.event is Some(event) {
    self.stop = System(event)
  }
  1UL
}
