// SPDX-License-Identifier: MIT

///|
/// Shared entries contain only the original bytes and the operands
/// selected by this build. Compiled functions, local pointers, profile
/// cells, leases and the decision to batch remain private to the CPU.
extern "wasm" fn decode_set(pc : UInt64) -> UInt64 = "cache" "decodeSet"

///|
extern "wasm" fn enter_decode(set : UInt64) -> Bool = "cache" "enterDecode"

///|
extern "wasm" fn leave_decode(set : UInt64) -> Unit = "cache" "leaveDecode"

///|
extern "wasm" fn match_decode(
  source : UInt64,
  image : Int32,
  n : Int32,
) -> Bool = "cache" "matchDecode"

///|
extern "wasm" fn copy_decode(dst : Int32, src : UInt64, n : Int32) -> Unit = "cache" "copyDecode"

///|
extern "wasm" fn put_decode(dst : UInt64, src : Int32, n : Int32) -> Unit = "cache" "putDecode"

///|
let decoded : FixedArray[UInt64] = FixedArray::make(510, 0UL)

///|
let decode_counts : FixedArray[UInt64] = FixedArray::make(7, 0UL)

///|
#export_name("decodeMetric")
pub fn decode_metric(index : Int32) -> UInt64 {
  decode_counts[index]
}

///|
/// Sixteen ways occupy three pages. Reserve the first sixteen bytes
/// of way zero for the set lock and the most recent successful way.
fn way_offset(way : Int32) -> Int32 {
  if way == 0 {
    16
  } else if way < 8 {
    way * 256
  } else if way < 12 {
    2048 + (way - 8) * 512
  } else if way < 14 {
    4096 + (way - 12) * 1024
  } else if way == 14 {
    6144
  } else if way == 15 {
    8192
  } else {
    12288
  }
}

///|
fn Snapshot::decode_mode(self : Snapshot, track : Bool) -> UInt64 {
  self.wide.to_uint64() | (track.to_uint64() << 1)
}

///|
/// On a match, copy the immutable bytes before releasing the set.
/// Comparison uses the current CPU's own validated executable window.
/// No decode operation or callback can run inside this critical section.
fn Snapshot::find_tape(
  self : Snapshot,
  set : UInt64,
  pc : UInt64,
  track : Bool,
) -> Bool {
  guard enter_decode(set) else {
    if plan.trace {
      decode_counts[3] += 1UL
    }
    return false
  }
  let offset = (pc - self.base).to_int()
  let source = snapshot_pointer(self.code) + offset
  let mode = self.decode_mode(track)
  let start = read_slot(set, 1).to_int()
  let mut hit = false
  for i in 0..<16 {
    let way = (start + i) & 15
    let slot = set + way_offset(way).to_uint64()
    if read_slot(slot, 0) != pc {
      continue
    }
    let info = read_slot(slot, 1)
    let length = (info.to_int() >> 2) & 16383
    let bytes = ((info >> 16).to_int() & 65535) * 8
    if length == 0 ||
      (info & 3UL) != mode ||
      offset + length > self.code.length() ||
      !match_decode(slot + 16UL + bytes.to_uint64(), source, length) {
      continue
    }
    copy_decode(words_pointer(decoded), slot + 16UL, bytes)
    if info >> 32 < 255UL {
      write_slot(slot, 1, info + 0x100000000UL)
    }
    if i != 0 {
      write_slot(set, 1, way.to_uint64())
    }
    if plan.trace {
      decode_counts[1] += 1UL
      if i == 0 {
        decode_counts[5] += 1UL
      }
    }
    hit = true
    break
  }
  leave_decode(set)
  hit
}

///|
fn Snapshot::put_tape(
  self : Snapshot,
  set : UInt64,
  pc : UInt64,
  track : Bool,
  count : Int32,
  length : Int32,
) -> Unit {
  let total = 16 + count * 8 + length
  guard total <= 4096 else { return }
  guard enter_decode(set) else {
    if plan.trace {
      decode_counts[3] += 1UL
    }
    return
  }
  let mode = self.decode_mode(track)
  let mut victim = -1
  let mut coldest = 256UL
  for way in 0..<16 {
    let at = way_offset(way)
    if way_offset(way + 1) - at < total {
      continue
    }
    let slot = set + at.to_uint64()
    let info = read_slot(slot, 1)
    let uses = info >> 32
    if uses == 0UL || ((info & 3UL) == mode && read_slot(slot, 0) == pc) {
      victim = way
      coldest = 0UL
      break
    }
    if uses < coldest {
      coldest = uses
      victim = way
    }
  }
  if coldest > 0UL {
    // Age only on pressure. A heavily used tape can become cold.
    for way in 0..<16 {
      let slot = set + way_offset(way).to_uint64()
      let info = read_slot(slot, 1)
      if info >> 32 > 1UL {
        write_slot(slot, 1, info - 0x100000000UL)
      }
    }
    if plan.trace {
      decode_counts[4] += 1UL
    }
  }
  let dest = set + way_offset(victim).to_uint64()
  write_slot(dest, 0, pc)
  write_slot(
    dest,
    1,
    0x100000000UL | mode | (length.to_uint64() << 2) | (count.to_uint64() << 16),
  )
  put_decode(dest + 16UL, words_pointer(decoded), count * 8)
  put_decode(
    dest + 16UL + count.to_uint64() * 8UL,
    snapshot_pointer(self.code) + (pc - self.base).to_int(),
    length,
  )
  write_slot(set, 1, victim.to_uint64())
  leave_decode(set)
  if plan.trace {
    decode_counts[2] += 1UL
    decode_counts[6] += total.to_uint64()
  }
}

///|
/// The low byte of an instruction word carries a six-bit opcode. Use
/// the other two bits for nonzero arguments. A handler has a length
/// and no inline fields. Its next byte can carry an operand mask.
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
    if kind(word) == @tape.HANDLER {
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
  self.put_tape(set, pc, track, n, length)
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
    if kind(packed) == @tape.HANDLER {
      code[i] = packed & 0xf000000000000000UL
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
      code[i + 1] = words_pointer(record).reinterpret_as_uint().to_uint64()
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
