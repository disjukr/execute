// SPDX-License-Identifier: MIT

///|
/// Compiler-worker data only. A slot holds the most recent raw block
/// and at most one grouping of it. Never retain a lease, CPU, callback,
/// branch weights, entry predicates or an emitted module.
pub struct WorkerCache {
  priv slots : FixedArray[BlockFacts?]
  priv mut hits : Int32
  priv mut groups : Int32
}

///|
pub fn WorkerCache::new() -> WorkerCache {
  { slots: FixedArray::make(512, None), hits: 0, groups: 0, }
}

///|
/// The CFG can change independently of the bytes. Reuse the literal
/// instruction range and the argument set. Recompute reachability and
/// all inter-block facts from this job's roots and observed edges.
pub struct BlockFacts {
  priv block : @cfg.Block
  priv raw : Array[@ir.Step]
  priv flat_data : Bool
  priv segment_guards : Int32
  priv range : @ir.LiftedRange?
  cycle : Bool
  stores : Bool
  priv mut inputs : Array[Int32]?
  priv mut options : Int32
  priv mut parts : Array[@optimize.Fragment]?
  priv mut mixed : Result[@optimize.Mixed, @optimize.MixedSkip]?
}

///|
fn same_steps(left : Array[@ir.Step], right : Array[@ir.Step]) -> Bool {
  guard left.length() == right.length() else { return false }
  for i, step in left {
    if !physical_equal(step, right[i]) {
      return false
    }
  }
  true
}

///|
fn bucket(image : @ir.Image, pc : UInt64) -> Int32 {
  let pos = (pc - image.base).to_int()
  let prefix = image.code[pos].to_int()
  ((pos * 131 + prefix * 17) ^ (pos >> 7)) & 511
}

///|
pub fn WorkerCache::restore(
  cache : WorkerCache,
  image : @ir.Image,
  pc : UInt64,
) -> Bool {
  image.contains(pc) &&
  cache.slots[bucket(image, pc)] is Some(old) &&
  old.block.pc == pc &&
  old.range is Some(saved) &&
  image.reuse_range(saved)
}

///|
fn WorkerCache::analyze(
  cache : WorkerCache,
  blocks : Array[@cfg.Block],
  image : @ir.Image,
  flat_data : Bool,
) -> Array[BlockFacts] {
  cache.hits = 0
  cache.groups = 0
  blocks.map(b => {
    let index = bucket(image, b.pc)
    if cache.slots[index] is Some(old) &&
      old.block.pc == b.pc &&
      old.flat_data == flat_data &&
      same_steps(old.raw, b.steps) &&
      old.block.successors == b.successors {
      cache.hits += 1
      old
    } else {
      let retain = b.steps.length() <= 24
      let (block, segment_guards) = if image.long_mode {
        (b, 0)
      } else {
        @optimize.flat_block(b, flat_data)
      }
      let facts = {
        block,
        raw: b.steps,
        flat_data,
        segment_guards,
        range: if retain {
          image.capture_range(b.steps)
        } else {
          None
        },
        cycle: b.successors.contains(b.pc),
        stores: b.steps.any(s => !s.barrier && !s.stores.is_empty()),
        inputs: None,
        options: -1,
        parts: None,
        mixed: None,
      }
      // Large generated routines must not pin unbounded IR.
      if retain {
        cache.slots[index] = Some(facts)
      }
      facts
    }
  })
}

///|
pub fn WorkerCache::counts(cache : WorkerCache) -> (Int32, Int32) {
  (cache.hits, cache.groups)
}

///|
pub fn BlockFacts::arguments(self : BlockFacts) -> Array[Int32] {
  if self.inputs is Some(inputs) {
    return inputs
  }
  let inputs = arguments(self.block)
  self.inputs = Some(inputs)
  inputs
}

///|
/// These boundaries describe the faulting operations, register writes,
/// and same-page proofs. A promoted block may use them verbatim before
/// folding with the new incoming state. Never memoize a folded result.
pub fn WorkerCache::baseline(
  cache : WorkerCache,
  facts : BlockFacts,
  group_reads~ : Bool,
  group_stores~ : Bool,
) -> Array[@optimize.Fragment] {
  let flags = group_reads.to_int() + group_stores.to_int() * 2
  if facts.options == flags && facts.parts is Some(parts) {
    cache.groups += 1
    return parts
  }
  let parts = @optimize.baseline(
    facts.block.steps,
    group_reads~,
    group_stores~,
    group_fields=facts.cycle,
  )
  facts.options = flags
  facts.parts = Some(parts)
  parts
}

///|
/// This local plan is derived from the original steps alone. Cache
/// both answers. Eligibility, weight and lease checks stay at use sites.
pub fn BlockFacts::mixed_plan(
  self : BlockFacts,
) -> (Result[@optimize.Mixed, @optimize.MixedSkip], Bool) {
  if self.mixed is Some(plan) {
    return (plan, true)
  }
  let plan = @optimize.mixed_block(self.block.steps)
  self.mixed = Some(plan)
  (plan, false)
}

///|
/// Restored image ranges always contain the original, unguarded steps.
/// A specialized grouping can be reused only together with its mask.
/// Retain the new job's entry and successor metadata.
pub fn prepare_region(
  blocks : Array[@cfg.Block],
  source : @ir.Image,
  cache : WorkerCache?,
  flat_data~ : Bool,
) -> (Array[@cfg.Block], Int32, (WorkerCache, Array[BlockFacts])?) {
  let reuse = if cache is Some(memo) && blocks.all(b => source.contains(b.pc)) {
    Some((memo, memo.analyze(blocks, source, flat_data)))
  } else {
    None
  }
  guard !source.long_mode else { return (blocks, 0, reuse) }
  let mut result = blocks
  let mut mask = 0
  for i, b in blocks {
    let (changed, used) = match reuse {
      Some((_, facts)) => (facts[i].block, facts[i].segment_guards)
      None => @optimize.flat_block(b, flat_data)
    }
    if used != 0 {
      if mask == 0 {
        result = blocks.copy()
      }
      result[i] = { ..b, steps: changed.steps, }
      mask = mask | used
    }
  }
  (result, mask, reuse)
}
