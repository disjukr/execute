// SPDX-License-Identifier: MIT

///|
/// A callee has one ordinary entry. Each pair of extra functions
/// implements a calling block and its decoded continuation. All use
/// the same relocation origin, memory and epoch. Direct edges only
/// connect the caller to its callee and to its own continuation.
/// A two-level chain shares the first pair with all outer senders.
pub struct CallGroup {
  priv requested : Int32
  priv mut mode : Int32
  priv choice : Array[Int32]
  priv count : Bool
  priv chain : Bool
  priv indirect : UInt64?
  priv alternate : UInt64?
  priv members : Array[@cfg.Block]
  priv prefix : Array[@cfg.Block]
  priv expanded : @trace.InlineLeaf?
  priv aliases : Array[UInt64]
  priv mut sender : Int32
  priv mut committed : Int32
  priv pieces : Array[Code]
  priv repairs : Array[FlagHelper]
  priv links : Array[(Int32, Int32, Int32)]
  priv mut current : Int32
  priv mut argument : Int32
  priv mut slice : Int32
  priv mut extra_guards : Map[UInt64, Int32]?
  priv mut late_epoch : Bool
  priv signatures : Array[CallSignature]
}

///|
pub fn CallGroup::new(
  mode : Int32,
  members : Array[@cfg.Block],
  count~ : Bool = false,
  chain~ : Bool = false,
  indirect~ : UInt64? = None,
  alternate~ : UInt64? = None,
  prefix~ : Array[@cfg.Block] = [],
  expanded~ : @trace.InlineLeaf? = None,
  aliases~ : Array[UInt64] = [],
) -> CallGroup {
  {
    requested: mode,
    // Frame transfer and live GPR transfer use the same return proof.
    // The former uses empty data signatures plus the completion word.
    mode: if chain && mode == 3 {
      5
    } else {
      mode
    },
    chain,
    indirect,
    alternate,
    choice: [],
    count,
    members,
    prefix,
    expanded,
    aliases,
    sender: -1,
    committed: -1,
    pieces: [],
    repairs: [],
    links: [],
    current: -1,
    argument: -1,
    slice: 0,
    extra_guards: None,
    late_epoch: false,
    signatures: [],
  }
}

///|
fn CallGroup::expanding(group : CallGroup) -> Bool {
  group.current == 0 && group.expanded is Some(_)
}

///|
fn CallGroup::adaptive(group : CallGroup) -> Bool {
  group.requested >= 14
}

///|
fn CallGroup::count_sites(group : CallGroup) -> Int32 {
  if group.aliases.is_empty() {
    group.members.length() / 2
  } else {
    group.aliases.length()
  }
}

///|
/// Counted callers retain their entry PC locally. Internal jumps and
/// nested calls cannot overwrite the identity of this invocation.
fn CallGroup::capture_sender(group : CallGroup, c : Code) -> Unit {
  if group.count && group.current == 0 && !group.aliases.is_empty() {
    group.sender = c.next_local
    c.next_local += 1
    c.get(FRAME)
    c.mem(0x29, 3, @ir.PC * 8)
    c.with_index(0x21, group.sender)
  }
}

///|
/// Another block can reach the same PC through a jump, RET or a
/// different CALL. Only the decoded site can arm this direct edge.
/// The marker is local to the current invocation and initially zero.
fn CallGroup::mark_call(
  group : CallGroup,
  c : Code,
  pc : UInt64,
  last : @ir.Step,
) -> Unit {
  guard group.mode >= 2 &&
    group.current == 0 &&
    !group.expanding() &&
    !group.prefix.is_empty() &&
    pc == group.members[0].pc &&
    @cfg.call(last) &&
    last.next == group.members[1].pc else {
    return
  }
  group.committed = c.next_local
  c.next_local += 1
  c.lit(1UL)
  c.with_index(0x21, group.committed)
}

///|
/// Transfer only after a normal boundary. All memory effects, including
/// the guest return word, have committed. On any other exit the caller
/// returns the exact total and leaves the live PC and fault untouched.
fn Code::group_edge(
  c : Code,
  group : CallGroup,
  target : UInt64,
  destination : Int32,
  results : Int32,
) -> Int32 {
  c.raw(b"\x02\x40")
  if destination < 0 && !group.prefix.is_empty() {
    if group.committed < 0 {
      c.raw(b"\x0c\x00")
    } else {
      c.with_index(0x20, group.committed)
      c.raw(b"\x50\x0d\x00")
    }
  }
  if destination >= 0 && group.chain && group.current >= 2 {
    let sig = group.callee()
    // A rewritten inner RET may coincidentally point directly at
    // the outer continuation. Only a complete middle RET can arm it.
    c.with_index(0x20, results + sig.results.length())
    c.lit(sig.relay.unwrap().count.to_uint64())
    c.raw(b"\x52\x0d\x00")
  }
  let fused = group.mode >= 12
  // In a fixed chain, reaching STOP 1 implies a positive remainder.
  // The edge at exact exhaustion already returned with STOP 0.
  if group.slice == 0 {
    c.get(FUEL)
    c.op(0x50)
    if !fused {
      c.raw(b"\x0d\x00")
    }
  }
  let split = group.mode >= 13
  if split {
    if destination < 0 {
      c.get(STOP)
    } else {
      c.with_index(0x20, results + group.signature(-1).results.length())
    }
  } else {
    c.get(FRAME)
    c.mem(0x29, 3, @ir.SLOTS * 8)
  }
  c.lit(1UL)
  c.op(0x52)
  if !fused {
    c.raw(b"\x0d\x00")
  } else if group.slice == 0 {
    c.op(0x72)
  }
  if split {
    if destination < 0 {
      c.value(@ir.PC)
    } else {
      c.with_index(0x20, results + group.signature(-1).result_offset(@ir.PC))
    }
  } else {
    c.get(FRAME)
    c.mem(0x29, 3, @ir.PC * 8)
  }
  c.address(target)
  c.op(0x52)
  if destination < 0 && group.alternate is Some(second) {
    // Both targets use the ordinary frame. Consult the committed PC
    // again, never the pointer slot the CALL may have overwritten.
    c.get(FRAME)
    c.mem(0x29, 3, @ir.PC * 8)
    c.address(second)
    c.raw(b"\x52\x71")
  }
  if fused {
    c.op(0x72)
  }
  c.raw(b"\x0d\x00\x23\x00\xfe\x11\x03\x00")
  c.get(EPOCH)
  if destination < 0 && group.late_epoch {
    c.raw(b"\x52\x04\x40")
    if split {
      c.lit(9UL)
      c.set(STOP)
    } else {
      c.get(FRAME)
      c.lit(9UL)
      c.mem(0x37, 3, @ir.SLOTS * 8)
    }
    c.raw(b"\x0c\x01\x0b")
  } else {
    c.raw(b"\x52\x0d\x00")
  }
  c.count_crossing(group, destination >= 0)
  if !split {
    c.get(FRAME)
    c.lit(0UL)
    c.mem(0x37, 3, @ir.SLOTS * 8)
  }
  c.get(FUEL)
  c.get(FRAME)
  c.get(ORIGIN)
  c.get(EPOCH)
  if group.mode >= 5 {
    c.transfer_arguments(group, destination, results)
  } else if group.mode == 4 {
    let value = if destination < 0 { group.argument } else { 0 }
    if value >= 0 {
      c.get(VALUE + value)
    } else {
      c.lit(0UL)
    }
    c.get(FUEL)
    c.get(VALUE + @ir.SP)
  } else {
    c.lit(0UL)
    c.get(FUEL)
  }
  c.op(0x10)
  let part = if destination < 0 { group.callee_index() } else { destination }
  group.links.push((group.current, c.bytes.length(), part))
  c.op(0)
  if group.mode == 4 && destination < 0 {
    c.set(VALUE)
    c.set(VALUE + @ir.SP)
  }
  if group.mode >= 6 && destination >= 0 {
    c.check_overwrite(group, destination, results)
  }
  if group.chain && group.current == 0 && destination == 1 {
    c.relay_collect(group)
  }
  let collected = if group.mode >= 5 && destination < 0 {
    c.collect_results(group.callee())
  } else {
    -1
  }
  c.op(0x7d)
  c.set(FUEL)
  collected
}

///|
fn Code::increment_crossing(c : Code, slot : Int32) -> Unit {
  let index = c.imported_globals() + slot
  c.with_index(0x23, index)
  c.lit(1UL)
  c.op(0x7c)
  c.with_index(0x24, index)
}

///|
fn Code::count_crossing(c : Code, group : CallGroup, back : Bool) -> Unit {
  if group.count {
    // One pair of counters per caller. A validated crossing is a
    // dispatch avoided, even if the next entry exhausts its budget.
    if group.aliases.is_empty() {
      c.increment_crossing(group.current + back.to_int())
    } else {
      for i, pc in group.aliases {
        c.with_index(0x20, group.sender)
        c.address(pc)
        c.raw(b"\x51\x04\x40")
        c.increment_crossing(2 * i + back.to_int())
        c.op(0x0b)
      }
    }
  }
}

///|
/// CALL and RET remain real guest instructions. Their SP updates, the
/// stack write and the read of the actual return word commit before
/// either crossing. Never let a changed return word select another
/// label in the expanded function, even if it is a legal public root.
fn Code::inline_crossing(
  c : Code,
  group : CallGroup,
  plan : @trace.InlineLeaf,
  index : Int32,
  depth : Int32,
  epoch_address : UInt64,
) -> Bool {
  let back = index >= plan.first &&
    index < plan.after &&
    @cfg.returns(plan.blocks[index].steps.last().unwrap())
  guard back || index == plan.sender else { return false }
  // Both edges are forward. Neither is the header of a self loop.
  c.yield_if_spent(depth)
  c.publish_word()
  if back {
    c.value(@ir.PC)
    c.address(plan.blocks[plan.after].pc)
    c.raw(b"\x52\x04\x40")
    c.lit(1UL)
    c.set(STOP)
    c.with_index(0x0c, depth + 1)
    c.op(0x0b)
  }
  // A write through an alias may have changed even this same page.
  c.verify_epoch(epoch_address, depth)
  c.count_crossing(group, back)
  if back && index + 1 != plan.after {
    c.with_index(0x0c, plan.after - index - 1)
  }
  true
}

///|
fn Code::group_call(c : Code, group : CallGroup) -> Unit {
  let i = group.current
  guard group.mode >= 2 && i >= 0 && (i & 1) == 0 && !group.expanding() else {
    return
  }
  let caller = group.members[i]
  let site = caller.steps[caller.steps.length() - 1]
  // The actual PC was computed by the original x86 CALL, including
  // its checked loads and stack write. Only the comparison operand
  // comes from the selected entry. A miss publishes the committed PC.
  let target = match group.indirect {
    Some(pc) => pc
    None => @cfg.fixed_target(site).unwrap()
  }
  let values = group.mode >= 4
  if group.chain {
    c.relay_boundary(group)
  }
  if values {
    c.raw(b"\x02\x40")
  }
  let results = c.group_edge(group, target, -1, -1)
  if group.mode >= 3 {
    let _ = c.group_edge(group, site.next, i + 1, results)
    if values {
      // The continuation now owns its live results.
      c.raw(b"\x0c\x02")
    }
    c.op(0x0b)
  }
  if values {
    // The callee stopped early, changed the return address or lost
    // its generation. Publish the state returned by the callee.
    if group.mode >= 5 {
      let child = group.callee()
      c.publish_results(child, results, None)
      c.publish_status(child, results)
      c.publish_kept(child, None)
      c.restore_return_flags(child, results)
      if group.chain {
        c.relay_miss(group)
      }
    } else {
      c.save(@ir.SP, VALUE + @ir.SP)
      c.save(0, VALUE)
    }
    c.raw(b"\x0c\x01")
  }
  c.op(0x0b)
  if values {
    // The call edge itself failed. The caller still owns its values.
    if group.mode >= 5 {
      let leaf = group.callee()
      if leaf.returns_stop() {
        c.save(@ir.SLOTS, STOP)
        c.save(@ir.SLOTS + 1, FAULT)
      }
      leaf.each_argument(slot => c.save(slot, VALUE + slot))
      c.publish_kept(leaf, Some(leaf))
      if group.chain {
        c.relay_miss(group)
      }
    } else {
      c.save(@ir.SP, VALUE + @ir.SP)
      if group.argument >= 0 {
        c.save(group.argument, VALUE + group.argument)
      }
    }
    c.op(0x0b)
  }
}

///|
/// Resolve imports and helper references once for the whole module.
/// Each member still has independent compact locals and its own exit.
/// Local call indices follow the shared helpers, so no generated
/// instruction needs to be scanned or decoded during assembly.
fn CallGroup::merge_code(group : CallGroup, main : Code) -> Unit {
  for piece in group.pieces {
    let base = main.bytes.length()
    fn append(out : Array[Int32], entries : Array[Int32]) -> Unit {
      for at in entries {
        out.push(base + at)
      }
    }
    main.fp = main.fp || piece.fp
    append(main.assists, piece.assists)
    append(main.lock_calls, piece.lock_calls)
    append(main.take_calls, piece.take_calls)
    append(main.drop_calls, piece.drop_calls)
    append(main.batch_calls, piece.batch_calls)
    append(main.split_calls, piece.split_calls)
    append(main.read_calls, piece.read_calls)
    append(main.version_calls, piece.version_calls)
    append(main.probe_calls, piece.probe_calls)
    append(main.lease_calls, piece.lease_calls)
    main.retry_low = main.retry_low | piece.retry_low
    for (offset, index, retry) in piece.move_calls {
      main.move_calls.push((base + offset, index, retry))
    }
    main.bytes.append(piece.bytes)
  }
}

///|
/// Arbitrary external entries continue to use the normal five-word
/// ABI. The only label routing is here. The actual call and return
/// edges above have a statically known Wasm function index.
fn CallGroup::entry(
  group : CallGroup,
  relocate : (UInt64, Bool),
  callee : Int32,
  first : Int32,
) -> Code {
  let code = Code::new()
  let (base, wide) = relocate
  let values = group.mode == 4
  fn invoke(index : Int32) -> Unit {
    let finish = group.begin_slice(
      code,
      if index == callee {
        -1
      } else {
        index - first
      },
    )
    let private_entry = index == callee ||
      ((index - first) & 1) == 1 ||
      (group.chain && index == first)
    if group.mode >= 5 && private_entry {
      let part = if index == callee { -1 } else { index - first }
      code.invoke_private(group.signature(part), index)
      return
    }
    if values && private_entry {
      let reg = if index == callee { group.argument } else { 0 }
      code.get(FRAME)
      code.get(BASE)
      code.get(DATA)
      if reg >= 0 {
        code.get(FRAME)
        code.mem(0x29, 3, reg * 8)
      } else {
        code.lit(0UL)
      }
      code.get(BUDGET)
      code.get(FRAME)
      code.mem(0x29, 3, @ir.SP * 8)
    } else {
      for i in 0..<5 {
        code.get(i)
      }
    }
    code.with_index(0x10, index)
    if finish {
      group.finish_slice(code, index - first, base, wide)
    }
    if values && index == callee {
      code.set(5)
      code.set(6)
      code.save(0, 5)
      code.save(@ir.SP, 6)
    }
  }
  let base_local = if group.mode >= 5 {
    group.signature(-1).wrapper_base()
  } else {
    5
  }
  if group.mode >= 5 {
    let mut words = group.signature(-1).return_words().max(1)
    if group.chain {
      words = words.max(group.signature(0).return_words())
    }
    code.next_local = base_local + words
  } else if values {
    code.raw(b"\x01\x02\x7e")
  } else {
    code.raw(b"\x01\x01\x7e")
  }
  // Compiler workers may probe a new entry with a zero budget.
  code.get(BUDGET)
  code.raw(b"\x50\x04\x40\x42\x00\x0f\x0b")
  code.get(FRAME)
  code.mem(0x29, 3, @ir.PC * 8)
  code.get(BASE)
  code.op(0x7d)
  if !wide {
    code.raw(b"\xa7\xad")
  }
  code.set(base_local)
  fn route(pc : UInt64, index : Int32) -> Unit {
    code.get(base_local)
    let delta = pc - base
    code.lit(if wide { delta } else { delta & 0xffffffffUL })
    code.raw(b"\x51\x04\x40")
    invoke(index)
    code.raw(b"\x0f\x0b")
  }
  for i, block in group.members {
    if i == 0 && !group.prefix.is_empty() {
      route(group.prefix[0].pc, first)
    } else {
      route(block.pc, first + i)
    }
  }
  for i = 1; i < group.aliases.length(); i = i + 1 {
    route(group.aliases[i], first)
  }
  invoke(callee)
  code.op(0x0b)
  if group.mode >= 5 {
    let wrapper = Code::new()
    if base_local == 6 {
      wrapper.raw(b"\x02\x01\x7b")
    } else {
      wrapper.op(1)
    }
    wrapper.uint(code.next_local - base_local)
    wrapper.op(0x7e)
    wrapper.bytes.append(code.bytes)
    wrapper
  } else {
    code
  }
}
