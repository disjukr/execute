// SPDX-License-Identifier: MIT

///|
/// Fixed spans and an optional indexed input page. Each fixed
/// pointer is paired with its physical stripe. The indexed tag and
/// host page occupy a pair of their own. Stamps are not node homes.
priv struct LoopSnapshot {
  words : Array[(Int32, Int32)]
  writers : Array[Int32]
  pages : Int32
  roots : Array[@optimize.LeafPage?]
}

///|
fn Code::loop_snapshot(
  c : Code,
  spans : Array[@optimize.ArraySpan],
  pages~ : Int32 = -1,
  roots~ : Array[@optimize.LeafPage?] = [],
) -> LoopSnapshot {
  let n = spans.length()
  let base = c.slot(@ir.SLOTS + n + 2)
  let words = []
  let writers = []
  for i, s in spans {
    words.push((c.slot(@ir.SLOTS + i) + 1, base + i))
    if (s.rights & 2) != 0 {
      writers.push(i)
    }
  }
  words.push((c.slot(@ir.SLOTS + n + 1), base + n))
  { words, writers, pages, roots, }
}

///|
/// The root is unconditional and was sampled first. If this read uses
/// its stripe, validation of the root covers both loads, including a
/// possible alias of a writer or a hash collision on unrelated pages.
/// No borrowed stamp survives a commit. Both tests use the same word
/// addresses and the same active arm, even when the mapping missed.
fn Code::distinct_stripe(c : Code, s : LoopSnapshot, i : Int32) -> Bool {
  guard i < s.roots.length() && s.roots[i] is Some(page) else { return false }
  c.get(s.words[i].0)
  c.get(s.words[page.source].0)
  c.raw(b"\x52\x04\x40")
  true
}

///|
/// A mapping reader pins the translations. Data can change underneath
/// it. Start an even, non-saturated generation before the first load
/// on each page. A private lease discharges the data guards entirely.
fn Code::loop_sample(
  c : Code,
  s : LoopSnapshot,
  first : Int32,
  last : Int32,
  fail~ : Int32 = 0,
) -> Unit {
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x40")
  for i in first..<last {
    let (word, stamp) = s.words[i]
    let distinct = c.distinct_stripe(s, i)
    c.get(word)
    c.start_generation(word, stamp, fail=1 + fail + distinct.to_int())
    if distinct {
      c.op(0x0b)
    }
  }
  c.op(0x0b)
}

///|
/// A single lock can protect several physical pages, even with a
/// nonzero mask. Compare the actual lock addresses, including zero.
fn Code::loop_overlap(
  c : Code,
  s : LoopSnapshot,
  word : Int32,
  count : Int32,
) -> Unit {
  for k in 0..<count {
    c.get(word)
    c.get(s.words[s.writers[k]].0)
    c.op(0x51)
    if k > 0 {
      c.op(0x72)
    }
  }
}

///|
/// A failed commit has made no write, so restore the exact even stamp.
/// Successful stamps advance once per distinct stripe. A generation
/// of -2 couldn't pass start_generation, so +2 cannot wrap to zero.
fn Code::loop_release(
  c : Code,
  s : LoopSnapshot,
  i : Int32,
  changed : Bool,
) -> Unit {
  let (word, stamp) = s.words[s.writers[i]]
  if i > 0 {
    c.loop_overlap(s, word, i)
    c.raw(b"\x45\x04\x40")
  }
  c.get(word)
  c.get(stamp)
  if changed {
    c.raw(b"\x42\x02\x7c")
  }
  c.raw(b"\xfe\x18\x03\x00")
  if i > 0 {
    c.op(0x0b)
  }
}

///|
fn Code::loop_validate(
  c : Code,
  s : LoopSnapshot,
  indexed : Bool,
  fail : Int32,
  deferred~ : (UInt64, Int32)? = None,
) -> Unit {
  let count = s.writers.length()
  for i, pair in s.words {
    if s.writers.contains(i) || (!indexed && i + 1 == s.words.length()) {
      continue
    }
    let (word, stamp) = pair
    // Never read a word or stamp from an untaken branch. Its local
    // may contain a perfectly valid address from an earlier trip.
    let conditional = if deferred is Some((initial, active)) &&
      (initial & (1UL << i)) == 0UL {
      c.get(active)
      c.lit(1UL << i)
      c.raw(b"\x83\x50\x45\x04\x40")
      true
    } else {
      false
    }
    let distinct = c.distinct_stripe(s, i)
    c.get(word)
    c.raw(b"\xfe\x11\x03\x00")
    c.get(stamp)
    c.loop_overlap(s, word, count)
    c.raw(b"\xad\x84\x52")
    c.with_index(0x0d, fail + conditional.to_int() + distinct.to_int())
    if distinct {
      c.op(0x0b)
    }
    if conditional {
      c.op(0x0b)
    }
  }
}

///|
/// Try to own every writer at its observed generation, without ever
/// waiting on a second lock. Then revalidate each input. If a reader
/// aliases a writer's stripe, its observed generation must match the
/// one we now own. Everything that could miss precedes guest stores.
fn Code::loop_claim(
  c : Code,
  s : LoopSnapshot,
  indexed : Bool,
  window : LoopWindow?,
  deferred~ : (UInt64, Int32)? = None,
) -> Unit {
  let count = s.writers.length()
  c.raw(b"\x02\x40")
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x0d\x00")
  // On a backedge we still own every writer. Read-only inputs
  // must remain at their initial version through this trip too.
  if window is Some(w) {
    c.get(w.done)
    c.raw(b"\x50\x45\x04\x40")
    c.loop_validate(s, indexed, 2)
    c.raw(b"\x0c\x01\x0b")
  }
  for _ in s.writers {
    c.raw(b"\x02\x40")
  }
  for i, writer in s.writers {
    let (word, stamp) = s.words[writer]
    if i > 0 {
      c.loop_overlap(s, word, i)
      c.raw(b"\x04\x7f")
      c.get(word)
      c.raw(b"\xfe\x11\x03\x00")
      c.get(stamp)
      c.raw(b"\x42\x01\x84\x52\x05")
    }
    c.get(word)
    c.get(stamp)
    c.get(stamp)
    c.raw(b"\x42\x01\x84\xfe\x49\x03\x00")
    c.get(stamp)
    c.op(0x52)
    if i > 0 {
      c.op(0x0b)
    }
    // A miss on the first word skips the entire rollback ladder.
    c.with_index(0x0d, if i == 0 { count + 1 } else { count - i })
  }
  c.loop_validate(s, indexed, 0, deferred~)
  c.with_index(0x0c, count)
  for i = count - 1; i >= 0; i = i - 1 {
    c.op(0x0b)
    c.loop_release(s, i, false)
  }
  c.raw(b"\x0c\x01\x0b")
}

///|
fn Code::loop_publish(c : Code, s : LoopSnapshot) -> Unit {
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x40")
  for i = s.writers.length() - 1; i >= 0; i = i - 1 {
    c.loop_release(s, i, true)
  }
  c.op(0x0b)
}
