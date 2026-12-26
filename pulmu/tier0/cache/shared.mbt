// SPDX-License-Identifier: MIT

///|
/// Shared entries contain only the original bytes and the operands
/// selected by this build. Compiled functions, local pointers, profile
/// cells, leases and the decision to batch remain private to the CPU.
pub extern "wasm" fn decode_set(pc : UInt64) -> UInt64 = "cache" "decodeSet"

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
let decode_counts : FixedArray[UInt64] = FixedArray::make(7, 0UL)

///|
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
/// On a match, copy the immutable bytes before releasing the set.
/// Comparison uses the current CPU's own validated executable window.
/// No decode operation or callback can run inside this critical section.
pub fn find_tape(
  set : UInt64,
  pc : UInt64,
  mode : UInt64,
  code : Bytes,
  offset : Int32,
  decoded : FixedArray[UInt64],
  trace : Bool,
) -> Bool {
  if trace {
    decode_counts[0] += 1UL
  }
  guard enter_decode(set) else {
    if trace {
      decode_counts[3] += 1UL
    }
    return false
  }
  let source = @frame.snapshot_pointer(code) + offset
  let start = @frame.read_slot(set, 1).to_int()
  let mut hit = false
  for i in 0..<16 {
    let way = (start + i) & 15
    let slot = set + way_offset(way).to_uint64()
    if @frame.read_slot(slot, 0) != pc {
      continue
    }
    let info = @frame.read_slot(slot, 1)
    let length = (info.to_int() >> 2) & 16383
    let bytes = ((info >> 16).to_int() & 65535) * 8
    if length == 0 ||
      (info & 3UL) != mode ||
      offset + length > code.length() ||
      !match_decode(slot + 16UL + bytes.to_uint64(), source, length) {
      continue
    }
    copy_decode(@frame.words_pointer(decoded), slot + 16UL, bytes)
    if info >> 32 < 255UL {
      @frame.write_slot(slot, 1, info + 0x100000000UL)
    }
    if i != 0 {
      @frame.write_slot(set, 1, way.to_uint64())
    }
    if trace {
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
pub fn put_tape(
  set : UInt64,
  pc : UInt64,
  mode : UInt64,
  code : Bytes,
  offset : Int32,
  decoded : FixedArray[UInt64],
  trace : Bool,
  count : Int32,
  length : Int32,
) -> Unit {
  let total = 16 + count * 8 + length
  guard total <= 4096 else { return }
  guard enter_decode(set) else {
    if trace {
      decode_counts[3] += 1UL
    }
    return
  }
  let mut victim = -1
  let mut coldest = 256UL
  for way in 0..<16 {
    let at = way_offset(way)
    if way_offset(way + 1) - at < total {
      continue
    }
    let slot = set + at.to_uint64()
    let info = @frame.read_slot(slot, 1)
    let uses = info >> 32
    if uses == 0UL || ((info & 3UL) == mode && @frame.read_slot(slot, 0) == pc) {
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
      let info = @frame.read_slot(slot, 1)
      if info >> 32 > 1UL {
        @frame.write_slot(slot, 1, info - 0x100000000UL)
      }
    }
    if trace {
      decode_counts[4] += 1UL
    }
  }
  let dest = set + way_offset(victim).to_uint64()
  @frame.write_slot(dest, 0, pc)
  @frame.write_slot(
    dest,
    1,
    0x100000000UL | mode | (length.to_uint64() << 2) | (count.to_uint64() << 16),
  )
  put_decode(dest + 16UL, @frame.words_pointer(decoded), count * 8)
  put_decode(
    dest + 16UL + count.to_uint64() * 8UL,
    @frame.snapshot_pointer(code) + offset,
    length,
  )
  @frame.write_slot(set, 1, victim.to_uint64())
  leave_decode(set)
  if trace {
    decode_counts[2] += 1UL
    decode_counts[6] += total.to_uint64()
  }
}
