// SPDX-License-Identifier: MIT

///|
/// The compiler's own memory is never part of the generated module.
priv struct Code {
  bytes : Array[Byte]
  used : FixedArray[Bool]
  shared : Bool
  paged : Bool
  mut held : Bool
  mut simd : Bool
}

///|
fn Code::new(shared~ : Bool = false, paged~ : Bool = false) -> Code {
  {
    bytes: [],
    used: FixedArray::make(@ir.SLOTS, false),
    shared,
    paged,
    held: false,
    simd: false,
  }
}

///|
fn Code::op(self : Code, b : Int32) -> Unit {
  self.bytes.push(b.to_byte())
}

///|
fn Code::raw(self : Code, src : Bytes) -> Unit {
  for b in src {
    self.bytes.push(b)
  }
}

///|
fn Code::uint(self : Code, value : Int32) -> Unit {
  let mut n = value
  while n >= 128 {
    self.op(n | 128)
    n = n >> 7
  }
  self.op(n)
}

///|
fn Code::with_index(self : Code, opcode : Int32, idx : Int32) -> Unit {
  self.op(opcode)
  self.uint(idx)
}

///|
fn Code::lit(self : Code, value : UInt64) -> Unit {
  self.op(0x42)
  let mut n = value.reinterpret_as_int64()
  while true {
    let digit = n.to_int() & 127
    n = n >> 7
    if (n == 0L && digit < 64) || (n == -1L && digit >= 64) {
      self.op(digit)
      break
    }
    self.op(digit | 128)
  }
}

///|
fn Code::get(self : Code, idx : Int32) -> Unit {
  if idx >= VALUE && idx < VALUE + @ir.SLOTS {
    self.used[idx - VALUE] = true
  }
  self.with_index(0x20, idx)
}

///|
fn Code::set(self : Code, idx : Int32) -> Unit {
  self.with_index(0x21, idx)
}

///|
fn Code::mem(
  self : Code,
  opcode : Int32,
  align : Int32,
  offset : Int32,
) -> Unit {
  self.with_index(opcode, align)
  self.uint(offset)
}

///|
fn Code::payload(self : Code, contents : Code) -> Unit {
  self.uint(contents.bytes.length())
  self.bytes.append(contents.bytes)
}

///|
/// (frame, guest base, mapping in host memory, size, budget) -> retired.
/// The caller supplies the actual memory descriptor and disjoint frame
/// and guest storage inside the imported memory.
fn Code::finish(self : Code, locals : Int32, maximum : UInt64) -> Bytes {
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let imports = Code::new()
  if self.paged {
    m.raw(
      b"\x01\x10\x02\x60\x05\x7e\x7e\x7e\x7e\x7e\x01\x7e\x60\x02\x7e\x7f\x01\x7e",
    )
    // env.page(guest address, requested rights) returns a physical page.
    imports.raw(b"\x02\x03env\x04page\x00\x01")
  } else {
    m.raw(b"\x01\x0a\x01\x60\x05\x7e\x7e\x7e\x7e\x7e\x01\x7e")
    imports.op(1)
  }
  imports.raw(b"\x03env\x06memory\x02\x07\x00")
  let mut pages = maximum
  while pages >= 128UL {
    imports.op(pages.to_int() | 128)
    pages = pages >> 7
  }
  imports.op(pages.to_int())
  m.op(2)
  m.payload(imports)
  m.raw(b"\x03\x02\x01\x00\x07\x05\x01\x01f\x00")
  m.op(if self.paged { 1 } else { 0 })
  let function = Code::new()
  if self.simd {
    function.raw(b"\x02\x01\x7b")
    function.uint(locals - 1)
  } else {
    function.op(1)
    function.uint(locals)
  }
  function.op(0x7e)
  // Propagate a slot through every exit only when it can participate in
  // this region. A dirty slot can still be read at a side exit before
  // its first write. The epilogue's local.get marks those slots too.
  for slot, used in self.used {
    if used {
      function.get(FRAME)
      function.mem(0x29, 3, slot * 8)
      function.set(VALUE + slot)
    }
  }
  function.bytes.append(self.bytes)
  let functions = Code::new()
  functions.op(1)
  functions.payload(function)
  m.op(10)
  m.payload(functions)
  Bytes::from_array(m.bytes[:])
}
