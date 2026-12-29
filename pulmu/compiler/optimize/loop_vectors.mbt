// SPDX-License-Identifier: MIT

///|
/// Four independent binary32 expressions from one complete trip.
/// Leaves name scalar low dwords. No packed memory input is implied.
pub(all) enum LoopFormula {
  Words(Array[Int32])
  Convert(Array[Int32])
  Arithmetic(@x86.FloatOp, LoopFormula, LoopFormula)
}

///|
pub(all) struct LoopPack {
  first : Int32
  tree : LoopFormula
}

///|
pub(all) struct LoopVectors {
  packs : Array[LoopPack]
  inputs : Array[Int32]
  outputs : Map[Int32, Bool]
}

///|
/// Descend only while all four operations agree. Repeated lanes
/// usually represent a shared coefficient. Keep its scalar producer
/// and replicate the result instead of repeating its arithmetic.
/// Bound tree size even if scalar value numbering created a DAG.
fn LoopBody::formula(
  self : LoopBody,
  ids : Array[Int32],
  depth : Int32,
) -> LoopFormula {
  if depth == 0 || ids.any(id => id < @ir.SLOTS) {
    return Words(ids)
  }
  for i, id in ids {
    for j in 0..<i {
      if ids[j] == id {
        return Words(ids)
      }
    }
  }
  let left = []
  let right = []
  match self.nodes[ids[0] - @ir.SLOTS] {
    FloatBinary(action, 32, _, _) if action is (FAdd | FMul | FSub) => {
      for id in ids {
        guard self.nodes[id - @ir.SLOTS] is FloatBinary(op, 32, a, b) &&
          op == action else {
          return Words(ids)
        }
        left.push(a)
        right.push(b)
      }
      Arithmetic(
        action,
        self.formula(left, depth - 1),
        self.formula(right, depth - 1),
      )
    }
    FloatEval(_, _, _, _, _, _) => {
      for id in ids {
        guard self.nodes[id - @ir.SLOTS] is FloatEval(code, value, _, _, _, _) &&
          code == @fp.code(@fp.COPY, @fp.I32, @fp.I32, @fp.F32, sse=true) else {
          return Words(ids)
        }
        left.push(value)
      }
      Convert(left)
    }
    _ => Words(ids)
  }
}

///|
fn LoopFormula::collect(self : LoopFormula, inputs : Array[Int32]) -> Unit {
  match self {
    Words(lanes) | Convert(lanes) =>
      for id in lanes {
        inputs.push(id)
      }
    Arithmetic(_, left, right) => {
      left.collect(inputs)
      right.collect(inputs)
    }
  }
}

///|
/// Only terminal stores into one proved interval may be coalesced.
/// A scalar use of a result earlier than commit would need a new
/// schedule. Leave such groups alone. The tail retains scalar stores.
pub fn LoopBody::vectors(self : LoopBody, limit : Int32) -> LoopVectors? {
  guard self.stores.length() >= 4 else { return None }
  let used = FixedArray::make(@ir.SLOTS + self.nodes.length(), false)
  for node in self.nodes {
    node.each_input(id => used[id] = true)
  }
  let packs = []
  let inputs = []
  let outputs = Map([])
  let mut at = 0
  while at + 4 <= self.stores.length() && packs.length() < limit {
    let head = self.stores[at]
    let lanes = []
    for i in 0..<4 {
      let s = self.stores[at + i]
      if s.span != head.span ||
        s.bytes != 4 ||
        s.offset != head.offset + i * 4 ||
        used[s.value] {
        break
      }
      lanes.push(s.value)
    }
    let tree = if lanes.length() == 4 {
      self.formula(lanes, 5)
    } else {
      Words(lanes)
    }
    if tree is Arithmetic(_, left, right) &&
      !(left is Words(_) && right is Words(_)) {
      packs.push({ first: at, tree, })
      tree.collect(inputs)
      for id in lanes {
        outputs[id] = true
      }
      at += 4
    } else {
      at += 1
    }
  }
  if packs.is_empty() {
    None
  } else {
    Some({ packs, inputs, outputs, })
  }
}
