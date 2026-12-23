// SPDX-License-Identifier: MIT

///|
/// Each immutable code snapshot owns its decoded steps. Replacing bytes
/// creates a new image, including when the virtual base is unchanged.
pub struct Image {
  code : Bytes
  base : UInt64
  long_mode : Bool
  priv cache : Map[Int32, Step]
}

///|
pub fn Image::new(
  code : Bytes,
  base : UInt64,
  long_mode~ : Bool = true,
) -> Image {
  { code, base, long_mode, cache: {}, }
}

///|
pub fn Image::contains(self : Image, pc : UInt64) -> Bool {
  @bounds.contains(self.base, self.code.length().to_uint64(), pc, 1UL)
}

///|
pub fn Image::step(
  self : Image,
  pc : UInt64,
  retain~ : Bool = true,
) -> Step raise @x86.DecodeError {
  if !self.contains(pc) {
    raise @x86.Truncated
  }
  let offset = (pc - self.base).to_int()
  if self.cache.get(offset) is Some(step) {
    return step
  }
  let ins = @x86.decode(self.code, offset, long_mode=self.long_mode)
  let step = lift(ins, pc, long_mode=self.long_mode)
  if retain {
    self.cache[offset] = step
  }
  step
}

///|
pub fn Image::discard(self : Image, pc : UInt64) -> Unit {
  self.cache.remove((pc - self.base).to_int())
}

///|
pub fn Image::clear_steps(self : Image) -> Unit {
  self.cache.clear()
}

///|
pub fn Image::cached(self : Image) -> Int32 {
  self.cache.length()
}
