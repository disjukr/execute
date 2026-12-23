// SPDX-License-Identifier: MIT

///|
/// Each immutable code snapshot owns its decoded steps. Replacing bytes
/// creates a new image, including when the virtual base is unchanged.
pub struct Image {
  code : Bytes
  base : UInt64
  long_mode : Bool
  priv cache : Map[Int32, Step]
  priv jumps : Map[Int32, (UInt64, UInt64)]
}

///|
pub fn Image::new(
  code : Bytes,
  base : UInt64,
  long_mode~ : Bool = true,
) -> Image {
  { code, base, long_mode, cache: {}, jumps: {}, }
}

///|
/// Keep the two most recent destinations of an indirect branch. They
/// are hints for region formation. Neither of them replaces a PC write.
pub fn Image::observe(self : Image, step : Step, target : UInt64) -> Unit {
  for (slot, id) in step.writes {
    if slot != PC {
      continue
    }
    if id >= SLOTS {
      match step.nodes[id - SLOTS] {
        CodeAddress(_) | Select(_, _, _) => return
        _ => ()
      }
    }
    let offset = (step.pc - self.base).to_int()
    match self.jumps.get(offset) {
      Some((first, _)) =>
        if first != target {
          self.jumps[offset] = (target, first)
        }
      None => self.jumps[offset] = (target, target)
    }
    return
  }
}

///|
pub fn Image::destinations(self : Image, pc : UInt64) -> (UInt64, UInt64)? {
  self.jumps.get((pc - self.base).to_int())
}

///|
pub fn Image::contains(self : Image, pc : UInt64) -> Bool {
  @bounds.contains(self.base, self.code.length().to_uint64(), pc, 1UL)
}

///|
/// A cached step owns all its arrays. An unretained step borrowing a
/// buffer is only valid until the next use of that buffer.
pub fn Image::step(
  self : Image,
  pc : UInt64,
  retain~ : Bool = true,
  scratch~ : StepBuffer? = None,
) -> Step raise @x86.DecodeError {
  if !self.contains(pc) {
    raise @x86.Truncated
  }
  let offset = (pc - self.base).to_int()
  if self.cache.get(offset) is Some(step) {
    return step
  }
  let ins = @x86.decode(self.code, offset, long_mode=self.long_mode)
  if !retain && scratch is Some(buffer) {
    buffer.nodes.clear()
    buffer.writes.clear()
    buffer.stores.clear()
    return lift_into(ins, pc, self.long_mode, buffer)
  }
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

///|
/// The interpreter consumes a first-visit instruction before fetching
/// another one. Reuse its variable-length storage across code pages.
pub struct StepBuffer {
  priv nodes : Array[Node]
  priv writes : Array[(Int32, Int32)]
  priv stores : Array[Store]
}

///|
pub fn StepBuffer::new() -> StepBuffer {
  { nodes: [], writes: [], stores: [], }
}
