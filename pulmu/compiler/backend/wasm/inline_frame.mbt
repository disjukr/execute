// SPDX-License-Identifier: MIT

///|
/// PE32 requires the actual modulo operation. AMD64 must keep the
/// entire base including high bits and reject intervening truncations.
fn stack_displacement(
  nodes : Array[@ir.Node],
  address : Int32,
  wide : Bool,
) -> Int32? {
  if wide {
    stack_delta(nodes, address, wide=true, address=true)
  } else if private_field(nodes, address) is Some((@ir.SP, offset)) {
    Some(offset)
  } else {
    None
  }
}

///|
/// Anchor the proof at the actual calling block, after all preceding
/// public roots and returns. The guarded clone and consumer can only
/// enter from this site. They have no independent internal entry.
priv struct InlineFrame {
  sender : Int32
  wide : Bool
  bias : Map[UInt64, Int32]
  low : Int32
  high : Int32
}

///|
fn inline_frame(
  blocks : Array[@cfg.Block],
  sender : Int32,
  wide : Bool,
) -> InlineFrame? {
  let tail = Array::makei(blocks.length() - sender, i => blocks[sender + i])
  guard !tail.is_empty() &&
    tail[1:].all(b => !b.root && !b.successors.contains(tail[0].pc)) &&
    !tail.any(b => {
      b.steps.any(s => {
        s.event is Some(_) ||
        s.nodes.any(n => {
          n is (SkipIfZero(_, _) | CommitIf(_, _) | Assist(_, _, _, _, _, _, _))
        })
      })
    }) &&
    stack_layout(tail, wide~) is Some((bias, low, high)) &&
    !blocks[:sender].any(b => b.steps.any(s => bias.contains(s.pc))) else {
    return None
  }
  Some({ sender, wide, bias, low, high, })
}

///|
fn InlineFrame::offset(
  f : InlineFrame,
  s : @ir.Step,
  address : Int32,
  size : Int32,
) -> Int32? {
  guard f.bias.get(s.pc) is Some(delta) &&
    stack_displacement(s.nodes, address, f.wide) is Some(d) &&
    delta + d >= f.low &&
    delta + d + size <= f.high else {
    return None
  }
  Some(delta + d - f.low)
}

///|
/// Probe only a resident private RW mapping. The existing helper
/// rejects split ranges and preserves the complete virtual page tag.
/// Keep the sentinel on a miss, even when the call is revisited.
fn Code::open_inline_frame(c : Code, f : InlineFrame) -> Unit {
  c.publish_word()
  c.lit(0UL)
  c.set(STACK_PTR)
  c.value(@ir.SP)
  if f.low != 0 {
    c.lit(f.low.to_int64().reinterpret_as_uint64())
    c.op(0x7c)
  }
  if !f.wide {
    c.raw(b"\xa7\xad")
  }
  c.set(MOVE_ADDRESS)
  c.private_address(f.high - f.low)
  c.set(STACK_PTR)
  c.private_slow()
  c.op(0x0b)
}

///|
/// Keep the real stack writes including CALL. RET still consumes
/// the actual return word. Only demand the scalar checked path if
/// the lease or its single-page projection is unavailable.
fn Code::inline_move(
  c : Code,
  f : InlineFrame?,
  s : @ir.Step,
  a : Int32,
  bytes : Int32,
  store : Int32?,
  result : Int32,
  depth : Int32,
  saved~ : @optimize.SavedWord? = None,
) -> Bool {
  guard f is Some(frame) &&
    (bytes == 4 || bytes == 8) &&
    c.aliases is None &&
    !c.held &&
    c.leased &&
    frame.offset(s, a, bytes) is Some(d) else {
    return false
  }
  c.raw(b"\x02\x40\x02\x40")
  // The dispatcher clears this global before allowing a section,
  // remapping or another thread to observe the activation.
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x0d\x00")
  c.get(STACK_PTR)
  c.raw(b"\x50\x0d\x00")
  // The enclosing prefix can batch stores even when this leaf does
  // not loop. Publish on both paths. move_call covers the slow arm.
  c.publish_word()
  if store is Some(id) {
    c.get(STACK_PTR)
    c.value(id)
    c.mem(if bytes == 4 { 0x3e } else { 0x37 }, 0, d)
    c.lit(0UL)
    c.set(result)
  } else {
    if saved is Some(word) && word.offset == d && word.ptr == result - 1 {
      match word.value {
        WordRegister(reg) => c.value(reg)
        WordCopy(copy) => c.get(STACK_COPY + copy)
      }
      if bytes == 4 {
        c.raw(b"\xa7\xad")
      }
      if c.typed is Some(t) {
        t.saved_loads += 1
      }
    } else {
      c.get(STACK_PTR)
      c.mem(if bytes == 4 { 0x35 } else { 0x29 }, 0, d)
    }
    c.set(c.slot(result))
  }
  if c.typed is Some(t) {
    t.stack_uses += 1
  }
  c.lit(0UL)
  c.set(STOP)
  c.raw(b"\x0c\x01\x0b")
  c.move_call(a, bytes, store, result, depth + 1)
  c.op(0x0b)
  true
}
