// SPDX-License-Identifier: MIT

///|
/// Keep the original arm numbers for diagnostic counters. A branch
/// leading only to expensive arms becomes a guard. Its failure must
/// precede all effects of the entire speculative loop.
fn LeafFlow::restrict(flow : LeafFlow, arms : UInt64) -> LeafFlow? {
  match flow {
    Return(i) => if (arms & (1UL << i)) != 0UL { Some(flow) } else { None }
    Guarded(guards, next) =>
      next.restrict(arms).map(after => Guarded(guards, after))
    Fork(id, yes, no) =>
      match (yes.restrict(arms), no.restrict(arms)) {
        (Some(a), Some(b)) => Some(Fork(id, a, b))
        (Some(a), None) => Some(Guarded([(id, true)], a))
        (None, Some(b)) => Some(Guarded([(id, false)], b))
        _ => None
      }
  }
}

///|
/// For a large, uneven tree, specialize its cheap returns separately.
/// The fast entry opens the union of their reads and requires all of
/// them to succeed. It never changes the set of stores on any arm.
pub fn FloatLeaf::short_cycle(p : FloatLeaf) -> FloatLeaf? {
  guard p.hold_stack &&
    p.counts.length() >= 3 &&
    !p.span_masks.is_empty() &&
    p.operand_masks.is_empty() else {
    return None
  }
  let mut lo = p.counts[0]
  let mut hi = lo
  for cost in p.counts {
    lo = lo.min(cost)
    hi = hi.max(cost)
  }
  guard lo > 0 && hi >= 2 * lo && 2UL * hi.to_uint64() <= @ir.PUBLISH_INTERVAL else {
    return None
  }
  let mut arms = 0UL
  let mut mask = 0UL
  let mut first = -1
  let mut count = 0
  for i, cost in p.counts {
    if cost <= lo + lo / 2 {
      arms = arms | (1UL << i)
      mask = mask | p.span_masks[i]
      if first < 0 {
        first = i
      }
      count += 1
    }
  }
  guard count <= 4 && p.flow.restrict(arms) is Some(flow) else { return None }
  let outputs = []
  for out in p.outputs {
    if out.arms != 0UL && (out.arms & arms) == 0UL {
      continue
    }
    let values = Array::makei(out.values.length(), i => {
      if (arms & (1UL << i)) != 0UL {
        out.values[i]
      } else {
        out.values[first]
      }
    })
    outputs.push({
      ..out,
      values,
      common: values.all(v => v == values[0]),
      arms: if (out.arms & arms) == arms {
        0UL
      } else {
        out.arms & arms
      },
    })
  }
  Some({ ..p, flow, outputs, span_masks: Array::make(p.counts.length(), mask), })
}
