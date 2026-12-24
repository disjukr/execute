// SPDX-License-Identifier: MIT

///|
priv struct Reader {
  code : Bytes
  begin : Int32
  mut pos : Int32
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
fn Reader::byte(self : Reader) -> Int32 raise DecodeError {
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
fn Reader::imm(self : Reader, bits : Int32) -> UInt64 raise DecodeError {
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
fn Reader::signed(self : Reader, bits : Int32) -> Int32 raise DecodeError {
  let shift = 32 - bits
  self.imm(bits).to_int() << shift >> shift
}

///|
fn Reader::literal(self : Reader, width : Int32) -> Operand raise DecodeError {
  if width == 64 {
    Imm(self.signed(32).to_int64().reinterpret_as_uint64())
  } else {
    Imm(self.imm(width))
  }
}

///|
fn Reader::prefixes(self : Reader) -> Int32 raise DecodeError {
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
fn Reader::register(self : Reader, index : Int32, bits : Int32) -> Operand {
  if bits == 8 && self.rex == 0 && index >= 4 && index < 8 {
    High(index - 4)
  } else {
    Reg(index)
  }
}

///|
fn Reader::reg(self : Reader, m : Int32, bits : Int32) -> Operand {
  self.register(((m >> 3) & 7) | ((self.rex & 4) << 1), bits)
}

///|
fn Reader::low(self : Reader, m : Int32, bits : Int32) -> Operand {
  self.register((m & 7) | ((self.rex & 1) << 3), bits)
}

///|
fn Reader::address_bits(self : Reader) -> Int32 {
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
fn Reader::rm(
  self : Reader,
  m : Int32,
  bits : Int32,
) -> Operand raise DecodeError {
  let mode = m >> 6
  if mode == 3 {
    return self.low(m, bits)
  }
  let address_bits = self.address_bits()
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
      displacement = self.signed(16)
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
      index = ((s >> 3) & 7) | ((self.rex & 2) << 2)
      if index == 4 {
        index = -1
      }
      base = s & 7
    }
    if mode == 0 && base == 5 {
      // A SIB without a base is never RIP-relative.
      base = if self.long_mode && !sib { 16 } else { -1 }
      displacement = self.signed(32)
    } else {
      base = base | ((self.rex & 1) << 3)
    }
  }
  if mode == 1 {
    displacement = self.signed(8)
  } else if mode == 2 {
    displacement = self.signed(if address_bits == 16 { 16 } else { 32 })
  }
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
fn Reader::data_segment(self : Reader, base : Int32) -> Segment {
  if self.long_mode || self.segment != Flat {
    self.segment
  } else if base == 4 || base == 5 {
    SS
  } else {
    DS
  }
}
