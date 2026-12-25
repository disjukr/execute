// SPDX-License-Identifier: MIT

///|
/// Each immutable code snapshot owns its decoded steps. Replacing bytes
/// creates a new image, including when the virtual base is unchanged.
pub struct Image {
  code : Bytes
  base : UInt64
  long_mode : Bool
  priv decoder : DecodeCache?
  priv cache : FixedArray[FixedArray[Fetched?]?]
  priv mut step_count : Int32
  priv mut returns : Int32
  priv jumps : Map[Int32, BranchHistory]
}

///|
pub fn Image::new(
  code : Bytes,
  base : UInt64,
  long_mode~ : Bool = true,
  decoder~ : DecodeCache? = None,
) -> Image {
  {
    code,
    base,
    long_mode,
    decoder,
    cache: FixedArray::make((code.length() >> 7) + 1, None),
    step_count: 0,
    returns: -1,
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
    self.observe_indirect(step.pc, target)
    return
  }
}

///|
/// Prepared return sites may retain this cell for the lifetime of the
/// snapshot. Only actual executions change which targets are visible.
pub struct BranchHistory {
  priv mut first : UInt64
  priv mut second : UInt64
  priv mut hits : Int32
  priv mut other : Int32
  priv mut samples : Int32
}

///|
/// Keep the strongest destination and a recent alternative. Ties
/// prefer the latest observation, including a worker replaying two
/// ordered hints. Halving bounds stale evidence after a phase change.
/// A saturated monomorphic site needs no writes until its first miss.
pub fn BranchHistory::observe(self : BranchHistory, target : UInt64) -> Unit {
  if self.samples == 256 {
    if self.hits == 256 && self.first == target {
      return
    }
    self.hits = self.hits >> 1
    self.other = self.other >> 1
    self.samples = 128
  }
  self.samples += 1
  if self.first == target {
    self.hits += 1
    return
  }
  let hits = if self.second == target { self.other + 1 } else { 1 }
  if hits >= self.hits {
    self.second = self.first
    self.other = self.hits
    self.first = target
    self.hits = hits
  } else {
    self.second = target
    self.other = hits
  }
}

///|
pub fn BranchHistory::bias(
  self : BranchHistory,
  base : UInt64,
) -> (Int32, Int32) {
  // A single-page request filters out non-local destinations. Never
  // transfer the leading target's bias to a rare in-page alternative.
  let local_hits = if self.first - base < 4096UL { self.hits } else { 0 }
  (local_hits, self.samples)
}

///|
/// A frequent destination is useful even when the target lives on
/// another page. The consumer must check its code snapshot separately.
pub fn BranchHistory::frequent(self : BranchHistory) -> UInt64? {
  if self.samples >= 8 && self.hits * 4 >= self.samples * 3 {
    Some(self.first)
  } else {
    None
  }
}

///|
pub fn Image::history(self : Image, pc : UInt64) -> BranchHistory? {
  self.jumps.get((pc - self.base).to_int())
}

///|
pub fn Image::observe_indirect(
  self : Image,
  pc : UInt64,
  target : UInt64,
) -> Unit {
  match self.history(pc) {
    Some(cell) => cell.observe(target)
    None =>
      self.jumps[(pc - self.base).to_int()] = {
        first: target,
        second: target,
        hits: 1,
        other: 0,
        samples: 1,
      }
  }
}

///|
pub fn Image::destinations(self : Image, pc : UInt64) -> (UInt64, UInt64)? {
  match self.history(pc) {
    Some(cell) => Some((cell.first, cell.second))
    None => None
  }
}

///|
/// Replay the second choice first so the preferred target wins the
/// tie when rebuilding a profile against another copy of this image.
pub fn Image::each_indirect(
  self : Image,
  visit : (Int32, UInt64) -> Unit,
) -> Unit {
  for offset, pair in self.jumps {
    if pair.first != pair.second {
      visit(offset, pair.second)
    }
    visit(offset, pair.first)
  }
}

///|
#inline
pub fn Image::contains(self : Image, pc : UInt64) -> Bool {
  @bounds.contains(self.base, self.code.length().to_uint64(), pc, 1UL)
}

///|
/// A private compiler can reuse a first sweep of returning callees.
/// Leave shared promotion channels on the usual hotness policy.
pub fn Image::track_returns(self : Image) -> Unit {
  self.returns = 0
}

///|
pub fn Image::note_return(self : Image) -> Unit {
  if self.returns >= 0 && self.returns < 16 {
    self.returns += 1
  }
}

///|
/// A long run of calls to other pages can visit as many addresses as
/// a table of small independent routines. Look for the returning side.
pub fn Image::many_returns(self : Image) -> Bool {
  self.returns >= 16
}

///|
/// Keep a decoded instruction until a consumer needs its graph.
pub enum Fetched {
  Decoded(@x86.Instruction)
  Lifted(Step)
}

///|
/// Short Win64 encodings recur at many unrelated PCs. Only the decoder
/// result is position independent. A lifted step or relative target must
/// always be resolved at the current PC in the current image.
pub struct DecodeCache {
  priv single : FixedArray[Fetched?]
  priv pairs : FixedArray[Fetched?]
  priv tags : FixedArray[UInt32]
  priv keys : FixedArray[UInt32]
  priv entries : FixedArray[Fetched?]
}

///|
pub fn DecodeCache::new() -> DecodeCache {
  {
    single: FixedArray::make(256, None),
    pairs: FixedArray::make(512, None),
    tags: FixedArray::make(512, 0U),
    keys: FixedArray::make(1024, 0U),
    entries: FixedArray::make(1024, None),
  }
}

///|
fn DecodeCache::decode(
  self : DecodeCache,
  code : Bytes,
  at : Int32,
) -> Fetched raise @x86.DecodeError {
  guard at <= code.length() - 4 else { return Decoded(@x86.decode(code, at)) }
  let prefix = code.unsafe_read_uint32_le(at)
  // The decoder is deterministic for the same mode and instruction
  // bytes. Bytes belonging to the next instruction need not match.
  let first = (prefix & 255U).reinterpret_as_int()
  if self.single[first] is Some(found) {
    return found
  }
  let pair = prefix & 65535U
  let short = ((pair * 0x9e3779b1U) >> 23).reinterpret_as_int()
  if self.tags[short] == pair && self.pairs[short] is Some(found) {
    return found
  }
  let slot = (((prefix & 0xffffffU) * 0x9e3779b1U) >> 22).reinterpret_as_int()
  if self.entries[slot] is Some(Decoded(ins) as found) &&
    (
      self.keys[slot] == prefix ||
      (ins.len == 3 && ((self.keys[slot] ^ prefix) & 0xffffffU) == 0U)
    ) {
    return found
  }
  let ins = @x86.decode(code, at)
  let fetched = Decoded(ins)
  match ins.len {
    1 => self.single[first] = Some(fetched)
    2 => {
      self.tags[short] = pair
      self.pairs[short] = Some(fetched)
    }
    3 | 4 => {
      self.keys[slot] = prefix
      self.entries[slot] = Some(fetched)
    }
    _ => ()
  }
  fetched
}

///|
/// Keep a repeated hit on the interpreter path, outside the raising
/// decoder. Starts can overlap, so use the exact byte offset.
#inline
pub fn Image::known(self : Image, pc : UInt64) -> Fetched? {
  let offset = (pc - self.base).to_int()
  if self.contains(pc) && self.cache[offset >> 7] is Some(group) {
    group[offset & 127]
  } else {
    None
  }
}

///|
#inline
pub fn Image::fetch(
  self : Image,
  pc : UInt64,
  retain : Bool,
  cache~ : DecodeCache? = None,
) -> Fetched raise @x86.DecodeError {
  if self.known(pc) is Some(step) {
    return step
  }
  if !self.contains(pc) {
    raise @x86.Truncated
  }
  let offset = (pc - self.base).to_int()
  let decoder = if cache is Some(_) { cache } else { self.decoder }
  let decoded = if self.long_mode && decoder is Some(c) {
    c.decode(self.code, offset)
  } else {
    Decoded(@x86.decode(self.code, offset, long_mode=self.long_mode))
  }
  if retain {
    self.remember(offset, decoded)
  }
  decoded
}

///|
#inline
fn Image::remember(self : Image, offset : Int32, fetched : Fetched) -> Unit {
  let group = match self.cache[offset >> 7] {
    Some(cells) => cells
    None => {
      let cells = FixedArray::make(128, None)
      self.cache[offset >> 7] = Some(cells)
      cells
    }
  }
  group[offset & 127] = Some(fetched)
  self.step_count += 1
}

///|
/// Copied instruction bytes and their immutable raw IR. Only compiler
/// workers create these ranges. Decoded branches and relocations are
/// usable only at the original PC and in the original instruction mode.
pub struct LiftedRange {
  priv code : Bytes
  priv long_mode : Bool
  priv steps : Array[Step]
}

///|
pub fn Image::capture_range(self : Image, steps : Array[Step]) -> LiftedRange? {
  guard !steps.is_empty() && self.contains(steps[0].pc) else { return None }
  let first = steps[0].pc
  let mut pc = first
  for step in steps {
    guard step.pc == pc &&
      self.known(pc) is Some(Lifted(saved)) &&
      physical_equal(step, saved) else {
      return None
    }
    pc = step.next
  }
  let start = (first - self.base).to_int()
  guard pc > first && pc - self.base <= self.code.length().to_uint64() else {
    return None
  }
  let code = self.code[start:(pc - self.base).to_int()].to_owned()
  Some({ code, long_mode: self.long_mode, steps: steps.copy(), })
}

///|
pub fn Image::reuse_range(self : Image, saved : LiftedRange) -> Bool {
  let pc = saved.steps[0].pc
  guard self.long_mode == saved.long_mode && self.contains(pc) else {
    return false
  }
  let start = (pc - self.base).to_int()
  let end = start + saved.code.length()
  guard end <= self.code.length() && self.code[start:end] == saved.code[:] else {
    return false
  }
  for step in saved.steps {
    if self.known(step.pc) is None {
      self.remember((step.pc - self.base).to_int(), Lifted(step))
    }
  }
  true
}

///|
/// A cached step owns all its arrays. An unretained step borrowing a
/// buffer is only valid until the next use of that buffer.
pub fn Image::resolve(
  self : Image,
  pc : UInt64,
  fetched : Fetched,
  retain : Bool,
  scratch : StepBuffer?,
) -> Step {
  let ins = match fetched {
    Decoded(ins) => ins
    Lifted(step) => return step
  }
  if !retain && scratch is Some(buffer) {
    buffer.nodes.clear()
    buffer.writes.clear()
    buffer.stores.clear()
    return lift_into(ins, pc, self.long_mode, buffer)
  }
  let step = lift(ins, pc, long_mode=self.long_mode)
  let offset = (pc - self.base).to_int()
  if retain &&
    self.contains(pc) &&
    self.cache[offset >> 7] is Some(group) &&
    group[offset & 127] is Some(saved) &&
    physical_equal(saved, fetched) {
    group[offset & 127] = Some(Lifted(step))
  }
  step
}

///|
pub fn Image::step(
  self : Image,
  pc : UInt64,
  retain~ : Bool = true,
  scratch~ : StepBuffer? = None,
) -> Step raise @x86.DecodeError {
  self.resolve(pc, self.fetch(pc, retain), retain, scratch)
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
/// The background compiler can reuse decoded instructions and immutable
/// steps, but every job supplies its own branch and return observations.
pub fn Image::clear_observations(self : Image) -> Unit {
  self.jumps.clear()
  self.returns = -1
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
