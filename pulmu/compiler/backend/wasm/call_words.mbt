// SPDX-License-Identifier: MIT

///|
/// A single complete scalar store paired with the first checked read
/// on the far side of CALL or RET. The return word always remains in
/// guest memory. No assumption here substitutes for a mapping check.
priv struct StackWrite {
  pc : UInt64
  size : Int32
  offset : Int32
  distance : Int32
}

///|
priv struct StackRead {
  pc : UInt64
  size : Int32
  offset : Int32
  counter : Int32
}

///|
fn stack_change(s : @ir.Step, wide : Bool) -> Int32? {
  for (slot, id) in s.writes {
    if slot == @ir.SP {
      return stack_delta(s.nodes, id, wide~)
    }
  }
  Some(0)
}

///|
/// Stop at the first memory operation, including an unrelated store.
/// An unknown effect or a partial overlap must poison the candidate.
/// Apart from the CALL push / RET read there is no possible observer
/// between the last store and the first read.
fn stack_scalar(s : @ir.Step, write : Bool, wide : Bool) -> (Int32, Int32)? {
  let mut check = None
  let mut loaded = false
  for i, n in s.nodes {
    match n {
      Check(a, size, false, store) if store == write &&
        size is (4 | 8) &&
        check is None => {
        guard stack_delta(s.nodes, a, wide~, address=true) is Some(d) else {
          return None
        }
        check = Some((@ir.SLOTS + i, d, size))
      }
      Load(ptr, 0, len) if !write &&
        !loaded &&
        check is Some((id, _, size)) &&
        id == ptr &&
        size == len => loaded = true
      Literal(_) | CodeAddress(_) | Bin(_, _, _) | Select(_, _, _) => ()
      _ => return None
    }
  }
  guard check is Some((id, d, size)) else { return None }
  if write {
    guard s.stores is [{ address: ptr, offset: 0, bytes: len, .. }] &&
      ptr == id &&
      len == size else {
      return None
    }
  } else {
    guard loaded && s.stores.is_empty() else { return None }
  }
  Some((d, size))
}

///|
fn stack_pure(s : @ir.Step) -> Bool {
  s.stores.is_empty() &&
  s.nodes.all(n => {
    n
    is (Literal(_)
    | CodeAddress(_)
    | Bin(_, _, _)
    | Select(_, _, _)
    | Bit(_, _)
    | EvenParity(_)
    | Auxiliary(_, _, _)
    | Overflow(_, _, _, _, _)
    | Carry(_, _, _, _)
    | Borrow(_, _, _)
    | SignExtend(_, _))
  })
}

///|
/// Work backwards in units of bytes from the return-address cell.
/// The producer can itself be PUSH. RET n can pop more than one word.
fn stack_source(block : @cfg.Block, wide : Bool, call : Bool) -> StackWrite? {
  if block.steps.length() < 2 {
    return None
  }
  let steps = @optimize.flat_block(block, !wide).0.steps
  let edge = steps[steps.length() - 1]
  let bytes = if wide { 8 } else { 4 }
  guard (if call { @cfg.call(edge) } else { @cfg.returns(edge) }) &&
    stack_change(edge, wide) is Some(delta) &&
    (if call { delta == -bytes } else { delta >= bytes }) else {
    return None
  }
  let mut bias = 0
  for i = steps.length() - 2; i >= 0; i = i - 1 {
    let s = steps[i]
    guard !s.barrier &&
      s.event is None &&
      !s.branches &&
      stack_change(s, wide) is Some(shift) else {
      return None
    }
    bias -= shift
    if stack_pure(s) {
      continue
    }
    guard stack_scalar(s, true, wide) is Some((d, size)) else { return None }
    let offset = bias + d - delta
    let distance = if call { offset } else { offset + delta }
    guard distance >= bytes && distance <= 512 else { return None }
    return Some({ pc: s.pc, size, offset, distance, })
  }
  None
}

///|
fn stack_receiver(
  block : @cfg.Block,
  wide : Bool,
  counter : Int32,
) -> StackRead? {
  let mut bias = 0
  for s in @optimize.flat_block(block, !wide).0.steps {
    guard !s.barrier && s.event is None && !s.branches else { return None }
    if !stack_pure(s) {
      guard stack_scalar(s, false, wide) is Some((d, size)) else { return None }
      return Some({ pc: s.pc, size, offset: bias + d, counter, })
    }
    guard stack_change(s, wide) is Some(delta) else { return None }
    bias += delta
  }
  None
}

///|
/// An unspecialized caller or a public dispatch supplies an invalid
/// pointer. Avoid multiple incoming definitions at a loop header.
/// A changed return address must never select another continuation.
fn CallGroup::plan_words(
  group : CallGroup,
  blocks : Array[@cfg.Block],
  wide : Bool,
) -> Unit {
  let leaf = group.signature(-1)
  let counter = if group.count { 2 * group.count_sites() } else { -1 }
  let first = blocks[0]
  if !blocks.any(b => b.successors.contains(first.pc)) &&
    stack_receiver(first, wide, counter) is Some(arg) {
    for i, b in group.members {
      if (i & 1) == 0 &&
        stack_source(b, wide, true) is Some(w) &&
        w.size == arg.size &&
        w.offset == arg.offset {
        leaf.sources.push(w)
        leaf.word = Some(arg)
      }
    }
  }
  // Require the defining store and its terminating RET to be in the
  // same block. Each matched arm can return independently, including
  // arms that have not executed any promotable store.
  for b in blocks {
    guard @cfg.returns(b.steps[b.steps.length() - 1]) &&
      stack_source(b, wide, false) is Some(w) &&
      (leaf.outputs.is_empty() || leaf.outputs[0].size == w.size) else {
      continue
    }
    let mut used = false
    for i, next in group.members {
      if (i & 1) != 0 &&
        stack_receiver(next, wide, if counter < 0 { -1 } else { counter + 1 })
        is Some(r) &&
        r.size == w.size &&
        r.offset == w.offset {
        group.signature(i).word = Some(r)
        used = true
      }
    }
    if used {
      leaf.outputs.push(w)
    }
  }
}

///|
/// An outlined scalar is the transfer point. For example two PUSHes
/// with a LEA between them can otherwise become one wider span. Keep
/// unmatched groups intact. Use the same individual instructions that
/// would be executed on a failed group guard.
fn CallRole::separate_words(
  role : CallRole,
  blocks : Array[@cfg.Block],
  plans : Array[@specialize.Plan],
) -> Unit {
  let (src, dst, pages, access) = match role {
    Sending(s) if !s.sources.is_empty() || !s.calls.is_empty() =>
      (s.sources, None, s.calls, None)
    Private(s) if !s.outputs.is_empty() ||
      s.word is Some(_) ||
      !s.rets.is_empty() ||
      s.page is Some(_) => (s.outputs, s.word, s.rets, s.page)
    _ => return
  }
  for i, p in plans {
    let steps = blocks[i].steps
    let mut first = 0
    let next = []
    for j, part in p.parts {
      guard part.grouped_reads || part.grouped_stores else { continue }
      let mut split = false
      for k in part.start..<part.end {
        let pc = steps[k].pc
        if src.any(w => w.pc == pc) ||
          (dst is Some(r) && r.pc == pc) ||
          pages.any(s => s.pc == pc) ||
          (access is Some(p) && p.pc == pc) {
          split = true
          break
        }
      }
      guard split else { continue }
      for k in first..<j {
        next.push(p.parts[k])
      }
      for k in part.start..<part.end {
        next.push(@optimize.Fragment::{
          start: k,
          end: k + 1,
          step: steps[k],
          single_page: [],
          grouped_reads: false,
          grouped_stores: false,
        })
      }
      first = j + 1
    }
    if first > 0 {
      for k in first..<p.parts.length() {
        next.push(p.parts[k])
      }
      plans[i] = { ..p, parts: next, }
    }
  }
}

///|
fn CallSignature::extra_args(sig : CallSignature) -> Int32 {
  (if sig.word is Some(_) { 2 } else { 0 }) + (sig.page is Some(_)).to_int()
}

///|
fn CallGroup::passes_words(g : CallGroup) -> Bool {
  g.mode >= 10 &&
  (g.signature(-1).word is Some(_) || !g.signature(-1).outputs.is_empty())
}

///|
/// Preserve the store itself, including its position before a fault or
/// a short budget. Only a private RW page that also contains the full
/// return slot can issue a nonzero physical address ticket. Keeping
/// both in one page excludes a second virtual mapping of the same word.
fn Code::push_word(
  c : Code,
  pc : UInt64,
  a : Int32,
  store : @ir.Store,
  depth : Int32,
) -> Bool {
  let (sources, send) = match c.role {
    Sending(sig) =>
      (
        sig.sources,
        find_transfer(sig.calls, s => s.pc == pc && s.width == store.bytes),
      )
    Private(sig) => (sig.outputs, None)
    _ => return false
  }
  guard c.leased && !c.held && !c.batch else { return false }
  let page = c.role.page_use(pc, store.bytes, 2)
  let copy = find_transfer(sources, w => w.pc == pc && w.size == store.bytes)
  guard copy is Some(_) || page is Some(_) || send is Some(_) else {
    return false
  }
  c.publish_word()
  c.value(a)
  c.set(MOVE_ADDRESS)
  c.access_stack(store.bytes, page)
  if send is Some(src) {
    c.offer_page(src)
  }
  if copy is Some(w) {
    c.tee(WORD_HOST)
    c.value(store.value)
    if w.size == 4 {
      c.raw(b"\xa7\xad")
    }
    c.tee(WORD_BITS)
    c.mem(if w.size == 4 { 0x3e } else { 0x37 }, 0, 0)
    c.get(WORD_HOST)
    c.lit(1UL)
    c.op(0x7c)
    c.lit(0UL)
    c.get(MOVE_ADDRESS)
    c.lit(4095UL)
    c.op(0x83)
    c.lit(w.distance.to_uint64())
    c.raw(b"\x5a\x1b")
    c.set(WORD_HOST)
  } else {
    c.value(store.value)
    c.mem(if store.bytes == 4 { 0x3e } else { 0x37 }, 0, 0)
  }
  c.lit(0UL)
  c.set(ALIAS)
  c.lit(0UL)
  c.set(STOP)
  c.end_stack(page, send)
  if copy is Some(_) {
    c.lit(0UL)
    c.set(WORD_HOST)
  }
  c.move_call(
    a,
    store.bytes,
    Some(store.value),
    ALIAS,
    depth + 1,
    retry_lease=page is Some(_),
  )
  c.drop_page(page)
  true
}

///|
/// The consumer already has a checked physical pointer in WORD_PTR.
/// Public entries and unpaired callers use a zero ticket. The lease
/// must still be active even when the physical address is unchanged.
fn Code::word_load(c : Code, read : StackRead) -> Unit {
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x45")
  c.get(WORD_PTR)
  c.lit(1UL)
  c.op(0x7c)
  c.get(WORD_IN)
  c.raw(b"\x51\x71\x04\x7e")
  if read.counter >= 0 {
    let index = c.imported_globals() + read.counter
    c.with_index(0x23, index)
    c.lit(1UL)
    c.op(0x7c)
    c.with_index(0x24, index)
  }
  c.get(WORD_VALUE)
  c.op(0x05)
  c.get(WORD_PTR)
  c.mem(if read.size == 4 { 0x35 } else { 0x29 }, 0, 0)
  c.op(0x0b)
}

///|
/// The independent float prelude has already validated the physical
/// span before dereferencing a stack argument to open a child span.
fn Code::stack_anchor(
  c : Code,
  span : @optimize.ArraySpan,
  d : Int32,
  offset : Int32,
  bytes : Int32,
) -> Bool {
  guard c.role is Private({ word: Some(read), .. }) &&
    read.offset == d &&
    read.size == bytes &&
    span.narrow &&
    span.terms is [(@ir.SP, 1UL)] else {
    return false
  }
  if offset != 0 {
    c.lit(offset.to_uint64())
    c.op(0x7c)
  }
  c.set(WORD_PTR)
  c.word_load(read)
  true
}

///|
fn Code::pop_word(
  c : Code,
  pc : UInt64,
  a : Int32,
  bytes : Int32,
  result : Int32,
  depth : Int32,
) -> Bool {
  guard c.role is Private(sig) && c.leased && !c.held && !c.batch else {
    return false
  }
  let page = c.role.page_use(pc, bytes, 1)
  let send = find_transfer(sig.rets, s => s.pc == pc && s.width == bytes)
  let copy = sig.word is Some(w) && w.pc == pc && w.size == bytes
  guard copy || page is Some(_) || send is Some(_) else { return false }
  c.publish_word()
  c.value(a)
  c.set(MOVE_ADDRESS)
  c.access_stack(bytes, page)
  if send is Some(src) {
    c.offer_page(src)
  }
  if copy {
    c.set(WORD_PTR)
    c.word_load(sig.word.unwrap())
  } else {
    c.mem(if bytes == 4 { 0x35 } else { 0x29 }, 0, 0)
  }
  c.set(c.slot(result))
  c.lit(0UL)
  c.set(STOP)
  c.end_stack(page, send)
  c.move_call(a, bytes, None, result, depth + 1, retry_lease=page is Some(_))
  c.drop_page(page)
  if copy {
    c.lit(0UL)
    c.set(WORD_IN)
  }
  true
}
