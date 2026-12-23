// SPDX-License-Identifier: MIT

///|
/// Each immutable code snapshot owns its decoded steps. Replacing bytes
/// creates a new image, including when the virtual base is unchanged.
pub struct Image {
  code : Bytes
  base : UInt64
  long_mode : Bool
  priv cache : FixedArray[FixedArray[Step?]?]
  priv mut step_count : Int32
  priv jumps : Map[Int32, (UInt64, UInt64)]
}

///|
pub fn Image::new(
  code : Bytes,
  base : UInt64,
  long_mode~ : Bool = true,
) -> Image {
  {
    code,
    base,
    long_mode,
    cache: FixedArray::make((code.length() >> 7) + 1, None),
    step_count: 0,
    jumps: {},
  }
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
  // Instruction starts can overlap. Index the exact byte offset and
  // allocate a small group only when a repeated visit needs retention.
  let row = self.cache[offset >> 7]
  if row is Some(group) && group[offset & 127] is Some(step) {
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
    let group = match row {
      Some(cells) => cells
      None => {
        let cells = FixedArray::make(128, None)
        self.cache[offset >> 7] = Some(cells)
        cells
      }
    }
    group[offset & 127] = Some(step)
    self.step_count += 1
  }
  step
}

///|
pub fn Image::discard(self : Image, pc : UInt64) -> Unit {
  if self.step_count == 0 || !self.contains(pc) {
    return
  }
  let offset = (pc - self.base).to_int()
  if self.cache[offset >> 7] is Some(group) && group[offset & 127] is Some(_) {
    group[offset & 127] = None
    self.step_count -= 1
    if self.step_count == 0 {
      self.cache.fill(None)
    }
  }
}

///|
pub fn Image::clear_steps(self : Image) -> Unit {
  self.cache.fill(None)
  self.step_count = 0
}

///|
pub fn Image::cached(self : Image) -> Int32 {
  self.step_count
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
