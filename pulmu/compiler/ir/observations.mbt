// SPDX-License-Identifier: MIT

///|
/// Per-snapshot control-flow history. There is no dependency on decoded
/// instructions or a compiler cache. Both CPUs can produce the same
/// page-relative evidence independently.
pub struct Observations {
  base : UInt64
  priv mut returns : Int32
  priv jumps : Map[Int32, BranchHistory]
}

///|
pub fn Observations::new(base : UInt64) -> Observations {
  { base, returns: -1, jumps: {}, }
}

///|
pub fn Observations::clear(self : Observations) -> Unit {
  self.returns = -1
  self.jumps.clear()
}

///|
pub fn Observations::history(
  self : Observations,
  pc : UInt64,
) -> BranchHistory? {
  self.jumps.get((pc - self.base).to_int())
}

///|
pub fn Observations::observe_indirect(
  self : Observations,
  pc : UInt64,
  target : UInt64,
) -> Unit {
  match self.history(pc) {
    Some(cell) => cell.observe(target)
    None =>
      self.jumps[(pc - self.base).to_int()] = {
        first: target,
        second: target,
        hits: 1,
        other: 0,
        samples: 1,
      }
  }
}

///|
pub fn Observations::destinations(
  self : Observations,
  pc : UInt64,
) -> (UInt64, UInt64)? {
  match self.history(pc) {
    Some(cell) => Some((cell.first, cell.second))
    None => None
  }
}

///|
/// Replay the second choice first so the preferred target wins the
/// tie when rebuilding a profile against another copy of this image.
pub fn Observations::each_indirect(
  self : Observations,
  visit : (Int32, UInt64) -> Unit,
) -> Unit {
  for offset, pair in self.jumps {
    if pair.first != pair.second {
      visit(offset, pair.second)
    }
    visit(offset, pair.first)
  }
}

///|
/// A private compiler can reuse a first sweep of returning callees.
/// Leave shared promotion channels on the usual hotness policy.
pub fn Observations::track_returns(
  self : Observations,
  many~ : Bool = false,
) -> Unit {
  self.returns = if many { 16 } else { 0 }
}

///|
pub fn Observations::note_return(self : Observations) -> Unit {
  if self.returns >= 0 && self.returns < 16 {
    self.returns += 1
  }
}

///|
/// A long run of calls to other pages can visit as many addresses as
/// a table of small independent routines. Look for the returning side.
pub fn Observations::many_returns(self : Observations) -> Bool {
  self.returns >= 16
}

///|
/// The first repeated entry on a large page of uniformly visited
/// callees can promote the group. Any uneven history disqualifies it.
pub fn Observations::first_sweep(
  self : Observations,
  counts : Map[UInt64, Ref[Int32]],
) -> Bool {
  if counts.length() < 32 {
    return false
  }
  for _, n in counts {
    if n.val != 1 {
      return false
    }
  }
  if self.many_returns() {
    return true
  }
  let keys = counts.keys().to_array()
  keys.sort()
  !periods(keys).is_empty()
}
