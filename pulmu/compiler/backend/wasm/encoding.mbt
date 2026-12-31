// SPDX-License-Identifier: MIT

///|
/// Every tier accepts the frame, origin, validated code epoch, entry
/// argument and budget. The result is the number of retired instructions.
fn Code::entry_type(types : Code) -> Unit {
  types.raw(b"\x60\x05\x7e\x7e\x7e\x7e\x7e\x01\x7e")
}

///|
/// The compiler's own memory is never part of the generated module.
priv struct Code {
  bytes : Array[Byte]
  used : FixedArray[Bool]
  mut sparse : FixedArray[Int32]?
  role : CallRole
  shared : Bool
  versioned : Bool
  byte_fills : Bool
  paged : Bool
  epoch_global : Bool
  mut leased : Bool
  short_access : Bool
  // Whether the current block can own stripes across instructions.
  mut batch : Bool
  stripes : StripePlan
  probe : Bool
  mut bank : Int32
  mut fields : (Int32, Int32, Int32)?
  mut stack_fields : (Map[UInt64, Int32], Int32, Int32)?
  relocate : (UInt64, Bool)?
  mut held : Bool
  // Every path through the current block already acquired the record
  // stripe. Reset at each label and whenever a publication is possible.
  mut pinned : Bool
  mut aliases : FixedArray[Int32]?
  mut constants : Array[@ir.Node]?
  mut stack : FixedArray[Int32]?
  mut typed : TypedLocals?
  mut typed_layout : Array[(Int32, Int32)]?
  mut product : (Int32, Int32)?
  mut single_page : Array[Int32]?
  locals : Array[Int32]
  mut next_local : Int32
  vector_ids : FixedArray[Int32]
  mut vector_count : Int32
  mut previous_set : Int32
  mut set_offset : Int32
  mut after_set : Int32
  mut fp : Bool
  mut float_facts : FloatFacts?
  mut cells : Cells?
  mut recipes : Array[@optimize.FlagRecovery]?
  assists : Array[Int32]
  lock_calls : Array[Int32]
  take_calls : Array[Int32]
  drop_calls : Array[Int32]
  batch_calls : Array[Int32]
  split_calls : Array[Int32]
  read_calls : Array[Int32]
  version_calls : Array[Int32]
  probe_calls : Array[Int32]
  lease_calls : Array[Int32]
  // Patch the imported move first. Only unguarded accesses may
  // redirect it through a module-local lease probe.
  move_calls : Array[(Int32, Int32, Bool)]
  mut range_reads : Int32
  mut range_scans : Int32
  mut outline : Bool
  mut arm_steps : Array[Int32]
  mut count_aborts : Bool
  mut commit_exit : Bool
}

///|
fn Code::low_index(self : Code) -> Bool {
  self.leased && self.relocate is Some((_, false))
}

///|
/// The counter numbers are fixed before the body knows its last move.
/// Use the same layout for the writer, reader and import section.
fn Code::imported_globals(self : Code) -> Int32 {
  self.epoch_global.to_int() + self.leased.to_int() + self.low_index().to_int()
}

///|
fn Code::new(
  compact~ : Bool = false,
  role~ : CallRole = Ordinary,
  shared~ : Bool = false,
  versioned~ : Bool = false,
  byte_fills~ : Bool = false,
  paged~ : Bool = false,
  epoch_global~ : Bool = false,
  leased~ : Bool = false,
  short_access~ : Bool = false,
  batch~ : Bool = false,
  stripes~ : StripePlan = Single,
  probe~ : Bool = false,
  relocate~ : (UInt64, Bool)? = None,
) -> Code {
  {
    bytes: [],
    used: FixedArray::make(@ir.SLOTS, false),
    sparse: None,
    role,
    shared,
    versioned,
    byte_fills,
    paged,
    epoch_global,
    leased,
    short_access,
    batch,
    stripes,
    probe,
    bank: 0,
    fields: None,
    stack_fields: None,
    relocate,
    held: false,
    pinned: false,
    aliases: None,
    constants: None,
    stack: None,
    typed: None,
    typed_layout: None,
    product: None,
    single_page: None,
    locals: if compact {
      [0, 1, 2, 3, 4, -1]
    } else {
      []
    },
    next_local: role.parameters(),
    vector_ids: FixedArray::make(if compact { VECTOR_TEMPS } else { 0 }, -1),
    vector_count: 0,
    previous_set: -1,
    set_offset: -1,
    after_set: -1,
    fp: false,
    float_facts: None,
    cells: None,
    recipes: None,
    assists: [],
    lock_calls: [],
    take_calls: [],
    drop_calls: [],
    batch_calls: [],
    split_calls: [],
    read_calls: [],
    version_calls: [],
    probe_calls: [],
    lease_calls: [],
    move_calls: [],
    range_reads: 0,
    range_scans: 0,
    outline: false,
    arm_steps: [],
    count_aborts: false,
    commit_exit: false,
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
  self.signed(value.reinterpret_as_int64())
}

///|
fn Code::signed(self : Code, value : Int64) -> Unit {
  let mut n = value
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
fn Code::address(self : Code, pc : UInt64) -> Unit {
  if self.relocate is Some((base, long_mode)) {
    self.get(ORIGIN)
    self.lit(pc - base)
    self.op(0x7c)
    if !long_mode {
      self.raw(b"\xa7\xad")
    }
  } else {
    self.lit(pc)
  }
}

///|
/// Assign dense local numbers on first use. The frame slot, a possible
/// second page for a checked address and each SSA temporary keep stable
/// logical IDs during emission. Unused IDs cost no Wasm stack space.
/// Helper bodies with an explicit local layout bypass this mapping.
fn Code::local_index(self : Code, id : Int32) -> Int32 {
  if self.locals.is_empty() || id < 5 {
    return id
  }
  while id >= self.locals.length() {
    self.locals.push(-1)
  }
  if self.locals[id] < 0 {
    self.locals[id] = self.next_local
    self.next_local += 1
  }
  self.locals[id]
}

///|
/// Frame slots accessed by the instruction that needs them have
/// no load in the prologue and no store in the common epilogue.
fn Code::in_frame(self : Code, slot : Int32) -> Bool {
  self.sparse is Some(slots) &&
  slots[slot] > 0 &&
  slots[slot] <= FRAME_WRITE_LIMIT &&
  !self.forwarded(slot)
}

///|
fn Code::tee(self : Code, idx : Int32) -> Unit {
  self.discard_flags(idx)
  if idx >= VALUE && idx < VALUE + @ir.SLOTS && self.in_frame(idx - VALUE) {
    self.set(idx)
    self.with_index(0x20, self.local_index(idx))
    return
  }
  self.with_index(0x22, self.local_index(idx))
}

///|
fn Code::get(self : Code, idx : Int32) -> Unit {
  if idx >= VALUE && idx < VALUE + @ir.SLOTS {
    let slot = idx - VALUE
    if self.in_frame(slot) {
      self.with_index(0x20, FRAME)
      self.mem(0x29, 3, slot * 8)
      return
    }
    self.used[slot] = true
  }
  // Only a consecutive local.set / local.get of the same slot can
  // become local.tee. A label or another use ends the opportunity.
  if self.previous_set == idx && self.after_set == self.bytes.length() {
    self.bytes[self.set_offset] = 0x22
    self.previous_set = -1
    return
  }
  self.with_index(0x20, self.local_index(idx))
}

///|
fn Code::set(self : Code, idx : Int32) -> Unit {
  self.discard_flags(idx)
  self.previous_set = idx
  self.set_offset = self.bytes.length()
  self.with_index(0x21, self.local_index(idx))
  self.after_set = self.bytes.length()
  if idx >= VALUE && idx < VALUE + @ir.SLOTS && self.in_frame(idx - VALUE) {
    // Special emitters can assign a single register without
    // commit_values. Store the result without tracking an input.
    self.with_index(0x20, FRAME)
    self.with_index(0x20, self.local_index(idx))
    self.mem(0x37, 3, (idx - VALUE) * 8)
  }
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
/// The order matches pulmu:advice. Keep global wrappers private to Wasm.
/// Only CPUs nominating a promotion call the reader.
fn route_reader(n : Int32, first : Int32) -> Code {
  let body = Code::new()
  body.op(0)
  for _ in 0..<(n + 1) {
    body.raw(b"\x02\x40")
  }
  body.raw(b"\x20\x00\x0e")
  body.uint(n)
  for i in 0..<(n + 1) {
    body.uint(i)
  }
  for i in 0..<n {
    body.op(0x0b)
    body.with_index(0x23, i + first)
    body.op(0x0f)
  }
  body.raw(b"\x0b\x42\x00\x0b")
  body
}

///|
fn Code::entry_body(
  self : Code,
  indexed : Bool,
  preface : Int32,
  source : Array[Byte],
  start : Int32,
  end : Int32,
) -> (Code, Int32) {
  let function = Code::new()
  // Vector temporaries receive ascending local numbers on first use.
  // The separate scratch vector can appear anywhere among them.
  let mut scratch = self.locals[VECTOR]
  let mut first = self.role.parameters()
  let mut groups = 0
  function.op(0)
  let mut next_typed = 0
  fn vector_at(end : Int32) -> Unit {
    // Keep each temporary in physical allocation order. Scalar
    // and vector locals can be interleaved with integer slots.
    if self.typed_layout is Some(layout) {
      while next_typed < layout.length() && layout[next_typed].0 < end {
        let (id, kind) = layout[next_typed]
        if id > first {
          function.uint(id - first)
          function.op(0x7e)
          groups += 1
        }
        function.op(1)
        function.op(kind)
        first = id + 1
        next_typed += 1
        groups += 1
      }
    }
    if end > first {
      function.uint(end - first)
      function.op(0x7e)
      groups += 1
    }
    if end >= 0 && end < self.next_local {
      function.raw(b"\x01\x7b")
      groups += 1
      first = end + 1
    }
  }
  for id = VECTOR_SOURCE
      id < (VECTOR_SOURCE + VECTOR_TEMPS).min(self.locals.length())
      id = id + 1 {
    let source = self.locals[id]
    if source < 0 {
      break
    }
    if scratch >= 0 && scratch < source {
      vector_at(scratch)
      scratch = -1
    }
    vector_at(source)
  }
  if scratch >= 0 {
    vector_at(scratch)
  }
  vector_at(self.next_local) // trailing i64 locals
  // A large graph can alternate typed and integer slots more than
  // 127 times. Do not truncate the declaration count to one byte.
  let function = if groups < 128 {
    function.bytes[0] = groups.to_byte()
    function
  } else {
    let full = Code::new()
    full.uint(groups)
    for i in 1..<function.bytes.length() {
      full.bytes.push(function.bytes[i])
    }
    full
  }
  // The background compiler can make a no-work call to the emitted
  // body before dispatch. This must precede even the first frame load.
  if self.paged && self.relocate is Some(_) && !self.private_entry() {
    function.get(BUDGET)
    function.raw(b"\x50\x04\x40\x42\x00\x0f\x0b")
  }
  // Independent whole functions have a small set of live inputs.
  // A miss falls into the original prologue before any guest effect.
  // Preserve the linked label across the prelude's use of SIZE.
  if preface > 0 {
    if indexed {
      function.get(SIZE)
      function.set(self.locals[PARAM])
    }
    for i in 0..<preface {
      function.bytes.push(source[start + i])
    }
  }
  // Frame-backed slots read their current value at the use site.
  // Propagate a slot through every exit only when it can participate in
  // this region. A dirty slot can still be read at a side exit before
  // its first write. The epilogue's local.get marks those slots too.
  let mut inputs = 0
  for slot, used in self.used {
    if used && !(self.private_entry() && self.forwarded(slot)) {
      inputs += 1
      function.get(FRAME)
      function.mem(0x29, 3, slot * 8)
      function.set(self.locals[VALUE + slot])
    }
  }
  if preface == 0 {
    if indexed {
      // Capture the label before SIZE becomes the write cache tag.
      function.get(SIZE)
      function.set(self.locals[PARAM])
    }
  }
  if start == 0 && preface == 0 && end == source.length() {
    function.bytes.append(source)
  } else {
    for i in (start + preface)..<end {
      function.bytes.push(source[i])
    }
  }
  (function, inputs)
}

///|
/// (frame, guest base, mapping in host memory, size, budget) -> retired.
/// The caller supplies the actual memory descriptor and disjoint frame
/// and guest storage inside the imported memory.
fn Code::finish(
  self : Code,
  maximum : UInt64,
  private_memory : Bool,
  layout : Int32?,
  indexed : Array[@cfg.Block]?,
  summary~ : Array[Int32]? = None,
  selection~ : (Int32, Int32, Int32, Int32)? = None,
  trip_counter~ : Bool = false,
  preface~ : Int32 = 0,
  shortcut~ : Code? = None,
  call_group~ : CallGroup? = None,
  cfg~ : Array[@cfg.Block]? = None,
  route~ : (Map[UInt64, Int32], Array[@cfg.Block], Array[@ir.LoopEdge])? = None,
  regional~ : Bool = false,
  polls~ : Bool = false,
) -> Bytes {
  let main_end = self.bytes.length()
  if call_group is Some(group) {
    group.merge_code(self)
  }
  let m = Code::new()
  m.raw(b"\x00asm\x01\x00\x00\x00")
  let imports = Code::new()
  let types = Code::new()
  let pages_fn = if self.paged { 1 } else { 0 }
  let assist_index = pages_fn + (if self.fp { 2 } else { 0 })
  let version_index = assist_index +
    (if self.assists.is_empty() { 0 } else { 1 })
  let probe_index = version_index + (!self.version_calls.is_empty()).to_int()
  // In compact baselines the ordinary path can use move helpers
  // exclusively while the separate transaction needs a read probe.
  let probe_used = !self.probe_calls.is_empty() ||
    (shortcut is Some(fast) && !fast.probe_calls.is_empty())
  let move_index = probe_index + probe_used.to_int()
  let mut imported = move_index
  let move_ids = FixedArray::make(10, -1)
  for (offset, index, _) in self.move_calls {
    if move_ids[index] < 0 {
      move_ids[index] = imported
      imported += 1
    }
    self.bytes[offset] = move_ids[index].to_byte()
  }
  let read = !self.read_calls.is_empty()
  let pair = read || !self.lock_calls.is_empty()
  let split = read || !self.split_calls.is_empty()
  // One copy of the contention loop and saturating release per baseline
  // module. Keep these helpers after the optional split and pair routines.
  let batch = !self.batch_calls.is_empty()
  let guards = batch ||
    !self.take_calls.is_empty() ||
    !self.drop_calls.is_empty()
  let count = 1 +
    pair.to_int() +
    split.to_int() +
    read.to_int() +
    batch.to_int() +
    2 * guards.to_int()
  for offset in self.batch_calls {
    self.bytes[offset] = (imported + count - 3).to_byte()
  }
  for offset in self.take_calls {
    self.bytes[offset] = (imported + count - 2).to_byte()
  }
  for offset in self.drop_calls {
    self.bytes[offset] = (imported + count - 1).to_byte()
  }
  for offset in self.read_calls {
    self.bytes[offset] = (imported + 3).to_byte()
  }
  for offset in self.split_calls {
    self.bytes[offset] = (imported + 1 + pair.to_int()).to_byte()
  }
  let three_args = pair || !self.move_calls.is_empty()
  let wide = move_ids[8] >= 0 || move_ids[9] >= 0
  let guard_type = move_index + 1 + three_args.to_int() + wide.to_int()
  let routes = match summary {
    Some(words) => words.length()
    None => 0
  }
  let reader_type = guard_type + 2 * guards.to_int()
  let wrap = self.leased && self.move_calls.any(m => m.1 < 8 && m.2)
  let probe = !self.lease_calls.is_empty()
  let low = self.low_index()
  let values = call_group is Some({ mode: 4, .. })
  let private_type = reader_type + (routes > 0).to_int()
  let signatures = match call_group {
    Some(group) => group.signatures
    None => []
  }
  let repair_type = private_type + 2 * values.to_int() + signatures.length()
  let repairs = match call_group {
    Some(group) => group.repairs.length()
    None => 0
  }
  types.op(repair_type + repairs)
  types.entry_type()
  let globals_count = self.imported_globals()
  imports.op(imported + 1 + globals_count)
  if self.paged {
    types.raw(b"\x60\x02\x7e\x7f\x01\x7e")
    imports.raw(b"\x03env\x04page\x00\x01")
  }
  if self.fp {
    types.raw(b"\x60\x06\x7f\x7e\x7e\x7e\x7e\x7e\x01\x7e\x60\x00\x01\x7e")
    imports.raw(b"\x03env\x02fp\x00")
    imports.op(pages_fn + 1)
    imports.raw(b"\x03env\x06fpMeta\x00")
    imports.op(pages_fn + 2)
  }
  if !self.assists.is_empty() {
    types.raw(b"\x60\x07\x7f\x7e\x7e\x7e\x7e\x7e\x7e\x01\x7e")
    imports.raw(b"\x03env\x06assist\x00")
    imports.op(assist_index + 1)
    for offset in self.assists {
      self.bytes[offset] = assist_index.to_byte()
    }
  }
  if !self.version_calls.is_empty() {
    types.raw(b"\x60\x00\x01\x7e")
    imports.raw(b"\x03env\x07version\x00")
    imports.op(version_index + 1)
    for offset in self.version_calls {
      self.bytes[offset] = version_index.to_byte()
    }
  }
  if probe_used {
    types.raw(b"\x60\x02\x7e\x7e\x01\x7e")
    imports.raw(b"\x03env\x05probe\x00")
    imports.op(probe_index + 1)
    for offset in self.probe_calls {
      self.bytes[offset] = probe_index.to_byte()
    }
  }
  if three_args {
    // Both a scalar move and the lock pair have three i64 arguments
    // and two results. Import only the widths used in this region.
    types.raw(b"\x60\x03\x7e\x7e\x7e\x02\x7e\x7e")
    if wide {
      types.raw(b"\x60\x03\x7e\x7e\x7b\x02\x7b\x7e")
    }
    for id = move_index; id < imported; id = id + 1 {
      for index, actual in move_ids {
        if actual == id {
          imports.raw(b"\x03env\x02m")
          imports.op(48 + index)
          imports.op(0)
          imports.op(move_index + 1 + (index >= 8).to_int())
        }
      }
    }
  }
  if pair {
    // (frame, first, last) -> (lower lock, optional higher lock)
    for offset in self.lock_calls {
      self.bytes[offset] = (imported + 1).to_byte()
    }
  }
  if guards {
    types.raw(b"\x60\x01\x7e\x01\x7e\x60\x02\x7e\x7e\x00")
  }
  if routes > 0 {
    types.raw(b"\x60\x01\x7f\x01\x7e")
  }
  if values {
    // (frame, origin, generation, GPR, budget, SP) -> (retired, SP, AX)
    types.raw(b"\x60\x06\x7e\x7e\x7e\x7e\x7e\x7e\x03\x7e\x7e\x7e")
    // A continuation consumes the two results and finishes in the frame.
    types.raw(b"\x60\x06\x7e\x7e\x7e\x7e\x7e\x7e\x01\x7e")
  }
  for sig in signatures {
    types.call_type(sig)
  }
  if call_group is Some(group) {
    for helper in group.repairs {
      // frame, local tag, and the exact capture bank of this member
      types.op(0x60)
      types.op(2 + helper.captures)
      for _ in 0..<(2 + helper.captures) {
        types.op(0x7e)
      }
      types.op(0)
    }
  }
  m.op(1)
  m.payload(types)
  if self.epoch_global {
    // Immutable i64 global 0. The importing CPU supplies its own word;
    // function indices and the shared-memory descriptor are unchanged.
    imports.raw(b"\x03env\x0cepochAddress\x03\x7e\x00")
  }
  if self.leased {
    imports.raw(b"\x03env\x09leaseTags\x03\x7f\x01")
  }
  if low {
    imports.raw(b"\x03env\x08lowPages\x03\x7e\x00")
  }
  imports.memory(maximum, private_memory~)
  m.op(2)
  m.payload(imports)
  m.op(3)
  let with_entry = count + (indexed is Some(_)).to_int()
  let helpers = []
  let start = with_entry + (routes > 0).to_int()
  if probe {
    helpers.push(leased_page(self.epoch_global.to_int(), low))
    for offset in self.lease_calls {
      self.bytes[offset] = (imported + start).to_byte()
    }
  }
  if wrap {
    let refs = FixedArray::make(8, -1)
    for (offset, index, retry) in self.move_calls {
      if index >= 8 || !retry {
        continue
      }
      if refs[index] < 0 {
        refs[index] = imported + start + helpers.length()
        let tags = self.epoch_global.to_int()
        helpers.push(
          indexed_move(
            index,
            tags,
            move_ids[index],
            low,
            self.fields is Some(_) || self.stack_fields is Some(_),
          ),
        )
      }
      self.bytes[offset] = refs[index].to_byte()
    }
  }
  let ordinary = helpers.length()
  let extra = if call_group is Some(group) {
    for helper in group.repairs {
      helper.install(group, self, main_end, imported + start + helpers.length())
      helpers.push(helper.body)
    }
    group.pieces.length() + 1
  } else {
    0
  }
  let total = start + helpers.length() + extra + (shortcut is Some(_)).to_int()
  m.op(1 + total)
  m.op(total)
  m.op(if values || !signatures.is_empty() { private_type } else { 0 })
  if pair {
    m.op(move_index + 1)
  }
  if split {
    m.op(0)
  }
  if read {
    m.op(0)
  }
  if batch {
    m.op(guard_type + 1)
  }
  if guards {
    m.op(guard_type)
    m.op(guard_type + 1)
  }
  if indexed is Some(_) {
    m.op(0)
  }
  if routes > 0 {
    m.op(reader_type)
  }
  for i, _ in helpers {
    if i >= ordinary {
      m.op(repair_type + i - ordinary)
    } else {
      m.op(if probe && i == 0 { 0 } else { move_index + 1 })
    }
  }
  for i in 0..<extra {
    if i == 0 &&
      !signatures.is_empty() &&
      call_group is Some({ chain: true, .. }) {
      m.op(private_type + signatures.length() - 1)
    } else if !signatures.is_empty() && (i & 1) == 1 {
      m.op(private_type + 1 + i / 2)
    } else {
      m.op(if values && (i & 1) == 1 { private_type + 1 } else { 0 })
    }
  }
  if shortcut is Some(_) {
    m.op(0)
  }
  let arm_count = if self.arm_steps.is_empty() {
    0
  } else {
    2 + self.arm_steps.length() + TRIP_ABORTS
  }
  let crossings = if call_group is Some(group) && group.count {
    2 * group.count_sites()
  } else {
    0
  }
  // The public receipt counts only decoded CALL and RET crossings.
  // Diagnostic word counters are separate and never enter timed code.
  let forwards = if crossings > 0 && call_group is Some(g) && g.passes_pages() {
    4
  } else if crossings > 0 && call_group is Some(g) && g.passes_words() {
    2
  } else {
    0
  }
  let private_globals = routes +
    trip_counter.to_int() +
    arm_count +
    crossings +
    forwards
  if private_globals > 0 {
    let globals = Code::new()
    globals.uint(private_globals)
    for _ in 0..<private_globals {
      globals.raw(b"\x7e\x01\x42\x00\x0b")
    }
    m.op(6)
    m.payload(globals)
  }
  let exported = 1 +
    trip_counter.to_int() +
    arm_count +
    crossings +
    forwards +
    (indexed is Some(_)).to_int() +
    (routes > 0).to_int() +
    polls.to_int()
  // An observed Tier 1 transaction counts commits after the complete
  // advice table. Its global index can cross the one-byte LEB limit.
  let counter = globals_count + routes
  m.op(7)
  m.uint(1 + 4 * exported + (trip_counter && counter >= 128).to_int())
  m.op(exported)
  m.raw(b"\x01f\x00")
  if indexed is Some(_) {
    m.op(imported + count)
    m.raw(b"\x01j\x00")
  }
  let entry_index = if shortcut is Some(_) {
    imported + total - 1
  } else {
    imported
  }
  m.op(if extra > 0 { imported + total - 1 } else { entry_index })
  // An alias of the linked entry, never a second function or ABI.
  if polls {
    m.raw(b"\x01v\x00")
    m.op(entry_index)
  }
  if routes > 0 {
    m.raw(b"\x01p\x00")
    m.op(imported + with_entry)
  }
  if trip_counter {
    m.raw(b"\x01q\x03")
    m.uint(counter)
    m.export_arms(self.arm_steps, counter)
  }
  // Direct groups have no path profile or per-trip arm counters.
  for i in 0..<crossings {
    m.op(1)
    m.op(65 + i)
    m.op(3)
    m.op(globals_count + i)
  }
  for i in 0..<forwards {
    m.op(1)
    m.op(if i < 2 { 109 + i } else { 112 + i })
    m.op(3)
    m.op(globals_count + crossings + i)
  }
  let (function, inputs) = self.entry_body(
    indexed is Some(_),
    preface,
    self.bytes,
    0,
    main_end,
  )
  let functions = Code::new()
  functions.op(total)
  functions.payload(function)
  if pair {
    functions.payload(lock_pair(self.versioned))
  }
  if split {
    functions.payload(split_access())
  }
  if read {
    functions.payload(sample_load(imported + 1, imported + 2))
  }
  if batch {
    functions.payload(drop_set())
  }
  if guards {
    let take = Code::new(short_access=true, versioned=true)
    take.raw(b"\x01\x01\x7e")
    take.spin(0, stamp=1)
    take.get(1)
    take.op(0x0b)
    functions.payload(take)
    let drop = Code::new(short_access=true, versioned=true)
    drop.op(0)
    drop.unlock(0, scratch=1, stamp=1)
    drop.op(0x0b)
    functions.payload(drop)
  }
  if indexed is Some(_) {
    // The public function f still accepts an arbitrary fourth argument.
    // Only the runtime linker calls j with an entry label. Zero asks
    // for normal PC lookup and is safe for cold or unlinked callers.
    let entry = Code::new()
    entry.raw(b"\x00\x20\x00\x20\x01\x20\x02\x42\x00\x20\x04")
    entry.with_index(0x10, entry_index)
    entry.op(0x0b)
    functions.payload(entry)
  }
  if routes > 0 {
    functions.payload(route_reader(routes, globals_count))
  }
  for helper in helpers {
    functions.payload(helper)
  }
  if call_group is Some(group) {
    // The optional speculative entry follows all pieces and the
    // ordinary wrapper. It must not change links between the pieces.
    let first = imported + start + helpers.length()
    let mut at = main_end
    for i, piece in group.pieces {
      for (owner, offset, target) in group.links {
        if owner == i {
          let index = if target < 0 { imported } else { first + target }
          self.bytes[at + offset] = index.to_byte()
        }
      }
      let end = at + piece.bytes.length()
      let (body, _) = piece.entry_body(false, 0, self.bytes, at, end)
      functions.payload(body)
      at = end
    }
    functions.payload(group.entry(self.relocate.unwrap(), imported, first))
  }
  if shortcut is Some(fast) {
    // The sole import used by the short transaction is the same
    // metadata-only probe already requested by the full path.
    for offset in fast.probe_calls {
      fast.bytes[offset] = probe_index.to_byte()
    }
    // A direct group's public entry is its wrapper, not its private
    // callee. Ordinary loop entries still fall back to the main body.
    fast.with_index(
      0x12,
      if extra > 0 {
        imported + total - 2
      } else {
        imported
      },
    )
    fast.op(0x0b)
    let (body, _) = fast.entry_body(
      false,
      0,
      fast.bytes,
      0,
      fast.bytes.length(),
    )
    functions.payload(body)
  }
  m.op(10)
  m.payload(functions)
  if layout is Some(outputs) {
    // Counts cover the common prologue and epilogue only.
    // Four bytes of layout statistics precede the optional ordered
    // labels. No register-validity mask is needed on a frame-only CPU.
    m.op(0)
    m.uint(17 + (if indexed is Some(blocks) { 4 * blocks.length() } else { 0 }))
    m.raw(b"\x0cpulmu:layout")
    m.op(inputs)
    m.op(outputs)
    m.op((self.next_local - 5) & 255)
    m.op((self.next_local - 5) >> 8)
    if indexed is Some(blocks) && self.relocate is Some((origin, _)) {
      // Labels follow final code layout, not the order of discovery.
      // A signed offset covers code both above and below a joined root.
      for b in blocks {
        let delta = (b.pc - origin).to_int()
        for i in 0..<4 {
          m.op((delta >> (i * 8)) & 255)
        }
      }
    }
  }
  if call_group is Some(group) {
    m.op(0)
    m.uint(
      if group.alternate is Some(_) {
        48
      } else if group.indirect is Some(_) {
        40
      } else {
        16
      },
    )
    m.raw(b"\x0bpulmu:calls")
    m.op(
      if group.alternate is Some(_) {
        6
      } else if group.indirect is Some(_) {
        5
      } else if group.chain {
        4
      } else if !group.aliases.is_empty() {
        3
      } else if group.prefix.is_empty() {
        1
      } else {
        2
      },
    )
    m.op(group.requested)
    m.op(group.count_sites())
    m.op(crossings)
    if group.indirect is Some(target) {
      // The guarded prediction is absent from the caller's bytes.
      // Bind this response to the displacements independently
      // of the label array returned by the worker.
      let (origin, wide) = self.relocate.unwrap()
      let mask = if wide { 0xffffffffffffffffUL } else { 0xffffffffUL }
      let labels = [target, group.members[0].pc, group.members[1].pc]
      if group.alternate is Some(other) {
        labels.push(other)
      }
      for pc in labels {
        let delta = (pc - origin) & mask
        for i in 0..<8 {
          m.op(((delta >> (8 * i)) & 255UL).to_int())
        }
      }
    }
    if group.adaptive() {
      m.op(0)
      m.uint(15 + group.choice.length())
      m.raw(b"\x0cpulmu:choice")
      m.op(1)
      m.op(group.mode)
      for fact in group.choice {
        m.op(fact)
      }
    }
    if group.expanded is Some(leaf) {
      m.op(0)
      m.uint(18)
      m.raw(b"\x0cpulmu:inline")
      m.op(1)
      m.op(leaf.after - leaf.first)
      m.op(leaf.steps)
      m.op(leaf.exits)
      m.op(leaf.confidence)
    }
    if !signatures.is_empty() {
      m.call_contract(group)
    }
  }
  if selection is Some((budget, facts, attempt, actual)) {
    // Link the decision to the emitted code. No input addresses or
    // profiling counters are embedded in a shareable Wasm module.
    m.op(0)
    m.uint(18)
    m.raw(b"\x0cpulmu:passes")
    m.op(1)
    m.op(budget)
    m.op(facts)
    m.op(attempt)
    m.op(actual)
  }
  if shortcut is Some(_) && summary is Some(_) {
    m.op(0)
    m.uint(13)
    m.raw(b"\x0cpulmu:t1fast")
  }
  if cfg is Some(selected) && self.relocate is Some((origin, _)) {
    // Distinct from a path spine. Cold arms need no request ordinal.
    // Record the single entry and the size of its checked graph.
    let steps = selected.fold(init=0, (n, b) => n + b.steps.length())
    let head = (selected[0].pc - origin).to_int()
    m.op(0)
    m.uint(16)
    m.raw(b"\x09pulmu:cfg")
    m.op(1)
    m.op(head & 255)
    m.op(head >> 8)
    m.op(selected.length())
    m.op(steps & 255)
    m.op(steps >> 8)
  }
  if route is Some((roots, selected, edges)) {
    // Charge only emitted transitions. Use request ordinals, including
    // for a rotated entry and for windows below the relocation origin.
    // No guest addresses or path metadata enter the executable body.
    m.op(0)
    m.uint(13 + selected.length() * 5)
    m.raw(b"\x0apulmu:path")
    m.op(1)
    let closed = !(edges.last() is Some({ transfer: Exit, .. }))
    m.op(edges.length() | (closed.to_int() << 7))
    let live = Map([])
    for block in selected {
      live[block.pc] = true
    }
    for i, block in selected {
      let mut checks = 0
      for step in block.steps {
        for node in step.nodes {
          if node is Check(_, _, _, _) {
            checks += 1
          }
        }
      }
      let n = block.steps.length()
      m.op(roots[block.pc])
      m.op(n & 255)
      m.op((n >> 8) | (checks.min(127) << 1))
      // A checked component has no privileged direction. In a
      // straight prefix the last edge returns to the dispatcher.
      m.op(
        if i < edges.length() && !(edges[i].transfer is Exit) {
          roots[edges[i].expected]
        } else {
          255
        },
      )
      // The other arm of a primary guard can newly become a local
      // successor. Report its polarity for the baseline branch vote.
      m.op(
        if i < edges.length() &&
          edges[i].transfer is Conditional &&
          block.successors.all(dst => live.contains(dst)) {
          if edges[i].expected == block.steps[n - 1].next {
            1
          } else {
            2
          }
        } else {
          0
        },
      )
    }
  }
  if summary is Some(words) && !words.is_empty() {
    // A separate, optional section leaves the frame ABI unchanged.
    // Read only on promotion. Consumers never trust a word for safety.
    m.op(0)
    m.uint(14 + words.length() * 4)
    m.raw(b"\x0cpulmu:advice")
    // Version 2 identifies private roots by request order. A page
    // registry accepting only page offsets cannot import those rows.
    m.op(if regional { 2 } else { 1 })
    for word in words {
      for i in 0..<4 {
        m.op((word >> (i * 8)) & 255)
      }
    }
  }
  Bytes::from_array(m.bytes[:])
}

///|
fn Code::memory(
  self : Code,
  maximum : UInt64,
  private_memory~ : Bool = false,
  adapter~ : Bool = false,
) -> Unit {
  self.raw(if adapter { b"\x07adapter" } else { b"\x03env" })
  self.raw(b"\x06memory\x02")
  self.op(if private_memory { 5 } else { 7 })
  self.op(0)
  let mut pages = maximum
  while pages >= 128UL {
    self.op(pages.to_int() | 128)
    pages = pages >> 7
  }
  self.op(pages.to_int())
}
