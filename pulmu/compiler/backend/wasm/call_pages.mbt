// SPDX-License-Identifier: MIT

///|
fn[T] find_transfer(xs : Array[T], predicate : (T) -> Bool) -> T? {
  for x in xs {
    if predicate(x) {
      return Some(x)
    }
  }
  None
}

///|
/// A page passed through a linked CALL or RET is scoped to the first
/// stack access. Its virtual base is recovered from the incoming SP.
/// The physical base and acquired rights fit in one additional i64.
priv struct PageUse {
  pc : UInt64
  width : Int32
  rights : Int32
  counter : Int32
}

///|
priv struct PageSource {
  pc : UInt64
  width : Int32
  advance : Int32
}

///|
/// Only constant SP changes and pure work may precede the consumer.
/// An intervening store through any other base ends the proof, even
/// when the return value happens to match the recorded execution.
fn first_stack_access(b : @cfg.Block, wide : Bool, counter : Int32) -> PageUse? {
  for s in @optimize.flat_block(b, !wide).0.steps {
    guard !s.barrier && s.event is None && !s.branches else { return None }
    if stack_pure(s) {
      guard stack_change(s, wide) is Some(_) else { return None }
      continue
    }
    let write = !s.stores.is_empty()
    guard stack_scalar(s, write, wide) is Some((_, width)) else { return None }
    return Some({ pc: s.pc, width, rights: if write { 2 } else { 1 }, counter, })
  }
  None
}

///|
/// Check the original stack operation, not just a predicted PC. RET n
/// can move to another page. The emitter tests its advance at run time.
fn stack_page_source(b : @cfg.Block, wide : Bool, call : Bool) -> PageSource? {
  let s = @optimize.flat_block(b, !wide).0.steps.last().unwrap()
  let width = if wide { 8 } else { 4 }
  guard (if call { @cfg.call(s) } else { @cfg.returns(s) }) &&
    stack_change(s, wide) is Some(delta) &&
    (if call { delta == -width } else { delta >= width && delta < 4096 }) else {
    return None
  }
  let expected = if call { delta } else { 0 }
  let mut found = false
  for n in s.nodes {
    if n is Check(a, size, aligned, store) {
      guard !found &&
        !aligned &&
        store == call &&
        size == width &&
        stack_delta(s.nodes, a, wide~, address=true) == Some(expected) else {
        return None
      }
      found = true
    }
  }
  guard found else { return None }
  Some({ pc: s.pc, width, advance: if call { 0 } else { delta }, })
}

///|
fn CallGroup::plan_pages(
  g : CallGroup,
  body : Array[@cfg.Block],
  wide : Bool,
) -> Unit {
  let leaf = g.signature(-1)
  let counter = if g.count { 2 * g.count_sites() + 2 } else { -1 }
  if leaf.takes(@ir.SP) &&
    !body.any(b => b.successors.contains(body[0].pc)) &&
    first_stack_access(body[0], wide, counter) is Some(first) {
    for i, b in g.members {
      if (i & 1) == 0 && stack_page_source(b, wide, true) is Some(source) {
        leaf.page = Some(first)
        leaf.calls.push(source)
      }
    }
  }
  guard leaf.gives(@ir.SP) else { return }
  let rets = body.filter_map(b => {
    if @cfg.returns(b.steps[b.steps.length() - 1]) {
      stack_page_source(b, wide, false)
    } else {
      None
    }
  })
  guard !rets.is_empty() else { return }
  for i, b in g.members {
    guard (i & 1) == 1 &&
      g.signature(i).takes(@ir.SP) &&
      first_stack_access(b, wide, if counter < 0 { -1 } else { counter + 1 })
      is Some(first) else {
      continue
    }
    g.signature(i).page = Some(first)
    if leaf.rets.is_empty() {
      for r in rets {
        leaf.rets.push(r)
      }
    }
  }
}

///|
fn CallGroup::passes_pages(g : CallGroup) -> Bool {
  g.mode >= 11 &&
  (g.signature(-1).page is Some(_) || !g.signature(-1).rets.is_empty())
}

///|
fn CallRole::page_use(
  role : CallRole,
  pc : UInt64,
  bytes : Int32,
  rights : Int32,
) -> PageUse? {
  if role is Private({ page: Some(p), .. }) &&
    p.pc == pc &&
    p.width == bytes &&
    p.rights == rights {
    Some(p)
  } else {
    None
  }
}

///|
/// Only a successful private read/write probe can create a proof.
/// The source and recipient are in the same dispatch activation.
/// group_edge rechecks the epoch and normal stop before every call.
/// On failure no page escapes into the public ABI.
fn Code::offer_page(c : Code, src : PageSource) -> Unit {
  c.tee(WORD_PTR)
  c.get(WORD_PTR)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.lit(3UL)
  c.op(0x84)
  if src.advance > 0 {
    c.lit(0UL)
    c.get(WORD_PTR)
    c.lit(4095UL)
    c.op(0x83)
    c.lit((4095 - src.advance).to_uint64())
    c.raw(b"\x58\x1b")
  }
  c.set(MAP_OUT)
}

///|
/// A zero input denotes public dispatch or a checked slow access.
/// The caller opens a block around the ordinary access on a miss.
/// Subtraction from a page-aligned virtual base rejects both wrong
/// pages and wrapping or split operands with one unsigned comparison.
fn Code::receive_page(
  c : Code,
  site : PageUse,
  bytes : Int32,
  rights : Int32,
) -> Unit {
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x0d\x00")
  c.get(MAP_IN)
  c.lit(rights.to_uint64())
  c.op(0x83)
  c.lit(rights.to_uint64())
  c.raw(b"\x52\x0d\x00")
  c.get(MOVE_ADDRESS)
  c.get(MAP_GUEST)
  c.op(0x7d)
  c.tee(MAP_OFFSET)
  c.lit((4096 - bytes).to_uint64())
  c.raw(b"\x56\x0d\x00")
  if site.counter >= 0 {
    let id = c.imported_globals() + site.counter
    c.with_index(0x23, id)
    c.lit(1UL)
    c.op(0x7c)
    c.with_index(0x24, id)
  }
  c.get(MAP_IN)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.get(MAP_OFFSET)
  c.op(0x7c)
}

///|
fn Code::access_stack(c : Code, bytes : Int32, page : PageUse?) -> Unit {
  if page is Some(p) {
    c.raw(b"\x02\x40\x02\x40")
    c.receive_page(p, bytes, p.rights)
  } else {
    c.private_address(bytes)
  }
}

///|
fn Code::end_stack(c : Code, page : PageUse?, send : PageSource?) -> Unit {
  if page is Some(_) {
    c.raw(b"\x0c\x01\x0b")
  } else {
    c.private_slow()
  }
  if send is Some(_) {
    c.lit(0UL)
    c.set(MAP_OUT)
  }
}

///|
fn Code::drop_page(c : Code, page : PageUse?) -> Unit {
  c.op(0x0b)
  if page is Some(_) {
    c.lit(0UL)
    c.set(MAP_IN)
  }
}
