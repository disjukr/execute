// SPDX-License-Identifier: MIT

///|
pub struct Pattern {
  body : Array[@cfg.Block]
  id : Int32
  priv fixed : Array[(Int32, Bytes)]
  priv fields : Array[@ir.Step]
  priv size : Int32
  parameters : Int32
}

///|
/// A prefix locates candidates only. Keep exact byte spans for a
/// contiguous sequence of long-mode instructions, and the full IR
/// for any instruction whose operand can vary. Require every direct
/// successor to be present to avoid matching a short prefix of a loop.
pub fn Template::pattern(
  self : Template,
  image : @ir.Image,
  id : Int32,
) -> (UInt64, Pattern)? {
  let start = self.blocks[0].pc
  let mut next = start
  let mut fixed_from = start
  let fixed = []
  let fields = []
  fn span(to : UInt64) -> Unit {
    if to > fixed_from {
      let bytes = image.code[(fixed_from - image.base).to_int():(to - image.base).to_int()].to_owned()
      fixed.push(((fixed_from - start).to_int(), bytes))
    }
  }
  for b in self.blocks {
    for pc in b.successors {
      if !self.blocks.any(t => t.pc == pc) {
        return None
      }
    }
    for step in b.steps {
      if step.pc != next ||
        step.event is Some(_) ||
        step.nodes.any(n => n is (SkipIfZero(_, _) | CommitIf(_, _))) {
        return None
      }
      if step.nodes.any(n => n is Parameter(_)) {
        span(next)
        fields.push(step)
        fixed_from = step.next
      }
      next = step.next
    }
  }
  span(next)
  guard !fixed.is_empty() && fixed[0].0 == 0 && fixed[0].1.length() >= 8 else {
    return None
  }
  let key = fixed[0].1.unsafe_read_uint64_le(0)
  Some(
    (
      key,
      Pattern::{
        body: self.blocks,
        id,
        fixed,
        fields,
        size: (next - start).to_int(),
        parameters: self.parameters,
      },
    ),
  )
}

///|
/// Equal instruction bytes in long mode have the same effect modulo
/// relocation. Decode every hole again and prove its effect including
/// instruction length, flags, stores and which literal supplies each slot.
pub fn Pattern::bind(
  self : Pattern,
  image : @ir.Image,
  pc : UInt64,
  scratch : @ir.StepBuffer,
) -> Binding? {
  guard pc - image.base < 4096UL else { return None }
  let at = (pc - image.base).to_int()
  guard at + self.size <= image.code.length() && at + self.size <= 4096 else {
    return None
  }
  for (offset, bytes) in self.fixed {
    let pos = at + offset
    if image.code[pos:pos + bytes.length()] != bytes[:] {
      return None
    }
  }
  let mut values = 0UL
  let delta = pc - self.body[0].pc
  for s in self.fields {
    let t = image.step(s.pc + delta, retain=false, scratch=Some(scratch)) catch {
      _ => return None
    }
    guard @optimize.same_effect(s, t, delta) else { return None }
    for k, node in s.nodes {
      match node {
        CodeAddress(addr) =>
          if t.nodes[k] != CodeAddress(addr + delta) {
            return None
          }
        Parameter(slot) => {
          guard t.nodes[k] is Literal(value) && value <= 0xffffffffUL else {
            return None
          }
          values = values | (value << (slot * 32))
        }
        _ => if t.nodes[k] != node { return None }
      }
    }
  }
  Some({ origin: pc, values, })
}
