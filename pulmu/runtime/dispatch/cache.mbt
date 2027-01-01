// SPDX-License-Identifier: MIT

///|
let decoded : FixedArray[UInt64] = FixedArray::make(510, 0UL)

///|
#export_name("decodeMetric")
pub fn decode_metric(index : Int32) -> UInt64 {
  @cache.decode_metric(index)
}

///|
fn Snapshot::decode_mode(self : Snapshot, track : Bool) -> UInt64 {
  self.wide.to_uint64() | (track.to_uint64() << 1)
}

///|
/// The low byte of an instruction word carries a six-bit opcode. Use
/// the other two bits for nonzero arguments. A handler has a length
/// and an optional REP descriptor. Its next byte carries an operand mask.
fn Snapshot::share_tape(
  self : Snapshot,
  set : UInt64,
  pc : UInt64,
  track : Bool,
  tail : UInt64,
  exit : Exit,
  complex : Bool,
  code : FixedArray[UInt64],
  hints : Array[Int32]?,
) -> Unit {
  guard @tape.COUNT <= 64 && @handler.WORDS <= 8 && code.length() <= 3 * 506 else {
    return
  }
  let mut n = 4
  let mut length = 0
  for i = 0; i < code.length(); i = i + 3 {
    let word = code[i]
    let bytes = (word >> 60).to_int()
    guard bytes > 0 && n < decoded.length() else { return }
    let index = n
    n += 1
    let mut packed = word
    if @tape.kind(word) == @tape.HANDLER {
      let off = (pc - self.base).to_int() + length
      guard self.operands.get(off) is Some(record) else { return }
      for j, value in record {
        if value != 0UL {
          guard n < decoded.length() else { return }
          packed = packed | (1UL << (j + 8))
          decoded[n] = value
          n += 1
        }
      }
    } else {
      for j in 1..<3 {
        if code[i + j] != 0UL {
          guard n < decoded.length() else { return }
          packed = packed | (1UL << (j + 5))
          decoded[n] = code[i + j]
          n += 1
        }
      }
    }
    decoded[index] = packed
    length += bytes
  }
  // A failed or truncated decode is private. Never publish a prefix.
  guard (pc - self.base).to_int() + length <= self.code.length() else { return }
  let (tag, first, second) = match exit {
    Next => (0UL, 0UL, 0UL)
    Jump(a) => (1UL, a, 0UL)
    Call(a) => (2UL, a, 0UL)
    Branch(a, b) => (3UL, a, b)
    Indirect(false) => (4UL, 0UL, 0UL)
    Indirect(true) => (5UL, 0UL, 0UL)
    Return => (6UL, 0UL, 0UL)
  }
  let spans = if hints is Some(items) {
    guard n + items.length() <= decoded.length() else { return }
    for item in items {
      decoded[n] = item.to_uint64()
      n += 1
    }
    items.length()
  } else {
    0
  }
  decoded[0] = (code.length() / 3).to_uint64() |
    (complex.to_uint64() << 16) |
    (tag << 17) |
    (spans.to_uint64() << 24)
  decoded[1] = tail
  decoded[2] = first
  decoded[3] = second
  @cache.put_tape(
    set,
    pc,
    self.decode_mode(track),
    self.code,
    (pc - self.base).to_int(),
    decoded,
    plan.trace,
    n,
    length,
  )
}

///|
/// Never borrow the publisher's linear memory. Restore pointers into
/// this snapshot and sample the local FP control word for each span.
fn Snapshot::unpack_tape(
  self : Snapshot,
  pc : UInt64,
  count : Ref[Int32],
  frame : UInt64,
) -> Block {
  let meta = decoded[0]
  let size = meta.to_int() & 65535
  let complex = (meta & 0x10000UL) != 0UL
  let exit : Exit = match (meta.to_int() >> 17) & 7 {
    0 => Next
    1 => Jump(decoded[2])
    2 => Call(decoded[2])
    3 => Branch(decoded[2], decoded[3])
    4 => Indirect(false)
    5 => Indirect(true)
    _ => Return
  }
  let code = FixedArray::make(size * 3, 0UL)
  let mut offset = (pc - self.base).to_int()
  let mut n = 4
  for i = 0; i < code.length(); i = i + 3 {
    let packed = decoded[n]
    n += 1
    if @tape.kind(packed) == @tape.HANDLER {
      code[i] = packed & 0xf0000000ff000000UL
      let mask = (packed >> 8).to_int() & 255
      let record = match self.operands.get(offset) {
        Some(record) => {
          n += mask.popcnt()
          record
        }
        None => {
          let record = FixedArray::make(@handler.WORDS, 0UL)
          for j in 0..<@handler.WORDS {
            if (mask & (1 << j)) != 0 {
              record[j] = decoded[n]
              n += 1
            }
          }
          self.operands[offset] = record
          record
        }
      }
      code[i + 1] = @frame.words_pointer(record)
        .reinterpret_as_uint()
        .to_uint64()
    } else {
      code[i] = packed & 0xffffffffffffff3fUL
      for j in 1..<3 {
        if (packed & (1UL << (j + 5))) != 0UL {
          code[i + j] = decoded[n]
          n += 1
        }
      }
    }
    offset += (packed >> 60).to_int()
  }
  for i in 0..<(meta >> 24).to_int() {
    let hint = decoded[n + i].to_int()
    self.expression_hint(frame, hint & 4095, hint >> 12)
  }
  finish_tape(pc, decoded[1], exit, count, complex, code)
}
