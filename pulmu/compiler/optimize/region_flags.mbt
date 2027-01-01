// SPDX-License-Identifier: MIT

///|
/// Values used only to reconstruct the guest on exit have a different
/// lifetime from operands of subsequent instructions. A recipe never
/// contains memory, a floating helper, a trap or another guest effect.
/// Parameter(i) is a captured scalar, not a live architectural slot.
#derive(Eq)
pub(all) struct FlagRecovery {
  nodes : Array[@ir.Node]
  writes : Array[(Int32, Int32)]
}

///|
pub(all) struct DeferredFlags {
  early : FixedArray[Bool]
  live : Array[(Int32, Int32)]
  capture : Array[Int32]
  recover : FlagRecovery
}

///|
/// The two possible committed PCs are already known. Test the boolean
/// that selected them, even when it was produced in an earlier block.
pub(all) struct BranchFlag {
  slot : Int32
  set : UInt64
  clear : UInt64
}

///|
pub(all) struct RegionPlan {
  flags : Array[Array[DeferredFlags?]]
  branches : Array[BranchFlag?]
  stack : RegionStack?
  fields : Map[UInt64, RegionAccess]?
  spans : Array[StackSpan?]
  cursor : RegionRange?
  schedule : RegionSchedule?
  input_flags : Bool
  cells : Array[Map[Int32, FloatSite]]?
}

///|
fn arithmetic_flag(slot : Int32) -> Bool {
  slot >= @ir.CF && slot <= @ir.OF
}

///|
/// Recognise a flag or its boolean negation. The flag must still
/// contain exactly the value used by the Select after parallel commit.
fn selected_flag(item : RegionStep) -> BranchFlag? {
  let s = item.step
  guard s.branches && s.event is None && !s.barrier else { return None }
  for (dst, value) in s.writes {
    guard dst == @ir.PC &&
      value >= @ir.SLOTS &&
      s.nodes[value - @ir.SLOTS] is Select(cond, yes, no) &&
      yes >= @ir.SLOTS &&
      no >= @ir.SLOTS &&
      s.nodes[yes - @ir.SLOTS] is CodeAddress(a) &&
      s.nodes[no - @ir.SLOTS] is CodeAddress(b) else {
      continue
    }
    let (bit, set, clear) = if cond >= @ir.SLOTS &&
      s.nodes[cond - @ir.SLOTS] is Bin(Eq, x, y) &&
      y >= @ir.SLOTS &&
      s.nodes[y - @ir.SLOTS] is Literal(0UL) {
      (x, b, a)
    } else {
      (cond, a, b)
    }
    for (slot, id) in s.writes {
      if arithmetic_flag(slot) && id == bit {
        return Some({ slot, set, clear, })
      }
    }
    if arithmetic_flag(bit) && item.value(bit) == item.after.slots[bit] {
      return Some({ slot: bit, set, clear, })
    }
  }
  None
}

///|
/// Compute uses of each version including those flowing through joins
/// and backedges. Demand on a block parameter reaches every incoming
/// value. Exit points retain complete maps even for non-demanded slots.
fn RegionGraph::normal_uses(
  self : RegionGraph,
  blocks : Array[@cfg.Block],
  guards : Array[Array[Int32]],
  preserve_raw~ : Bool = false,
  exits~ : FixedArray[Bool]? = None,
  branches : Array[BranchFlag?],
) -> FixedArray[Bool] {
  let used = FixedArray::make(self.count, false)
  let queue = []
  fn need(id : Int32) -> Unit {
    if !used[id] {
      used[id] = true
      if self.phis.contains(id) {
        queue.push(id)
      }
    }
  }
  for block, body in self.code {
    for slot in guards[block] {
      need(body[0].before.slots[slot])
    }
    if branches[block] is Some(branch) {
      need(self.out[block][branch.slot])
    }
    if exits is Some(visible) && visible[block] {
      for slot in @ir.CF..<(@ir.OF + 1) {
        need(self.out[block][slot])
      }
    }
    need(self.out[block][@ir.PC])
    for item in body {
      let s = item.step
      s.each_input(id => if id < @ir.SLOTS { need(item.value(id)) })
      // A grouped check can fall back to the original instructions.
      // Preserve raw operands read before a flag's first definition.
      // A partial writer must not leave a stale recipe for a changed
      // bit, or discard an untouched bit needed at another exit.
      let mut defined = 0
      let mut changed_flags = 0
      for (slot, _) in s.writes {
        if arithmetic_flag(slot) {
          changed_flags += 1
        }
      }
      let mut fence = changed_flags != 0 && changed_flags != @ir.OF - @ir.CF + 1
      for i in item.before.retired..<item.after.retired {
        let raw = blocks[block].steps[i]
        // A normalized constant shift drops the old flags from a
        // zero-count arm proved impossible. Only demand those raw
        // operands if the backend can still emit the original steps.
        if item.raw_inputs || preserve_raw || raw.x87 is Some(_) {
          raw.each_input(id => {
            if arithmetic_flag(id) && (defined & (1 << id)) == 0 {
              need(item.value(id))
            }
          })
        }
        let mut changed = 0
        for (slot, _) in raw.writes {
          if arithmetic_flag(slot) {
            changed = changed | (1 << slot)
          }
        }
        if (changed != 0 && changed.popcnt() != @ir.OF - @ir.CF + 1) ||
          raw.event is Some(_) ||
          raw.barrier ||
          raw.nodes.any(n => n is CommitIf(_, _)) {
          fence = true
        }
        defined = defined | changed
      }
      if fence {
        for slot in @ir.CF..<(@ir.OF + 1) {
          need(item.value(slot))
        }
      }
    }
  }
  while queue.pop() is Some(id) {
    for arg in self.phis[id].args {
      need(arg)
    }
  }
  used
}

///|
/// Split the expression DAG at the last hot use. Capture only the
/// frontier, never an address to load after the guest could change it.
fn delayed_flags(
  s : @ir.Step,
  after : Point,
  used : FixedArray[Bool],
  covered~ : Bool = false,
) -> DeferredFlags? {
  split_flags(s, slot => !used[after.slots[slot]], covered~)
}

///|
/// A prefix can retire together only after a block-wide budget check.
/// Each side exit still owns a precise PC and a count of committed
/// instructions. A single flag recipe may cover several such exits.
pub(all) struct Prefix32 {
  count : Int32
  defer_pc : Bool
  pending : Bool
  restore : FlagRecovery?
  flags : DeferredFlags?
}

///|
fn flag_mask(s : @ir.Step) -> Int32 {
  let mut mask = 0
  for (slot, _) in s.writes {
    if arithmetic_flag(slot) {
      mask = mask | (1 << slot)
    }
  }
  mask
}

///|
/// A fault precedes the assignments of this fragment. Code writes
/// signal a separate exit after all the assignments. Disallow special
/// exits, scalar restarts, and reads of an intermediate PC.
fn prefix_step(part : Fragment) -> Bool {
  let s = part.step
  guard !part.grouped_reads &&
    !part.grouped_stores &&
    !s.barrier &&
    s.event is None &&
    s.x87 is None &&
    s.nodes.all(n => pure_integer(n) || n is (Check(_, _, _, _) | Load(_, _, _))) &&
    s.writes.any(w => w.0 == @ir.PC) else {
    return false
  }
  let mut reads = false
  s.each_input(id => if id == @ir.PC { reads = true })
  !reads
}

///|
/// The first subsequent flag writer closes the interval. Defer only
/// bits that die there without being read, including by that writer.
fn replaced_flags32(
  parts : Array[Fragment],
  link : FixedArray[Bool],
  i : Int32,
) -> (Int32, DeferredFlags)? {
  let s = parts[i].step
  guard s.writes.any(w => w.0 == @ir.PF) else { return None }
  let mut used = 0
  for j in (i + 1)..<parts.length() {
    if !link[j - 1] {
      break
    }
    let t = parts[j].step
    t.each_input(id => if arithmetic_flag(id) { used = used | (1 << id) })
    let written = flag_mask(t)
    if written != 0 {
      let dead = written & used.lnot()
      guard dead.popcnt() >= 3 &&
        split_flags(s, slot => (dead & (1 << slot)) != 0, covered=true)
        is Some(flags) else {
        return None
      }
      return Some((j, flags))
    }
  }
  None
}

///|
pub fn prefixes32(parts : Array[Fragment]) -> Array[Prefix32]? {
  let n = parts.length()
  guard n >= 2 else { return None }
  let link = FixedArray::make(n, false)
  let mut prev = false
  let mut any = false
  for i, part in parts {
    let eligible = prefix_step(part)
    if prev && eligible {
      let s = parts[i - 1].step
      if !s.branches &&
        s.writes.any(w => {
          w.0 == @ir.PC &&
          w.1 >= @ir.SLOTS &&
          s.nodes[w.1 - @ir.SLOTS] is CodeAddress(pc) &&
          pc == part.step.pc
        }) {
        link[i - 1] = true
        any = true
      }
    }
    prev = eligible
  }
  guard any else { return None }
  let plans = []
  let mut count = 0
  let mut until = 0
  let mut recovery = None
  for i, part in parts {
    let pending = recovery is Some(_)
    let restore = if i == until {
      let value = recovery
      recovery = None
      value
    } else {
      None
    }
    let flags = if link[i] &&
      recovery is None &&
      replaced_flags32(parts, link, i) is Some((end, plan)) {
      until = end
      recovery = Some(plan.recover)
      Some(plan)
    } else {
      None
    }
    plans.push({ count, defer_pc: link[i], pending, restore, flags, })
    count = if link[i] { count + part.end - part.start } else { 0 }
  }
  Some(plans)
}

///|
/// Per public label, keep the entry requirement separate from the set
/// an incoming edge may defer. An ADC needs CF but replaces five other
/// bits. A transparent block may only forward an unread bit.
pub struct InputFlags32 {
  load : FixedArray[Bool]
  replace : FixedArray[Int32]
  forward : FixedArray[Bool]
}

///|
/// Scan each raw prefix once, including operands on the scalar retry
/// path. PF is the flag bank's commit marker. Stop at the first write,
/// even if that write cannot discard any incoming flags.
pub fn input_flags32(blocks : Array[@cfg.Block]) -> InputFlags32? {
  let count = @ir.OF - @ir.CF + 1
  // Keep the existing entry heuristic independent of the exit plan.
  let mut writes = false
  let mut early = 0
  let load = FixedArray::make(blocks.length(), false)
  let replace = FixedArray::make(blocks.length(), 0)
  let forward = FixedArray::make(blocks.length(), false)
  for i, b in blocks {
    let mut used = 0
    let mut blocked = false
    for j, s in b.steps {
      s.each_input(id => if arithmetic_flag(id) { used = used | (1 << id) })
      let mask = flag_mask(s)
      if !load[i] &&
        (
          used != 0 ||
          s.barrier ||
          s.event is Some(_) ||
          (mask != 0 && mask.popcnt() != count)
        ) {
        load[i] = true
        early += 1
        // Cap the number of loads in mixed bodies.
        if early * 3 > blocks.length() {
          return None
        }
      }
      blocked = blocked ||
        s.nodes.any(n => n is (CommitIf(_, _) | SkipIfZero(_)))
      if s.barrier || s.event is Some(_) {
        break
      }
      if mask != 0 {
        writes = writes || !load[i]
        // Accept a full assignment or a partial one such as INC.
        // Carry then stays live across the entry and on every exit.
        if !blocked && mask.popcnt() >= count - 1 && (mask & (1 << @ir.PF)) != 0 {
          replace[i] = mask & used.lnot()
        }
        break
      }
      if !blocked &&
        j + 1 == b.steps.length() &&
        b.successors is [to] &&
        @cfg.fixed_target(s) == Some(to) {
        forward[i] = true
        replace[i] = used.lnot()
      }
    }
  }
  if writes {
    Some({ load, replace, forward, })
  } else {
    None
  }
}

///|
/// Keep every flag read by either internal arm. An external target,
/// budget cut, code write or fault reaches the common recovery code.
/// A RET, indirect transfer or unknown label beyond a transparent
/// jump can re-enter this body, so it is not a proof of replacement.
pub fn InputFlags32::defer_at(
  self : InputFlags32,
  s : @ir.Step,
  block : @cfg.Block,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
) -> DeferredFlags? {
  guard s.writes.length() >= @ir.OF - @ir.CF &&
    !s.barrier &&
    s.event is None &&
    s.stores.is_empty() else {
    return None
  }
  let mut movable = flag_mask(s)
  guard movable.popcnt() >= 3 &&
    (movable & (1 << @ir.PF)) != 0 &&
    !s.nodes.any(n => n is (CommitIf(_, _) | SkipIfZero(_))) else {
    return None
  }
  if !@cfg.two_targets(block) {
    guard block.successors is [to] &&
      @cfg.fixed_target(block.steps[block.steps.length() - 1]) == Some(to) else {
      return None
    }
  }
  let mut internal = false
  for pc in block.successors {
    guard labels.get(pc) is Some(first) else { continue }
    internal = true
    let mut i = first
    // A pair of simple jumps covers split arms joining a later writer.
    // Bound the number of lookups per edge even on cyclic input.
    for depth in 0..<3 {
      movable = movable & self.replace[i]
      guard movable.popcnt() >= 3 else { return None }
      if !self.forward[i] {
        break
      }
      guard depth < 2 && labels.get(blocks[i].successors[0]) is Some(next) else {
        return None
      }
      i = next
    }
  }
  guard internal else { return None }
  split_flags(s, slot => (movable & (1 << slot)) != 0, covered=false)
}

///|
/// Reuse the normal SSA recovery graph across a private function
/// boundary. The mask excludes every incoming bit the consumer uses.
pub fn defer_return_flags(s : @ir.Step, mask : Int32) -> DeferredFlags? {
  split_flags(s, slot => (mask & (1 << slot)) != 0, covered=false)
}

///|
fn split_flags(
  s : @ir.Step,
  defer_bit : (Int32) -> Bool,
  covered~ : Bool,
  extra~ : Array[Int32]? = None,
  floats~ : Bool = false,
) -> DeferredFlags? {
  guard !s.barrier &&
    s.event is None &&
    (covered || s.stores.is_empty()) &&
    s.writes.any(w => w.0 == @ir.PF) else {
    return None
  }
  let live = []
  let late = []
  for pair in s.writes {
    if arithmetic_flag(pair.0) && defer_bit(pair.0) {
      late.push(pair)
    } else {
      live.push(pair)
    }
  }
  guard late.length() >= 3 else { return None }
  let early = FixedArray::make(@ir.SLOTS + s.nodes.length(), false)
  fn mark(id : Int32) -> Unit {
    early[id] = true
  }
  for (_, id) in live {
    mark(id)
  }
  if extra is Some(values) {
    for id in values {
      mark(id)
    }
  }
  for store in s.stores {
    mark(store.address)
    mark(store.value)
  }
  let mut saved = 0
  for i = s.nodes.length() - 1; i >= 0; i = i - 1 {
    let n = s.nodes[i]
    if n is (Check(_, _, _, false) | Load(_, _, _)) ||
      (covered && n is Check(_, _, _, true)) ||
      (floats && n is FloatBinary(_, 32, _, _)) {
      early[@ir.SLOTS + i] = true
    } else if !pure_integer(n) {
      return None
    }
    if early[@ir.SLOTS + i] {
      n.each_input(mark)
    } else if !(n is (Literal(_) | CodeAddress(_))) {
      saved += 1
    }
  }
  guard saved > 0 else { return None }
  let nodes : Array[@ir.Node] = []
  let capture = []
  let ids = FixedArray::make(early.length(), -1)
  fn rename(id : Int32) -> Int32 {
    if ids[id] < 0 {
      ids[id] = @ir.SLOTS + nodes.length()
      if id >= @ir.SLOTS &&
        s.nodes[id - @ir.SLOTS] is (Literal(_) | CodeAddress(_)) {
        nodes.push(s.nodes[id - @ir.SLOTS])
      } else {
        nodes.push(Parameter(capture.length()))
        capture.push(id)
      }
    }
    ids[id]
  }
  for i, node in s.nodes {
    if !early[@ir.SLOTS + i] && !(node is (Literal(_) | CodeAddress(_))) {
      let remapped = map_inputs(node, rename)
      ids[@ir.SLOTS + i] = @ir.SLOTS + nodes.length()
      nodes.push(remapped)
    }
  }
  let writes = late.map(pair => (pair.0, rename(pair.1)))
  guard capture.length() <= 4 && saved + late.length() > capture.length() + 1 else {
    return None
  }
  Some({ early, live, capture, recover: { nodes, writes, }, })
}

///|
/// Optional analyses on the same closed, multi-block function graph.
/// An empty projection still leaves the flag result independent.
pub(all) struct BodyValues {
  widths : Map[(Int32, Int32), WordPlan]
  locate : ((@ir.Step, Int32, Int32) -> Int32?)?
  reduce : Bool
  mut schedule : RegionSchedule?
  mut stack : RegionStack?
}

///|
/// A mask may leave all 64 bits unchanged at one use of an SSA
/// definition, but not at a sibling reached on another branch.
/// Index the proof by the *node*, not the source's definition.
fn RegionGraph::body_words(
  graph : RegionGraph,
  blocks : Array[@cfg.Block],
  out : Map[(Int32, Int32), WordPlan],
  unchanged~ : Map[Int32, Int32]? = None,
) -> Unit {
  graph.word_inputs(blocks, (i, k, v) => {
    let item = graph.code[i][k]
    let s = item.step
    if unchanged is Some(masks) {
      for j, n in s.nodes {
        if n is Bin(And, x, k) &&
          x < @ir.PC &&
          k >= @ir.SLOTS &&
          s.nodes[k - @ir.SLOTS] is Literal(mask) &&
          (v.bits(x).may & mask.lnot()) == 0UL {
          masks[item.first + j] = item.value(x)
        }
      }
    }
    if s.nodes.any(node => {
        node
        is (Bin(_, _, _)
        | Bit(_, _)
        | Select(_, _, _)
        | Auxiliary(_, _, _)
        | EvenParity(_))
      }) &&
      v.plan_words(s, true) is Some(plan) {
      out[(i, k)] = plan
    }
  })
}

///|
/// A complete private body can return from either branch. Account for
/// those normal observations in addition to explicit flag consumers.
/// An indirect target may re-enter any label with all six bits live.
/// Budget cuts, mapping faults and guard failures instead recover the
/// committed definition at the common exit. The separate ABI analysis
/// owns definitions that may survive a successful RET.
pub fn body_flags(
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  guards : Array[Array[Int32]],
  values~ : BodyValues? = None,
) -> Map[(Int32, Int32), DeferredFlags]? {
  guard blocks.length() == guards.length() &&
    guards.all(row => row.all(id => id >= 0 && id < @ir.SLOTS)) &&
    region_graph(blocks, parts, []) is Some(graph) else {
    return None
  }
  let (graph, parts) = if values is Some(body) &&
    body.reduce &&
    graph.inline_schedule(blocks, parts, widths=body.widths)
    is Some((plan, verified)) {
    body.schedule = Some(plan)
    (verified, plan.parts)
  } else {
    (graph, parts)
  }
  if values is Some(body) {
    if body.locate is Some(address) {
      body.stack = graph.stack_words(blocks, parts, address, qwords=true)
    }
    if !body.reduce || body.schedule is Some(_) {
      // A successful rewrite changes logical node IDs. Rebuild
      // width, demand and recovery facts on the verified fragments.
      body.widths.clear()
      graph.body_words(blocks, body.widths)
    }
  }
  let labels = Map([])
  for block in blocks {
    labels[block.pc] = true
  }
  let exits = FixedArray::makei(blocks.length(), i => {
    let b = blocks[i]
    let last = b.steps[b.steps.length() - 1]
    match @cfg.fixed_target(last) {
      Some(to) => !labels.contains(to) || !b.successors.contains(to)
      None =>
        !@cfg.two_targets(b) || !b.successors.all(to => labels.contains(to))
    }
  })
  let needed = graph.normal_uses(
    blocks,
    guards,
    Array::make(blocks.length(), None),
    preserve_raw=true,
    exits=Some(exits),
  )
  let plans = Map([])
  for block, body in graph.code {
    if blocks[block].successors.contains(blocks[block].pc) {
      continue
    }
    for part, item in body {
      if !item.raw_inputs &&
        !item.step.nodes.any(n => n is (CommitIf(_, _) | SkipIfZero(_))) &&
        delayed_flags(item.step, item.after, needed) is Some(plan) {
        plans[(block, part)] = plan
      }
    }
  }
  if plans.is_empty() {
    None
  } else {
    Some(plans)
  }
}

///|
/// Run only on a private Tier 2 path, after baseline analysis and
/// specialization have fixed the precise fault/commit boundaries.
pub fn optimize_region(
  blocks : Array[@cfg.Block],
  parts : Array[Array[Fragment]],
  edges : Array[@ir.LoopEdge],
  guards : Array[Array[Int32]],
  stack_slot~ : ((@ir.Step, Int32, Int32) -> Int32?)? = None,
  field_sites~ : Map[UInt64, Bool]? = None,
  fold_region~ : Bool = false,
  scan_range~ : Bool = false,
  frame_cells~ : Bool = false,
  defer_tags~ : Bool = false,
  x87~ : Map[UInt64, Int32]? = None,
) -> RegionPlan? {
  guard guards.length() == blocks.length() &&
    guards.all(row => row.all(slot => slot >= 0 && slot < @ir.SLOTS)) &&
    region_graph(blocks, parts, edges) is Some(graph) else {
    return None
  }
  let cursor = if scan_range {
    graph.counted_range(blocks, edges, guards=Some(guards))
  } else {
    None
  }
  let fold = fold_region &&
    cursor is None &&
    blocks.length() > 1 &&
    blocks.length() <= 63 &&
    graph.count <= 8192
  let before = if fold || field_sites is Some(_) {
    graph.numbers()
  } else {
    None
  }
  let (graph, parts, schedule, numbers) = if fold &&
    before is Some(values) &&
    graph.sparse(blocks, parts, values) is Some(plan) &&
    plan.verify(blocks, edges) is Some(next) {
    (
      next,
      plan.parts,
      Some(plan),
      if field_sites is Some(_) {
        next.numbers()
      } else {
        None
      },
    )
  } else {
    (graph, parts, None, before)
  }
  let branches = graph.code.map(body => selected_flag(body[body.length() - 1]))
  let used = graph.normal_uses(
    blocks,
    guards,
    branches,
    preserve_raw=schedule is Some(_),
  )
  let flags = graph.code.map(body => {
    body.map(item => delayed_flags(item.step, item.after, used))
  })
  let spans = Array::makei(edges.length(), i => {
    if stack_slot is Some(address) && guards[i].is_empty() {
      graph.stack_span(i, blocks, address, used)
    } else {
      None
    }
  })
  let stack = match stack_slot {
    Some(address) => graph.stack_words(blocks, parts, address)
    None => None
  }
  // Before the first full definition, every exit can still see the
  // untouched frame. An incoming read, guard or partial assignment on
  // any arm requires the original set in locals instead.
  let mut input_flags = false
  for slot in @ir.CF..<(@ir.OF + 1) {
    input_flags = input_flags || used[slot]
  }
  let fields = if field_sites is Some(sites) && numbers is Some(values) {
    graph.repeated_fields(values, sites, blocks, stack_slot)
  } else {
    None
  }
  let cells = if (frame_cells || defer_tags) &&
    blocks.any(b => b.steps.any(s => s.x87 is Some(_))) &&
    !guards.any(slots => {
      slots.any(id => {
        (id >= @ir.ST && id < @ir.ST + 16) || (defer_tags && id == @ir.FTW)
      })
    }) {
    graph.float_frame(blocks, parts, x87, defer_tags~)
  } else {
    None
  }
  Some({
    flags,
    branches,
    stack,
    fields,
    spans,
    schedule,
    cursor,
    input_flags,
    cells,
  })
}
