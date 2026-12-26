// SPDX-License-Identifier: MIT

///|
/// x86 opcode rules are specialized for the compiler's byte slice
/// and for the generated execution decoder. A source consumes exactly
/// the bytes requested by the rule, including on a failed decode.
pub(open) trait Encoding {
  fn octet(Self) -> Int32 raise DecodeError
  fn immediate(Self, Int32) -> UInt64 raise DecodeError
  fn consumed(Self) -> Int32
  fn address(Self, Int32, Int32, Int32, Bool) -> (Int32, Int32, Int32, Int32) raise DecodeError
}

///|
priv struct Slice {
  code : Bytes
  begin : Int32
  mut pos : Int32
}

///|
priv struct Reader[S] {
  source : S
  long_mode : Bool
  mut addr : Bool
  mut op16 : Bool
  mut rex : Int32
  mut rep : Int32
  mut locked : Bool
  mut segment : Segment
}

///|
/// The architectural limit includes prefixes and immediate bytes.
fn Slice::byte(self : Slice) -> Int32 raise DecodeError {
  if self.pos - self.begin >= 15 {
    raise TooLong
  }
  if self.pos < 0 || self.pos >= self.code.length() {
    raise Truncated
  }
  let value = self.code[self.pos].to_int()
  self.pos += 1
  value
}

///|
fn Slice::imm(self : Slice, bits : Int32) -> UInt64 raise DecodeError {
  if bits == 8 {
    return self.byte().to_uint64()
  }
  let at = self.pos
  let width = bits >> 3
  let left = 15 - (at - self.begin)
  let available = self.code.length() - at
  // The first missing byte wins. At byte 16 the architectural limit
  // precedes the fetch, including when the input ends at byte 15.
  if at < 0 || available < width || left < width {
    if at < 0 || available < left {
      raise Truncated
    }
    raise TooLong
  }
  self.pos += width
  match bits {
    16 => self.code.unsafe_read_uint16_le(at).to_uint64()
    32 => self.code.unsafe_read_uint32_le(at).to_uint64()
    64 => self.code.unsafe_read_uint64_le(at)
    _ => abort("invalid immediate width")
  }
}

///|
impl Encoding for Slice with fn consumed(self) {
  self.pos - self.begin
}

///|
impl Encoding for Slice with fn octet(self) {
  self.byte()
}

///|
impl Encoding for Slice with fn immediate(self, bits) {
  self.imm(bits)
}

///|
fn Slice::take_signed(self : Slice, bits : Int32) -> Int32 raise DecodeError {
  let shift = 32 - bits
  self.imm(bits).to_int() << shift >> shift
}

///|
fn[S : Encoding] Reader::byte(self : Reader[S]) -> Int32 raise DecodeError {
  self.source.octet()
}

///|
fn[S : Encoding] Reader::imm(
  self : Reader[S],
  bits : Int32,
) -> UInt64 raise DecodeError {
  self.source.immediate(bits)
}

///|
fn[S : Encoding] Reader::signed(
  self : Reader[S],
  bits : Int32,
) -> Int32 raise DecodeError {
  let shift = 32 - bits
  self.imm(bits).to_int() << shift >> shift
}

///|
fn[S : Encoding] Reader::literal(
  self : Reader[S],
  width : Int32,
) -> Operand raise DecodeError {
  if width == 64 {
    Imm(self.signed(32).to_int64().reinterpret_as_uint64())
  } else {
    Imm(self.imm(width))
  }
}

///|
fn[S : Encoding] Reader::prefixes(self : Reader[S]) -> Int32 raise DecodeError {
  while true {
    let b = self.byte()
    if self.long_mode && b >= 0x40 && b <= 0x4f {
      self.rex = b
      continue
    }
    match b {
      0x66 => self.op16 = true
      0x67 => self.addr = true
      0x64 => self.segment = FS
      0x65 => self.segment = GS
      0x26 | 0x2e | 0x36 | 0x3e =>
        self.segment = if self.long_mode {
          Flat
        } else {
          match b {
            0x26 => ES
            0x2e => CS
            0x36 => SS
            _ => DS
          }
        }
      0xf2 | 0xf3 => self.rep = b
      0xf0 => self.locked = true
      _ => return b
    }
    // Only a REX immediately preceding the opcode is effective.
    self.rex = 0
  }
  raise Unsupported
}

///|
fn[S] Reader::register(
  self : Reader[S],
  index : Int32,
  bits : Int32,
) -> Operand {
  if bits == 8 && self.rex == 0 && index >= 4 && index < 8 {
    High(index - 4)
  } else {
    Reg(index)
  }
}

///|
fn[S] Reader::reg(self : Reader[S], m : Int32, bits : Int32) -> Operand {
  self.register(((m >> 3) & 7) | ((self.rex & 4) << 1), bits)
}

///|
fn[S] Reader::low(self : Reader[S], m : Int32, bits : Int32) -> Operand {
  self.register((m & 7) | ((self.rex & 1) << 3), bits)
}

///|
fn[S] Reader::address_bits(self : Reader[S]) -> Int32 {
  if self.long_mode {
    if self.addr {
      32
    } else {
      64
    }
  } else if self.addr {
    16
  } else {
    32
  }
}

///|
fn[S : Encoding] Reader::rm(
  self : Reader[S],
  m : Int32,
  bits : Int32,
) -> Operand raise DecodeError {
  let mode = m >> 6
  if mode == 3 {
    return self.low(m, bits)
  }
  let address_bits = self.address_bits()
  let (base, index, shift, displacement) = self.source.address(
    m,
    address_bits,
    self.rex,
    self.long_mode,
  )
  Mem({
    base,
    index,
    shift,
    displacement,
    address_bits,
    segment: self.data_segment(base),
  })
}

///|
impl Encoding for Slice with fn address(self, m, address_bits, rex, long_mode) {
  let mode = m >> 6
  let mut base = m & 7
  let mut index = -1
  let mut shift = 0
  let mut displacement = 0
  if address_bits == 16 {
    // BX+SI, BX+DI, BP+SI, BP+DI, SI, DI, disp16/BP, BX
    if base < 4 {
      index = 6 + (base & 1)
      base = if base < 2 { 3 } else { 5 }
    } else if base == 6 && mode == 0 {
      base = -1
      displacement = self.take_signed(16)
    } else {
      base = match base {
        4 => 6
        5 => 7
        6 => 5
        _ => 3
      }
    }
  } else {
    let sib = base == 4
    if sib {
      let s = self.byte()
      shift = s >> 6
      index = ((s >> 3) & 7) | ((rex & 2) << 2)
      if index == 4 {
        index = -1
      }
      base = s & 7
    }
    if mode == 0 && base == 5 {
      // A SIB without a base is never RIP-relative.
      base = if long_mode && !sib { 16 } else { -1 }
      displacement = self.take_signed(32)
    } else {
      base = base | ((rex & 1) << 3)
    }
  }
  if mode == 1 {
    displacement = self.take_signed(8)
  } else if mode == 2 {
    displacement = self.take_signed(if address_bits == 16 { 16 } else { 32 })
  }
  (base, index, shift, displacement)
}

///|
fn[S] Reader::data_segment(self : Reader[S], base : Int32) -> Segment {
  if self.long_mode || self.segment != Flat {
    self.segment
  } else if base == 4 || base == 5 {
    SS
  } else {
    DS
  }
}
