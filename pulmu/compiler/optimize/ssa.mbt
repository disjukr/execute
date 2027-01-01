// SPDX-License-Identifier: MIT

///|
/// Each fragment takes the current architectural slots as block arguments.
/// At most its first instruction can fault. Later loads must be covered
/// by its check. This keeps the entry state valid on every fault edge.
pub(all) struct Fragment {
  start : Int32
  end : Int32
  step : @ir.Step
  // IDs of translated pointers whose entire operand fits one page.
  single_page : Array[Int32]
  grouped_reads : Bool
  grouped_stores : Bool
}

///|
fn effects(s : @ir.Step) -> Bool {
  if s.barrier {
    return true
  }
  for n in s.nodes {
    if n
      is (Check(_, _, _, _)
      | Load(_, _, _)
      | SkipIfZero(_, _)
      | CommitIf(_, _)
      | TrapIf(_, _)) {
      return true
    }
  }
  !s.stores.is_empty()
}

///|
fn compact(
  s : @ir.Step,
  v : Values?,
  single : Array[Int32],
  redundant : Map[Int32, Bool]?,
  guards~ : Array[(Int32, UInt64)]? = None,
  flat_data~ : Bool = false,
  read_pages~ : Map[Int32, UInt64]? = None,
) -> @ir.Step {
  let size = @ir.SLOTS + s.nodes.length()
  let live = FixedArray::make(size, false)
  fn mark(id : Int32) -> Unit {
    live[id] = true
  }
  for (_, v) in s.writes {
    live[v] = true
  }
  if guards is Some(roots) {
    for (id, _) in roots {
      mark(id)
    }
  }
  for store in s.stores {
    live[store.address] = true
    live[store.value] = true
  }
  for i = s.nodes.length() - 1; i >= 0; i = i - 1 {
    let n = s.nodes[i]
    if n
      is (Check(_, _, _, _)
      | Load(_, _, _)
      | SkipIfZero(_, _)
      | CommitIf(_, _)
      | TrapIf(_, _)) {
      if !(redundant is Some(elided) && elided.contains(@ir.SLOTS + i)) {
        live[@ir.SLOTS + i] = true
      }
    }
    if live[@ir.SLOTS + i] {
      n.each_input(mark)
    }
  }
  let mapping = FixedArray::make(size, 0)
  fn rename(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      id
    } else {
      mapping[id]
    }
  }
  let nodes = []
  for i, n in s.nodes {
    if live[@ir.SLOTS + i] {
      if flat_data && data_base_mask(n) != 0 && n is Bin(Add, _, offset) {
        mapping[@ir.SLOTS + i] = rename(offset)
        continue
      }
      mapping[@ir.SLOTS + i] = @ir.SLOTS + nodes.length()
      if n is Check(address, width, aligned, writes) &&
        width > 0 &&
        width <= 4096 &&
        (
          (aligned && (width & (width - 1)) == 0) ||
          (
            v is Some(facts) &&
            @bounds.within_page(
              (facts.bits(address).may & 4095UL).to_int(),
              width,
            )
          )
        ) {
        let ptr = @ir.SLOTS + nodes.length()
        single.push(ptr)
        // An aligned access by itself says nothing about the page
        // number. Here the range proof bounds the last byte as well.
        if read_pages is Some(pages) && !aligned && !writes && v is Some(facts) {
          let bits = facts.bits(address)
          let page = bits.must & 0xfffff000UL
          if bits.may <= 0xffffffffUL && (bits.may & 0xfffff000UL) == page {
            pages[ptr] = page
          }
        }
      }
      nodes.push(map_inputs(n, rename))
    }
  }
  let writes = s.writes.map(fn(pair) { (pair.0, rename(pair.1)) })
  if guards is Some(roots) {
    for i, pair in roots {
      roots[i] = (rename(pair.0), pair.1)
    }
  }
  let stores = s.stores.map(fn(store) {
    { ..store, address: rename(store.address), value: rename(store.value), }
  })
  { ..s, nodes, writes, stores, }
}

///|
fn fuse(
  steps : Array[@ir.Step],
  start : Int32,
  end : Int32,
  inputs : FixedArray[Bits],
  memory : Memory?,
) -> (Fragment, Memory?) {
  let v : Values = { nodes: [], seen: Map([]), facts: [], inputs, }
  let redundant : Map[Int32, Bool]? = if memory is Some(_) {
    Some(Map([]))
  } else {
    None
  }
  let mut scratch = 0
  for i = start; i < end; i = i + 1 {
    if steps[i].nodes.length() > scratch {
      scratch = steps[i].nodes.length()
    }
  }
  let ids = FixedArray::make(@ir.SLOTS + scratch, 0)
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  let stores = []
  fn resolve(id : Int32) -> Int32 {
    ids[id]
  }
  for i = start; i < end; i = i + 1 {
    let s = steps[i]
    for slot in 0..<@ir.SLOTS {
      ids[slot] = args[slot]
    }
    for k, node in s.nodes {
      let mapped = map_inputs(node, resolve)
      ids[@ir.SLOTS + k] = if memory is Some(state) &&
        mapped is Load(ptr, offset, width) &&
        redundant is Some(elided) &&
        state.forward(v, ptr, offset, width, elided) is Some(id) {
        id
      } else {
        v.fold(mapped)
      }
    }
    for store in s.stores {
      stores.push({
        ..store,
        address: resolve(store.address),
        value: resolve(store.value),
      })
    }
    for (slot, id) in s.writes {
      args[slot] = ids[id]
    }
  }
  let writes = []
  for slot, value in args {
    if slot != value {
      writes.push((slot, value))
    }
  }
  let single_page = []
  let step = compact(
    {
      ..steps[end - 1],
      barrier: steps[start].barrier,
      pc: steps[start].pc,
      nodes: v.nodes,
      writes,
      stores,
    },
    Some(v),
    single_page,
    redundant,
  )
  let next = memory.map(state => state.commit(v, writes, stores))
  // Only the success edge reaches the next fragment. Commit all the
  // facts in parallel, matching overlapping register assignments.
  let outputs = writes.map(pair => v.bits(pair.1))
  for i, pair in writes {
    inputs[pair.0] = outputs[i]
  }
  (
    {
      start,
      end,
      step,
      single_page,
      grouped_reads: false,
      grouped_stores: false,
    },
    next,
  )
}

///|
/// Resolve all source operands before updating any destination (XCHG).
/// The next instruction reads the new versions, including stack updates.
fn commit_versions(
  args : FixedArray[Int32],
  step : @ir.Step,
  resolve : (Int32) -> Int32,
) -> Unit {
  let updates = step.writes.map(pair => resolve(pair.1))
  for j, pair in step.writes {
    args[pair.0] = updates[j]
  }
}

///|
fn changed_versions(args : FixedArray[Int32]) -> Array[(Int32, Int32)] {
  let writes = []
  for slot, value in args {
    if slot != value {
      writes.push((slot, value))
    }
  }
  writes
}

///|
/// A baseline region has a single budget guard. Keep every fault and
/// code-store boundary, but only compute register versions that can
/// escape between those boundaries. No value numbering or dataflow
/// across blocks is needed on the thread that requested compilation.
pub fn baseline(
  steps : Array[@ir.Step],
  group_reads~ : Bool = false,
  group_stores~ : Bool = false,
  group_fields~ : Bool = false,
) -> Array[Fragment] {
  baseline_parts(steps, group_reads, false, group_stores~, group_fields~)
}

///|
fn baseline_parts(
  steps : Array[@ir.Step],
  group_reads : Bool,
  whole_iteration : Bool,
  group_stores~ : Bool = false,
  group_fields~ : Bool = false,
) -> Array[Fragment] {
  let parts = []
  let mut start = 0
  let mut reads = None
  for end = 1; end <= steps.length(); end = end + 1 {
    if end <= start {
      continue
    }
    if group_stores &&
      end == start + 1 &&
      end < steps.length() &&
      !steps[start].stores.is_empty() &&
      covered_stores(steps, start, group_fields) is Some(group) {
      parts.push(group)
      start = group.end
      continue
    }
    if whole_iteration && end < steps.length() {
      continue
    }
    // Keep the last packed operation in a register chain separate
    // from any following integer work so it can share the SIMD guard.
    if !boundary(steps, end, true) &&
      !(end >= 2 &&
      steps[end - 1].nodes is [Float4(_, _, _, _, _, _), ..] &&
      steps[end - 2].nodes is [Float4(_, _, _, _, _, _), ..]) {
      continue
    }
    if group_reads && reads is None && end < steps.length() {
      reads = covered_reads(steps, start, group_fields)
    }
    if reads is Some((offsets, _)) && end - start < offsets.length() {
      continue
    }
    let single_page = []
    let step = if end == start + 1 {
      steps[start]
    } else {
      // Normally a possible fault ends a fragment. A guarded iteration
      // either proves all accesses or re-enters the precise path.
      let args = FixedArray::makei(@ir.SLOTS, i => i)
      let nodes = []
      let mut stores = steps[end - 1].stores
      let redundant : Map[Int32, Bool]? = if reads is Some(_) {
        Some(Map([]))
      } else {
        None
      }
      let mut scratch = 0
      for i = start; i < end; i = i + 1 {
        scratch = scratch.max(steps[i].nodes.length())
      }
      let ids = FixedArray::make(scratch, 0)
      let mut shared_ptr = -1
      for i = start; i < end; i = i + 1 {
        fn resolve(id : Int32) -> Int32 {
          if id < @ir.SLOTS {
            args[id]
          } else {
            ids[id - @ir.SLOTS]
          }
        }
        for k, n in steps[i].nodes {
          if i == start &&
            reads is Some((_, span)) &&
            n is Check(a, _, false, false) {
            shared_ptr = @ir.SLOTS + nodes.length()
            ids[k] = shared_ptr
            nodes.push(@ir.Node::Check(resolve(a), span, false, false))
            continue
          }
          if i > start &&
            reads is Some((offsets, _)) &&
            i - start < offsets.length() &&
            redundant is Some(dead) {
            if n is Check(_, _, _, _) {
              dead[@ir.SLOTS + nodes.length()] = true
            } else if n is Load(_, _, width) {
              ids[k] = @ir.SLOTS + nodes.length()
              nodes.push(@ir.Node::Load(shared_ptr, offsets[i - start], width))
              continue
            }
          }
          ids[k] = baseline_value(nodes, map_inputs(n, resolve))
        }
        if whole_iteration && !steps[i].stores.is_empty() {
          stores = steps[i].stores.map(s => {
            ..s,
            address: resolve(s.address),
            value: resolve(s.value),
          })
        }
        commit_versions(args, steps[i], resolve)
      }
      compact(
        {
          ..steps[end - 1],
          barrier: steps[start].barrier,
          pc: steps[start].pc,
          nodes,
          writes: changed_versions(args),
          stores,
        },
        None,
        single_page,
        redundant,
      )
    }
    parts.push({
      start,
      end,
      step,
      single_page,
      grouped_reads: reads is Some(_),
      grouped_stores: false,
    })
    reads = None
    start = end
  }
  parts
}

///|
fn boundary(steps : Array[@ir.Step], i : Int32, split_stores : Bool) -> Bool {
  i == steps.length() ||
  steps[i - 1].branches ||
  steps[i - 1].event is Some(_) ||
  (split_stores && !steps[i - 1].stores.is_empty()) ||
  // Keep the final step of an x87 group visible to both compilers.
  // A following integer update or branch must not absorb the step
  // that supplies the observable C1 or comparison result.
  (
    steps[i - 1].x87 is Some(_) &&
    ((i >= 2 && steps[i - 2].x87 is Some(_)) || single_candidate(steps[i - 1]))
  ) ||
  effects(steps[i])
}

///|
pub fn optimize(
  steps : Array[@ir.Step],
  split_stores~ : Bool = false,
  private_memory~ : Bool = false,
) -> Array[Fragment] {
  analyze(
    steps,
    split_stores,
    private_memory,
    FixedArray::make(@ir.SLOTS, any_bits),
  )
}

///|
/// Fold a block with the caller's incoming facts. Keep every supplied
/// baseline fragment boundary and update facts for the next fragment.
pub fn refine(
  steps : Array[@ir.Step],
  groups : Array[Fragment]?,
  state : FixedArray[Bits],
) -> Array[Fragment] {
  if groups is Some(parts) {
    parts.map(part => {
      let (folded, _) = fuse([part.step], 0, 1, state, None)
      { ..part, step: folded.step, single_page: folded.single_page, }
    })
  } else {
    analyze(steps, true, false, state)
  }
}

///|
fn analyze(
  steps : Array[@ir.Step],
  split_stores : Bool,
  private_memory : Bool,
  inputs : FixedArray[Bits],
) -> Array[Fragment] {
  let fragments = []
  let mut memory = if private_memory { Some(Memory::new()) } else { None }
  let mut start = 0
  for i = 1; i <= steps.length(); i = i + 1 {
    if boundary(steps, i, split_stores) {
      let barrier = steps[start].barrier
      let (fragment, next) = fuse(
        steps,
        start,
        i,
        inputs,
        if barrier {
          None
        } else {
          memory
        },
      )
      fragments.push(fragment)
      memory = next
      if i < steps.length() &&
        (steps[i - 1].branches || steps[i - 1].event is Some(_)) {
        inputs.fill(any_bits)
        memory = None
      }
      if private_memory && memory is None {
        memory = Some(Memory::new())
      }
      start = i
    }
  }
  fragments
}

///|
pub const CS_LIMIT_GUARD = 16

///|
/// Elide only the compatibility limit test on the committed PC.
/// An indirect call still has to validate and load its target.
fn code_limit(s : @ir.Step) -> Int32? {
  guard s.branches && s.event is None && (@cfg.call(s) || @cfg.returns(s)) else {
    return None
  }
  fn node(id : Int32) -> @ir.Node? {
    if id >= @ir.SLOTS {
      Some(s.nodes[id - @ir.SLOTS])
    } else {
      None
    }
  }
  for j, check in s.nodes {
    if check is TrapIf(cond, 18) &&
      node(cond) is Some(Bin(Lt, limit, sum)) &&
      node(limit) is Some(Literal(0xffffffffUL)) &&
      node(sum) is Some(Bin(Add, dest, bias)) &&
      node(bias) is Some(Bin(Shr, @ir.CODE_SELECTORS, shift)) &&
      node(shift) is Some(Literal(32UL)) &&
      s.writes.contains((@ir.PC, dest)) {
      return Some(@ir.SLOTS + j)
    }
  }
  None
}

///|
/// A PE32 effective address wraps before its segment base is added.
/// Only discard that final addition under a live zero-base guard.
/// Preserve address-size truncation, checks and all FS/GS arithmetic.
fn data_base_mask(node : @ir.Node) -> Int32 {
  if node is Bin(Add, seg, _) &&
    seg >= @ir.DATA_BASES &&
    seg < @ir.DATA_BASES + 4 {
    1 << (seg - @ir.DATA_BASES)
  } else {
    0
  }
}

///|
/// Bits 0..3 refer to ES, CS, SS and DS bases. Bit 4 guards the CS
/// limit. Compile both kinds of checks together so a CALL or RET
/// has one compact step while the worker retains the original lift.
pub fn flat_block(b : @cfg.Block, flat_data : Bool) -> (@cfg.Block, Int32) {
  let mut mask = 0
  let mut steps = b.steps
  for i, s in b.steps {
    let mut used = 0
    if flat_data {
      for n in s.nodes {
        used = used | data_base_mask(n)
      }
    }
    let limit = if i + 1 == b.steps.length() && code_limit(s) is Some(id) {
      used = used | CS_LIMIT_GUARD
      Some(Map([(id, true)]))
    } else {
      None
    }
    if used != 0 {
      if mask == 0 {
        steps = b.steps.copy()
      }
      mask = mask | used
      steps[i] = compact(s, None, [], limit, flat_data~)
    }
  }
  if mask == 0 {
    (b, 0)
  } else {
    ({ ..b, steps, }, mask)
  }
}
