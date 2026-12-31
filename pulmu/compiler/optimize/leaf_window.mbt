// SPDX-License-Identifier: MIT

///|
/// A bounded window may reuse the initial reads until its sole stack
/// writer publishes. All external stripes remain in the validation set
/// of every trip. The pairs are low-dword comparisons at window entry.
pub(all) struct LeafWindow {
  fixed : UInt64
  checks : Array[(Int32, Int32)]
  loads : Array[Int32]
  carry : Array[(Int32, Int32)]
  once : Array[Int32] // stack stores made once while the writer is held
  frozen : Array[Int32] // output locals set before the speculative loop
}

///|
/// Simulate more than one trip before claiming the writer only when
/// all reads of written words have exact feedback and the final words
/// can be published in any order, even across mutually exclusive arms.
/// If there is no carried word, every stack read still needs to be
/// invariant or checked against a stable value below.
pub fn LeafWindow::can_batch(
  w : LeafWindow,
  p : FloatLeaf,
  entry : UInt64,
) -> Bool {
  guard p.prefix is Some(prefix) &&
    prefix.return_pc == entry &&
    !p.span_masks.is_empty() &&
    p.pages.all(page => {
      !(page is Some(root) && (w.fixed & (1UL << root.source)) == 0UL)
    }) else {
    return false
  }
  for i, span in p.spans {
    if (w.fixed & (1UL << i)) == 0UL &&
      (!span.narrow || span.rights != 1 || p.field_bias(i) != 0) {
      return false
    }
  }
  for id, (index, _) in p.reads {
    if index == 0 &&
      !w.loads.contains(id) &&
      !w.carry.any(t => t.0 == id) &&
      !w.checks.any(t => t.0 == id) {
      return false
    }
  }
  let words = []
  let mut returns = false
  for out in p.outputs {
    match out.target {
      Register(@ir.PC) => {
        let id = out.values[0]
        returns = out.common &&
          id >= @ir.SLOTS &&
          p.nodes[id - @ir.SLOTS] is CodeAddress(pc) &&
          pc == entry
      }
      Word(0, offset) => {
        for d in words {
          if d < offset + 4 && offset < d + 4 {
            return false
          }
        }
        words.push(offset)
      }
      Word(_, _) => return false
      _ => ()
    }
  }
  returns
}

///|
/// A dword accessed through SP is stable if no reaching store touches
/// it. An exact overwrite with the same definition on every return can
/// also be guarded, but an overlapping or optional store cannot.
fn FloatLeaf::stack_source(p : FloatLeaf, id : Int32) -> Int32? {
  guard p.reads.get(id) is Some((0, d)) &&
    p.nodes[id - @ir.SLOTS] is Load(_, _, 4) else {
    return None
  }
  let mut source = id
  for out in p.outputs {
    if out.target is Word(0, k) && k < d + 4 && d < k + 4 {
      guard k == d && out.common else { return None }
      source = out.values[0]
    }
  }
  Some(source)
}

///|
/// Match the actual SSA outputs rather than observations at the
/// backedge. The first argument may differ from all later ones, so
/// only use a copied invariant after comparing the incoming value.
pub fn FloatLeaf::window(
  p : FloatLeaf,
  optional~ : Bool = false,
) -> LeafWindow? {
  guard p.hold_stack &&
    p.range_writer == 0 &&
    p.spans[0].pointer == @ir.SP &&
    p.prefix is Some({ extra, .. }) &&
    extra < 0 &&
    p.operand_masks.is_empty() else {
    return None
  }
  fn dword(id : Int32) -> Int32 {
    if id >= @ir.SLOTS &&
      p.nodes[id - @ir.SLOTS] is Bin(And, x, mask) &&
      mask >= @ir.SLOTS &&
      p.nodes[mask - @ir.SLOTS] is Literal(0xffffffffUL) {
      x
    } else {
      id
    }
  }
  let steady = FixedArray::make(@ir.PC, true)
  let source = FixedArray::makei(@ir.PC, i => i)
  for out in p.outputs {
    if out.target is Register(r) && r < @ir.PC {
      let x = dword(out.values[0])
      source[r] = if out.values.all(v => dword(v) == x) { x } else { -1 }
      steady[r] = source[r] == r
    }
  }
  guard steady[@ir.SP] else { return None }
  let checks = []
  let loads = []
  for id, (index, _) in p.reads {
    if index == 0 && p.stack_source(id) == Some(id) {
      loads.push(id)
    }
  }
  let mut fixed = 1UL
  for i, span in p.spans {
    let bit = 1UL << i
    guard i > 0 &&
      span.narrow &&
      span.rights == 1 &&
      (optional || p.span_masks.all(m => (m & bit) != 0UL)) &&
      !(p.pages[i] is Some(page) && (fixed & (1UL << page.source)) == 0UL) else {
      continue
    }
    match span.terms {
      [] => ()
      [(id, 1UL)] => {
        let value = if id < @ir.PC {
          source[id]
        } else if p.stack_source(id) is Some(v) {
          dword(v)
        } else {
          continue
        }
        guard value >= 0 &&
          ((value < @ir.PC && steady[value]) || loads.contains(value)) else {
          continue
        }
        if value != id {
          checks.push((id, value))
        }
      }
      _ => continue
    }
    fixed = fixed | bit
  }
  if fixed == 1UL {
    None
  } else {
    let carry = []
    let once = []
    let frozen = []
    for i, out in p.outputs {
      guard out.common else { continue }
      let id = dword(out.values[0])
      // Address invariance proves only the low dword. A full register
      // capture also needs the explicit mask, even in a PE32 region.
      if (
          id < @ir.PC &&
          steady[id] &&
          (out.target is Word(0, _) || id != out.values[0])
        ) ||
        loads.contains(id) ||
        (
          id >= @ir.SLOTS &&
          p.nodes[id - @ir.SLOTS] is (Literal(_) | CodeAddress(_))
        ) {
        frozen.push(i)
        if out.target is Word(0, _) {
          once.push(i)
        }
      }
      guard out.target is Word(0, d) else { continue }
      for raw, (span, offset) in p.reads {
        if span == 0 &&
          offset == d &&
          p.nodes[raw - @ir.SLOTS] is Load(_, _, 4) &&
          !loads.contains(raw) &&
          !checks.any(pair => pair.0 == raw) {
          carry.push((raw, i))
        }
      }
    }
    Some({ fixed, checks, loads, carry, once, frozen, })
  }
}
