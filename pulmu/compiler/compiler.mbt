// SPDX-License-Identifier: MIT

///|
#export_name("tierSchema")
pub fn tier_schema() -> Int32 {
  2
}

///|
priv struct Translation {
  entries : Array[UInt64]
  installed : Map[UInt64, Bool]
  starts : Array[UInt64]
  mut observed : Map[UInt64, Ref[Int32]]?
  mut weights : Map[UInt64, @ir.BlockWeight]?
  mut x87 : Map[UInt64, Int32]?
  mut advice : Map[UInt64, Int32]?
  mut neighbor : ((UInt64) -> @ir.Image?)?
  mut leaf : ((UInt64) -> @ir.Image?)?
  mut continuation : UInt64?
  mut bytes : Bytes
}

///|
let product : Translation = {
  entries: [],
  installed: Map([]),
  starts: [],
  observed: None,
  weights: None,
  x87: None,
  advice: None,
  neighbor: None,
  leaf: None,
  continuation: None,
  bytes: b"",
}

///|
/// Only private JIT regions can embed the calling process's epoch offset.
let process_epoch : Ref[UInt64] = Ref(0UL)

///|
/// Optional, one-shot observer for a background compile. The compiler
/// itself stays import-free on all targets. See Compiler.measureNext.
let observe_compile : Ref[((Int32, Int32) -> Unit)?] = Ref(None)

///|
/// One background job can reconstruct a hot region from several fetch
/// windows. All addresses in this map use the worker's synthetic origin.
let region_pages : Map[UInt64, @ir.Image] = Map([])

///|
let region_atomic : Ref[Bool] = Ref(false)

///|
/// Execution frequencies influence a single compilation. Do not put
/// them on an image that a later worker job could retrieve by content.
#export_name("applyWeight")
pub fn apply_weight(word : UInt64) -> Unit {
  guard @ir.BlockWeight::unpack(word) is Some(weight) else { return }
  remember_weight(session.image.base + (word & 4095UL), weight)
}

///|
fn remember_weight(pc : UInt64, weight : @ir.BlockWeight) -> Unit {
  if product.weights is None {
    product.weights = Some(Map([]))
  }
  product.weights.unwrap()[pc] = weight
}

///|
/// Zero requests a short plan summary from a baseline. Nonzero words
/// belong only to the following promotion, even on a worker cache hit.
#export_name("applyAdvice")
pub fn apply_advice(word : Int32) -> Unit {
  remember_advice(session.image.base + (word & 4095).to_uint64(), word)
}

///|
fn remember_advice(pc : UInt64, word : Int32) -> Unit {
  if product.advice is None {
    product.advice = Some(Map([]))
  }
  if word != 0 {
    product.advice.unwrap()[pc] = word
  }
}

///|
/// Private regions can contain identical offsets on different pages.
/// Version 2 encodes the ordinal of an existing root. Resolve that
/// ordinal only against the list for this compilation, before discovery
/// reorders the blocks. No profile can add an entry or an edge.
#export_name("applyRegionProfile")
pub fn apply_region_profile(word : Int32, row : UInt64) -> Unit {
  let index = word & 4095
  let size = (word >> 12) & 255
  guard word > 0 &&
    size > 0 &&
    ((word >> 24) & 15) <= 8 &&
    index < product.entries.length() else {
    return
  }
  let pc = product.entries[index]
  guard region_pages.contains(pc & 0xfffffffffffff000UL) else { return }
  remember_advice(pc, (word & -4096) | (pc.to_int() & 4095))
  guard (row & 4095UL).to_int() == index &&
    @ir.BlockWeight::unpack(row) is Some(w) &&
    w.size == size &&
    !w.slow &&
    (w.samples == 0 || w.samples == w.visits) else {
    return
  }
  remember_weight(pc, w)
}

///|
#export_name("regionPage")
pub fn region_page(atomic_epoch : Bool) -> Unit {
  region_pages[session.image.base] = session.image
  region_atomic.val = atomic_epoch
}

///|
#export_name("regionJump")
pub fn region_jump(from : UInt64, to : UInt64) -> Unit {
  if region_pages.get(from & 0xfffffffffffff000UL) is Some(source) {
    source.observe_indirect(from, to)
  }
}

///|
#export_name("clearRegion")
pub fn clear_region() -> Unit {
  region_pages.clear()
  region_atomic.val = false
}

///|
#export_name("probe")
pub fn probe(pc : UInt64) -> Int32 {
  if !session.image.contains(pc) {
    return 1
  }
  ignore(
    session.image.step(pc) catch {
      Truncated => return 2
      TooLong => return 3
      Unsupported => return 4
      Invalid => return 5
    },
  )
  0
}

///|
#export_name("entry")
pub fn entry(pc : UInt64) -> Unit {
  product.entries.push(pc)
}

///|
#export_name("installed")
pub fn installed(pc : UInt64) -> Unit {
  product.installed[pc] = true
}

///|
#export_name("blockCount")
pub fn block_count() -> Int32 {
  product.starts.length()
}

///|
#export_name("blockPc")
pub fn block_pc(index : Int32) -> UInt64 {
  product.starts[index]
}

///|
/// The PE build walks direct edges across page boundaries to a fixed
/// point. Runtime compilers only need to discover their local graph.
/// Use the same decoder in both cases, including alternate entry streams.
let exits : Array[UInt64] = []

///|
#export_name("discover")
pub fn discover() -> Int32 {
  let blocks = @cfg.discover(
    session.image,
    product.entries,
    paged=true,
    installed=product.installed,
  )
  product.installed.clear()
  product.entries.clear()
  product.starts.clear()
  exits.clear()
  for block in blocks {
    product.starts.push(block.pc)
    for target in block.successors {
      if !@bounds.contains(session.image.base, 4096UL, target, 1UL) {
        exits.push(target)
      }
    }
  }
  exits.length()
}

///|
/// For a rejected private request return just the first unresolved
/// transfer. These are labels to look up in the current Tier 1 map,
/// never authorization to run code or a request to fetch guest bytes.
#export_name("missingLabelCount")
pub fn missing_label_count() -> Int32 {
  exits.length()
}

///|
let waiting_for_labels : Ref[Bool] = Ref(false)

///|
let spine_stop : Ref[@trace.SpineStop] = Ref(Unspecified)

///|
/// Only consulted by traced, rejected private path requests. Keep the
/// numeric ABI in step with Compiler.pathRefusal in runtime/js/compiler.mjs.
#export_name("pathRefusal")
pub fn path_refusal() -> Int32 {
  match spine_stop.val {
    Unspecified => 0
    BadHead => 1
    NoLabel => 2
    InteriorCycle => 3
    LowWeight => 4
    NoBlock => 5
    SplitPrefix => 6
    ColdCall => 7
    NoVotes => 8
    WeakBranch => 9
    WeakPath => 10
    SideEntry => 11
    AmbiguousReturn => 12
    UnknownExit => 13
    EarlyCycle => 14
    SpineLimit => 15
    HotTail => 16
  }
}

///|
/// A pending cold arm must keep the current entry live. Failure
/// to follow an optional hot successor is only an advisory hint.
#export_name("waitingForLabels")
pub fn waits_for_labels() -> Bool {
  waiting_for_labels.val
}

///|
#export_name("successor")
pub fn successor(index : Int32) -> UInt64 {
  exits[index]
}

///|
let worker_cache : Ref[@baseline.WorkerCache?] = Ref(None)

///|
#export_name("compile")
pub fn compile(
  follow : Bool,
  maximum : UInt64,
  tier : Int32,
  sharing : Int32,
  paged : Bool,
  relocate : Bool,
  deopt : Bool,
  private_memory : Bool,
  bind_templates : Bool,
  plan_region : Bool,
  split_repair : Bool,
  path_kind : Int32,
  experiments : Int32,
) -> Int32 {
  spine_stop.val = Unspecified
  template_cache.variants.clear()
  let measure = observe_compile.val
  observe_compile.val = None
  let weights = product.weights
  product.weights = None
  let x87 = product.x87
  product.x87 = None
  let advice = product.advice
  product.advice = None
  if measure is Some(mark) {
    mark(0, 0)
  }
  let regional = !region_pages.is_empty()
  let private_cfg = tier == 2 &&
    regional &&
    paged &&
    relocate &&
    deopt &&
    sharing == 2 &&
    region_atomic.val &&
    region_pages.length() <= 8 &&
    !product.entries.is_empty() &&
    product.entries[0] - session.image.base < 4096UL &&
    product.entries.length() <= 128 &&
    product.installed.is_empty() &&
    path_kind == 0 &&
    experiments == 0 &&
    advice is None &&
    weights is None
  let mut region_order = None
  if regional {
    // Tier 2 may discover cold arms on the subscribed pages. Other
    // requests can only follow a cross-page branch into a named label.
    // An instruction may end in a fetch suffix but never start in it.
    let roots = Map([])
    for index, pc in product.entries {
      roots[pc] = index
    }
    // A private Tier 3 job also needs the request order to report
    // which of the nominated labels actually survived selection.
    if ((tier == 1 && advice is Some(_)) || (tier == 3 && (path_kind & 3) != 0)) &&
      product.entries.length() <= 128 &&
      roots.length() == product.entries.length() {
      region_order = Some(roots)
    }
    product.observed = Some(Map([]))
    product.neighbor = Some(fn(pc) {
      if private_cfg || roots.contains(pc) {
        region_pages.get(pc & 0xfffffffffffff000UL)
      } else {
        None
      }
    })
  }
  let outline = product.observed is Some(_)
  let worker = if session.input_slot >= 0 && !regional && outline && deopt {
    if worker_cache.val is None {
      worker_cache.val = Some(@baseline.WorkerCache::new())
    }
    worker_cache.val
  } else {
    None
  }
  let mut restored = 0
  let restore = if worker is Some(memo) {
    Some(fn(image, pc) { if memo.restore(image, pc) { restored += 1 } })
  } else {
    None
  }
  fn discover(entries : Array[UInt64]) -> Array[@cfg.Block] {
    @cfg.discover(
      session.image,
      entries,
      follow~,
      paged~,
      observed=product.observed,
      restore~,
      close_function=private_cfg,
      neighbor=product.neighbor,
      continuation=product.continuation,
      installed=product.installed,
    )
  }
  let series = if paged &&
    deopt &&
    !regional &&
    tier == 1 &&
    outline &&
    product.installed.is_empty() {
    @optimize.series(product.entries, session.image, discover)
  } else {
    None
  }
  let bind = bind_templates &&
    series is None &&
    tier == 1 &&
    paged &&
    deopt &&
    outline &&
    relocate &&
    session.image.long_mode &&
    session.image.many_returns()
  // A rejected path must leave the original bodies installed. Never
  // compile a generic region under a single-entry request.
  let requested = (path_kind & 3) != 0
  let private_path = requested &&
    regional &&
    tier == 3 &&
    paged &&
    relocate &&
    deopt &&
    sharing == 2
  // A private entry has one public PC, independent of the number of
  // internal branches. Do not invent a hot caller or a return target.
  let independent = !requested &&
    regional &&
    tier == 3 &&
    paged &&
    relocate &&
    deopt &&
    sharing == 2 &&
    !session.image.long_mode &&
    region_atomic.val &&
    region_pages.length() == 1 &&
    product.entries.length() == 1 &&
    ((experiments >> 1) & 7) == 5
  // Direct-call groups are separate from a weighted path. One
  // immutable callee graph serves every admitted call and public
  // entry. An indirect CALL requires its own guarded request.
  let prefixed = (experiments & 256) != 0
  // Bits 8..10 already encode prefix and alias count. Leave the
  // original policy encodings intact when extending the experiment.
  let transfer = ((experiments >> 5) & 7) | ((experiments >> 8) & 0xf8)
  let roots = 1 + ((experiments >> 9) & 3)
  let chain = (experiments & 65536) != 0
  let indirect = (experiments & 131072) != 0
  let pair = (experiments & 262144) != 0
  let alternate = if pair &&
    indirect &&
    transfer == 3 &&
    product.entries is [target, caller, other] &&
    other - session.image.base < 4096UL &&
    other != target &&
    caller - session.image.base >= 4096UL {
    Some(other)
  } else {
    None
  }
  let mut prefix = []
  let mut aliases = []
  let members = if transfer >= 1 &&
    transfer <= 22 &&
    !requested &&
    regional &&
    tier == 3 &&
    paged &&
    relocate &&
    deopt &&
    sharing == 2 &&
    region_atomic.val &&
    (experiments & 15) == 0 &&
    product.entries.length() > 1 &&
    region_pages.length() <= 8 {
    if (pair && alternate is None) ||
      (
        indirect &&
        (chain || prefixed || !(transfer is (1 | 2 | 3 | 4 | 5 | 14)))
      ) ||
      (chain && (prefixed || !(transfer is (1 | 3 | 5)))) {
      None
    } else if prefixed {
      match @trace.call_prefix(product.entries, region_pages, roots~) {
        Some((sites, before)) => {
          prefix = before
          if roots > 1 {
            aliases = Array::makei(roots, i => product.entries[1 + i])
          }
          Some(sites)
        }
        None => None
      }
    } else if roots > 1 {
      None
    } else if pair {
      @trace.call_members(
        [product.entries[0], product.entries[1]],
        region_pages,
        indirect=true,
      )
    } else {
      @trace.call_members(product.entries, region_pages, chain~, indirect~)
    }
  } else {
    None
  }
  // The input entries are released before the Wasm module is built.
  let prediction = if indirect && members is Some(_) {
    Some(product.entries[0])
  } else {
    None
  }
  if requested {
    exits.clear()
    waiting_for_labels.val = false
  }
  let layout : @trace.CallLoop = if private_path &&
    (path_kind & 1) != 0 &&
    !session.image.long_mode {
    @trace.call_loop(product.entries, region_pages, missing=exits)
  } else {
    Unmatched
  }
  let route = match layout {
    Ready(path) => Some(path)
    // A pending join is still growing the same candidate. Replacing
    // either endpoint would remove the evidence for the larger loop.
    Pending => {
      waiting_for_labels.val = true
      None
    }
    Unmatched if private_path && (path_kind & 2) != 0 && weights is Some(rows) =>
      @trace.hot_path(
        product.entries,
        region_pages,
        rows,
        pair_count=(path_kind >> 3) & 127,
        extend_exit=(path_kind & 8192) != 0,
        float_arms=(path_kind & 32768) != 0,
        missing=exits,
        stop=spine_stop,
      )
    Unmatched => None
  }
  if route is Some(_) {
    spine_stop.val = Unspecified
  }
  let blocks = match series {
    _ if private_cfg =>
      @graph.select(discover(product.entries), product.entries[0])
    _ if tier == 2 => []
    _ if (transfer != 0 || chain || indirect || pair) && members is None => []
    _ if independent || members is Some(_) =>
      // A broad leaf can have many tiny conditional arms. Sharing it
      // across callers does not raise the instruction or page limits.
      match
        @trace.function_blocks(
          session.image,
          product.entries[0],
          max_blocks=if members is Some(_) { 32 } else { 20 },
          exit_calls=indirect,
        ) {
        Some(body) =>
          match alternate {
            Some(pc) =>
              @trace.companion_blocks(session.image, body, pc).unwrap_or([])
            None => body
          }
        None => []
      }
    _ if requested =>
      match route {
        Some(path) => path.blocks
        None => []
      }
    Some(plan) => plan.blocks
    // On the first repeat of a wide set of callees, an untaken arm
    // has no history yet. Include static targets so a subsequent
    // call need not warm another fragment of the same function.
    None if bind &&
      product.observed is Some(counts) &&
      product.entries.length() > 0 &&
      counts.get(product.entries[0]) is Some({ val: 1, }) => {
      template_cache.reuse(session.image, sharing, maximum)
      @cfg.discover(
        session.image,
        product.entries,
        follow~,
        paged~,
        installed=product.installed,
      )
    }
    None => discover(product.entries)
  }
  let blocks = if members is Some(_) &&
    blocks.any(b => b.steps.any(s => @cfg.call(s))) {
    // Every group ends in a leaf. Unproved deeper calls and
    // recursion remain ordinary dispatch boundaries.
    []
  } else {
    blocks
  }
  let reused = !template_cache.variants.is_empty()
  if measure is Some(mark) {
    mark(1, blocks.length())
    mark(47, restored)
    if route is Some(path) {
      // Report the actual path before lowering. A recording can also
      // contain calls and floating operations outside the selected code.
      let mut calls = 0
      let mut floating = 0
      for b in blocks {
        for step in b.steps {
          if @cfg.call(step) {
            calls += 1
          }
          if step.x87 is Some(_) {
            floating += 1
          }
        }
      }
      mark(98, calls)
      mark(99, floating)
      mark(
        100,
        if path.edges.last() is Some({ transfer: Exit, .. }) {
          0
        } else {
          1
        },
      )
    }
  }
  if regional && tier == 3 {
    // Specialize along the hot entry. Any direct entry into an interior
    // block still goes through the dispatcher's independent guards.
    for i = 1; i < blocks.length(); i = i + 1 {
      blocks[i] = { ..blocks[i], root: false, }
    }
  }
  let templates = if bind && (blocks.length() >= 32 || reused) {
    @templates.templates(
      blocks.filter(b => b.pc - session.image.base < 4096UL),
      session.image,
      force=reused,
    )
  } else {
    None
  }
  if series is None &&
    templates is None &&
    tier <= 3 &&
    product.leaf is Some(resolve) {
    @cfg.include_leaves(blocks, resolve)
  }
  product.observed = None
  product.neighbor = None
  product.leaf = None
  product.continuation = None
  product.starts.clear()
  if series is Some(_) {
    for pc in product.entries {
      product.starts.push(pc)
    }
    session.image.clear_steps()
  }
  product.entries.clear()
  product.installed.clear()
  let slot = session.input_slot
  session.input_slot = -1
  let keep = slot >= 0 && session.image.cached() <= 256
  if slot >= 0 {
    inputs[slot] = if keep { Some(session.image) } else { None }
  }
  for block in blocks {
    if templates is Some(_) && block.pc - session.image.base >= 4096UL {
      continue
    }
    if (series is None || block.pc - session.image.base >= 4096UL) &&
      (
        (!requested && !independent && !private_cfg && members is None) ||
        (block.root && alternate != Some(block.pc))
      ) {
      product.starts.push(block.pc)
    }
    if paged && !keep && block.pc - session.image.base < 4096UL {
      // Wasm holds the executable form. An overlapping entry can
      // always lift again from the immutable page if it needs the IR.
      for step in block.steps {
        session.image.discard(step.pc)
      }
    }
  }
  if members is Some(sites) && !blocks.is_empty() {
    for i, site in sites {
      product.starts.push(
        if i == 0 && !prefix.is_empty() {
          prefix[0].pc
        } else {
          site.pc
        },
      )
    }
    // Keep the original [target, primary, continuation] positions.
    for i = 1; i < aliases.length(); i = i + 1 {
      product.starts.push(aliases[i])
    }
  }
  if measure is Some(mark) {
    mark(2, 0)
  }
  if templates is Some(groups) {
    product.bytes = b""
    return template_cache.emit(groups, session.image, sharing, maximum)
  }
  // Discovery needed live observations or a private template probe. The
  // block boundaries and checked inputs suffice for worker code generation.
  // A zero size with nonempty starts represents an accepted region plan.
  if plan_region &&
    tier == 1 &&
    paged &&
    deopt &&
    outline &&
    series is None &&
    !regional &&
    blocks.length() <= 128 {
    let pages = []
    for block in blocks {
      let page = block.pc & 0xfffffffffffff000UL
      if page != session.image.base && !pages.contains(page) {
        pages.push(page)
      }
    }
    if !blocks.is_empty() && pages.length() < 8 {
      product.bytes = b""
      return 0
    }
  }
  let cache = if keep && series is None { worker } else { None }
  // Non-cycle modes never use bits 29..31. With both state and
  // page clear, reserve the nonzero high codes for more cycle passes.
  let high = (path_kind >> 29) & 7
  let extended = private_path && ((path_kind >> 26) & 7) == 0 && high != 0
  let call_state = if extended {
    2
  } else if private_path {
    (path_kind >> 27) & 3
  } else {
    0
  }
  let cycle_limit = if extended {
    16 + high
  } else {
    1 +
    high +
    (if call_state == 2 && (path_kind & 67108864) != 0 { 8 } else { 0 })
  }
  product.bytes = if blocks.is_empty() {
    b""
  } else {
    @wasm.emit(
      blocks,
      maximum,
      weights=if layout is Ready(_) || transfer >= 19 { None } else { weights },
      advice=if layout is Ready(_) { None } else { advice },
      x87~,
      region_order~,
      record_returns=tier == 1 && (path_kind & 4) != 0,
      // No privileged direction. All arms participate in region SSA,
      // retaining normal fuel, checked transfers and precise exits.
      private_cfg~,
      loop_edges=if private_cfg {
        Some([])
      } else {
        route.map(path => path.edges)
      },
      fold_region=private_cfg || (private_path && (path_kind & 1024) != 0),
      prune_stores=private_cfg || (private_path && (path_kind & 2048) != 0),
      array_walks=(path_kind & 4096) != 0,
      byte_fills=(experiments & 1) != 0,
      count_passes=members is None && (experiments & 16) != 0,
      call_group=members.map(sites => {
        @wasm.CallGroup::new(
          transfer,
          sites,
          expanded=if transfer >= 19 {
            @trace.inline_leaf(blocks, sites, prefix, weights)
          } else {
            None
          },
          count=(experiments & 16) != 0,
          indirect=prediction,
          alternate~,
          chain~,
          prefix~,
          aliases~,
        )
      }),
      pass_budget=if members is Some(_) && !session.image.long_mode {
        5
      } else if tier == 3 &&
        regional &&
        paged &&
        relocate &&
        deopt &&
        sharing == 2 &&
        (requested || independent || session.image.long_mode) {
        (experiments >> 1) & 7
      } else {
        0
      },
      loop_bodies=if tier == 3 { (path_kind >> 17) & 127 } else { 0 },
      // Older cycle passes require a verified primary chain.
      // Region mode can reconstruct its own from a closed weighted CFG.
      float_functions=if tier == 3 &&
        (
          call_state != 2 ||
          layout is Ready(_) ||
          (cycle_limit >= 16 && route is Some(_))
        ) {
        (path_kind >> 24) & 3
      } else {
        0
      },
      call_state~,
      cycle_limit~,
      path_pages=if private_path && requested {
        Some(region_pages)
      } else {
        None
      },
      function_pages=if private_path &&
        (path_kind & 67108864) != 0 &&
        ((path_kind >> 27) & 3) != 2 {
        Some(region_pages)
      } else {
        None
      },
      frame_cells=private_path && (path_kind & 16384) != 0,
      defer_tags=private_path && (path_kind & 65536) != 0,
      cache~,
      optimize=tier >= 2,
      measure~,
      epoch_address=process_epoch.val,
      epoch_global=regional && region_atomic.val,
      outline~,
      series~,
      deopt=paged && deopt,
      split_repair=paged && !deopt && tier == 1 && split_repair,
      // JIT entry labels are private to one layout. Offline batches
      // must end at the original code section.
      entry_layout=tier < 4,
      private_memory=private_memory && !paged && sharing == 0,
      image=Some(session.image),
      shared=sharing != 0,
      versioned=paged && sharing == 2,
      paged~,
      relocate=if paged && relocate {
        Some((session.image.base, session.image.long_mode))
      } else {
        None
      },
    )
  }
  product.bytes.length()
}

///|
#export_name("output")
pub fn output(index : Int32) -> Byte {
  product.bytes[index]
}

///|
#export_name("outputWord")
pub fn output_word(index : Int32) -> UInt32 {
  let bytes = product.bytes
  guard index >= 0 && index <= bytes.length() - 4 else {
    abort("short compiler output")
  }
  bytes.unsafe_read_uint32_le(index)
}
