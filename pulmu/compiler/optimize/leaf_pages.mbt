// SPDX-License-Identifier: MIT

///|
/// A candidate page, never a claim that the two pointers alias.
/// Only a read span can borrow a translation. The backend still
/// samples generations, compares physical intervals and revalidates.
pub(all) struct LeafPage {
  source : Int32
  same_base : Bool
  bias : Int32
}

///|
/// Limit speculation to one earlier unconditional root per read.
/// The address of a stack argument may itself point into the same
/// stack page. Two different integer arguments may name one object.
/// Their relationship has to hold anew on every executed iteration.
fn leaf_pages(
  spans : Array[ArraySpan],
  reads : Map[Int32, (Int32, Int32)],
  masks : Array[UInt64],
  fields : Bool,
) -> Array[LeafPage?] {
  let pages : Array[LeafPage?] = []
  fn stable(i : Int32) -> Bool {
    masks.all(mask => (mask & (1UL << i)) != 0UL)
  }
  for i, span in spans {
    pages.push(None)
    guard span.narrow && span.rights == 1 && span.terms == [(span.pointer, 1UL)] else {
      continue
    }
    let root = span.pointer
    if reads.get(root) is Some((parent, _)) && parent >= 0 && parent < i {
      let old = spans[parent]
      if old.narrow &&
        old.pointer == @ir.SP &&
        old.terms == [(@ir.SP, 1UL)] &&
        (old.rights & 1) != 0 &&
        stable(parent) {
        pages[i] = Some({ source: parent, same_base: false, bias: 0, })
      }
      continue
    }
    guard root >= 0 && root < @ir.PC && root != @ir.SP else { continue }
    for j = i - 1; j >= 0; j = j - 1 {
      let old = spans[j]
      guard old.narrow &&
        old.rights == 1 &&
        old.pointer >= 0 &&
        old.pointer < @ir.PC &&
        old.pointer != @ir.SP &&
        old.terms == [(old.pointer, 1UL)] &&
        pages[j] is None &&
        stable(j) &&
        span.low >= old.low &&
        span.high.to_int64() - old.low.to_int64() <= 4096L else {
        continue
      }
      pages[i] = Some({
        source: j,
        same_base: true,
        bias: if fields {
          span.low - old.low
        } else {
          0
        },
      })
      break
    }
  }
  pages
}

///|
/// Check aliases against the interval covering every store that could commit.
/// The mapping, permission and stripe guards still cover the entire
/// span. A late store replaces an earlier one only at the exact same
/// word, so the output list covers even intermediate writes.
/// Keep full intervals when both sides could be writers.
fn leaf_writes(
  spans : Array[ArraySpan],
  outputs : Array[LeafOutput],
) -> (Int32, Int32, Int32)? {
  let mut writer = -1
  for i, s in spans {
    if (s.rights & 2) != 0 {
      guard writer < 0 && s.pointer == @ir.SP else { return None }
      writer = i
    }
  }
  guard writer >= 0 else { return None }
  let s = spans[writer]
  let mut first = s.high
  let mut last = s.low
  for out in outputs {
    if out.target is Word(i, delta) {
      guard i == writer && delta >= s.low && delta <= s.high - 4 else {
        return None
      }
      first = first.min(delta)
      last = last.max(delta + 4)
    }
  }
  if first >= last || (first == s.low && last == s.high) {
    None
  } else {
    Some((writer, first - s.low, last - first))
  }
}

///|
pub fn FloatLeaf::field_bias(plan : FloatLeaf, i : Int32) -> Int32 {
  if !plan.pages.is_empty() && plan.pages[i] is Some(page) {
    page.bias
  } else {
    0
  }
}
