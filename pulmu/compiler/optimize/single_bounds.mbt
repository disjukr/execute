// SPDX-License-Identifier: MIT

///|
/// A guard belongs to the SSA definition that first needs it. Keep
/// exact x87 encodings, the control word, PE and C1 handling unchanged.
pub(all) enum SingleCheck {
  OriginalCheck
  InputRange(UInt64, UInt64)
  NonzeroDivisor(Int32)
  NonnegativeRoot(Int32)
  ProvenNormal
  FloatProduct
}

///|
/// For a nonzero input on a binary grid the quantum is also a lower
/// bound on its magnitude. The reciprocal bounds are magnitudes only.
/// A rounded division result can need another 23 fractional bits.
fn Binary32::reciprocal_bounds(r : Binary32) -> Binary32 {
  { unit: -r.top, top: -r.unit, }
}

///|
/// Try one product per expression. Keep the intermediate as f32 only
/// for add/sub consumers. Inspect every stage, including physical cells
/// popped at a store and snapshots needed by a later fault.
fn SingleExpression::keep_product(
  plan : SingleExpression,
  checks : FixedArray[SingleCheck],
) -> Unit {
  guard plan.values.any(v => v is Calculate(@fp.MUL, _, _)) else { return }
  // 0 = unavailable or exposed, 1 = defined, 2 = consumed as f32.
  let uses = FixedArray::make(plan.values.length(), 0)
  for i, v in plan.values {
    match v {
      Calculate(op, a, b) => {
        if op == @fp.ADD || op == @fp.SUB {
          if uses[a] == 1 {
            uses[a] = 2
          }
          if uses[b] == 1 {
            uses[b] = 2
          }
        } else {
          uses[a] = 0
          if op != @fp.SQRT {
            uses[b] = 0
          }
        }
        if checks[i] is ProvenNormal && op == @fp.MUL {
          uses[i] = 1
        }
      }
      Sign(x, _) => uses[x] = 0
      _ => ()
    }
  }
  for stage in plan.stages {
    for id in stage.slots {
      if id >= 0 {
        uses[id] = 0
      }
    }
    match stage.exit {
      Test(a, b, _) => {
        uses[a] = 0
        uses[b] = 0
      }
      Write(_, _, id) => uses[id] = 0
      Rounded(id, _, _, _) => uses[id] = 0
      _ => ()
    }
  }
  for i, used in uses {
    if used == 2 {
      checks[i] = FloatProduct
      return
    }
  }
}

///|
/// Plan only straight x87 expressions. First propagate the existing
/// arithmetic input contract. Then relax each input to the intersection
/// required by all its uses, including values live beyond a store.
/// Unproved operations retain the original result check.
pub fn SingleExpression::normal_checks(
  plan : SingleExpression,
) -> FixedArray[SingleCheck]? {
  let values = plan.values
  guard plan.stages.last() is Some({ arithmetic: true, .. }) &&
    !values.is_empty() else {
    return None
  }
  let n = values.length()
  let checks : FixedArray[SingleCheck] = FixedArray::make(n, OriginalCheck)
  // An ordinary result check accepts signed zero or a finite normal.
  let full : Binary32 = { unit: -149, top: 128, }
  let ranges = FixedArray::make(n, full)
  let mut proven = 0
  for i, value in values {
    match value {
      Source(_) => ()
      Number(0UL | 0x3f800000UL) => ranges[i] = { unit: 0, top: 0, }
      Number(_) => return None
      Memory(_, _, @fp.I16) => ranges[i] = { unit: 0, top: 15, }
      Memory(_, _, @fp.I32) => ranges[i] = { unit: 0, top: 24, }
      Memory(_, _, @fp.F32 | @fp.F64) => ranges[i] = { unit: -55, top: 24, }
      Memory(_, _, _) => return None
      Sign(x, _) => ranges[i] = ranges[x]
      Calculate(op, a, b) => {
        let x = ranges[a]
        let y = ranges[b]
        match op {
          @fp.ADD | @fp.SUB | @fp.MUL => {
            let result = x.combine_bounds(y, op == @fp.MUL)
            guard result.fits_normal() else { continue }
            ranges[i] = result
            checks[i] = ProvenNormal
          }
          @fp.DIV => {
            let span = x.combine_bounds(y.reciprocal_bounds(), true)
            guard span.fits_normal() else { continue }
            ranges[i] = { unit: span.unit - 23, top: span.top, }
            checks[i] = NonzeroDivisor(b)
          }
          @fp.SQRT => {
            // sqrt of any positive normal lies in [2^-63, 2^64].
            ranges[i] = { unit: -86, top: 64, }
            checks[i] = NonnegativeRoot(a)
          }
          _ => continue
        }
        proven += 1
      }
    }
  }
  guard proven > 0 else { return None }
  let needs : FixedArray[Binary32?] = FixedArray::make(n, None)
  fn require_bound(i : Int32, r : Binary32) -> Bool {
    let prior = ranges[i]
    guard prior.unit >= r.unit && prior.top <= r.top else { return false }
    needs[i] = match needs[i] {
      Some(old) =>
        Some({ unit: old.unit.max(r.unit), top: old.top.min(r.top), })
      None => Some(r)
    }
    true
  }
  let normal : Binary32 = { unit: -126, top: 127, }
  fn fixed(i : Int32) -> Bool {
    values[i] is (Number(_) | Memory(_, _, @fp.I16 | @fp.I32))
  }
  for i = n - 1; i >= 0; i = i - 1 {
    match values[i] {
      Memory(_, _, @fp.F32 | @fp.F64) =>
        if needs[i] is Some(r) {
          let (lo, width) = r.input_limits()
          checks[i] = InputRange(lo, width)
        }
      Sign(x, _) =>
        if needs[i] is Some(r) && !require_bound(x, r) {
          return None
        }
      Calculate(op, a, b) => {
        let divide = checks[i] is NonzeroDivisor(_)
        guard divide || checks[i] is ProvenNormal else { continue }
        let result = needs[i].unwrap_or(normal)
        let demand : Binary32 = if divide && needs[i] is Some(_) {
          { unit: (result.unit + 23).max(-126), top: result.top.min(127), }
        } else {
          { unit: result.unit.max(-126), top: result.top.min(127), }
        }
        let mul = op == @fp.MUL || divide
        let x = ranges[a]
        let y = if divide { ranges[b].reciprocal_bounds() } else { ranges[b] }
        let span = x.combine_bounds(y, mul)
        guard span.unit >= demand.unit && span.top <= demand.top else {
          return None
        }
        let (left, right) : (Binary32, Binary32) = if mul {
          // A guarded finite load is zero or at least 2^(unit+23)
          // in magnitude. Two such inputs need a sum of exponents
          // >= -126 for a normal product. To feed an addition on a
          // given grid, also cover the rounded product's 23 low bits.
          // Other SSA definitions only guarantee the original grid.
          let limit = if op == @fp.MUL &&
            values[a] is Memory(_, _, @fp.F32 | @fp.F64) &&
            values[b] is Memory(_, _, @fp.F32 | @fp.F64) {
            let scale = if needs[i] is None {
              -126
            } else {
              (result.unit + 23).max(-126)
            }
            Binary32::{ unit: scale - 46, top: demand.top, }
          } else {
            demand
          }
          span.product_inputs(limit, x, y, fixed(a), fixed(b))
        } else {
          let r : Binary32 = { unit: demand.unit, top: demand.top - 1, }
          (r, r)
        }
        guard require_bound(a, left) &&
          require_bound(
            b,
            if divide {
              right.reciprocal_bounds()
            } else {
              right
            },
          ) else {
          return None
        }
      }
      _ => ()
    }
  }
  plan.keep_product(checks)
  Some(checks)
}
