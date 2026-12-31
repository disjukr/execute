// SPDX-License-Identifier: MIT

///|
/// A 24-bit normal with exponent e lies on the grid 2^(e-23).
/// Use inclusive unsigned magnitude limits. Zero of either sign
/// remains a separate case. A range used only by checked operations
/// can accept every finite normal.
fn Binary32::input_limits(r : Binary32) -> (UInt64, UInt64) {
  let low = ((r.unit + 23).max(-126) + 127).to_uint64() << 23
  let high = if r.top >= 128 {
    0x7f7fffffUL
  } else {
    (r.top + 127).to_uint64() << 23
  }
  (low, high - low)
}

///|
/// Allocate the available exponent range once. A literal cannot use
/// more of it. The two operands can reach their limits together.
fn Binary32::product_inputs(
  range : Binary32,
  output : Binary32,
  x : Binary32,
  y : Binary32,
  fixed_x : Bool,
  fixed_y : Bool,
  preference~ : Int32 = 0,
) -> (Binary32, Binary32) {
  let ux = range.unit - output.unit
  let tx = output.top - range.top
  let (u, t) = if fixed_x {
    (0, 0)
  } else if fixed_y {
    (ux, tx)
  } else {
    // The same operand can constrain several products, even with
    // opposite operand orders. Spend the extra low bits on the shared
    // value. Neither allocation tightens the original input interval.
    (
      if preference > 0 {
        ux
      } else if preference < 0 {
        0
      } else {
        ux / 2
      },
      tx / 2,
    )
  }
  (
    { unit: x.unit - u, top: x.top + t, },
    { unit: y.unit - (ux - u), top: y.top + (tx - t), },
  )
}

///|
/// Propagate the required quantum and maximum magnitude backwards
/// from each statically proved operation. Constraints from all uses
/// intersect, even across two arms or through a forwarded stack word.
/// Checked results retain their own guards and need no smaller inputs.
fn LeafBuilder::leaf_bounds(
  g : LeafBuilder,
  weighted~ : Bool = false,
) -> Map[Int32, (UInt64, UInt64)]? {
  let inputs = Map([])
  for _, id in g.reals {
    inputs[id] = true
  }
  let products = FixedArray::make(@ir.SLOTS + g.v.nodes.length(), 0)
  if weighted {
    // Compare direct inputs with their peers. Reusing a guard on a
    // computed value must not change which original factor gets slack.
    for i, node in g.v.nodes {
      if node is FloatBinary(FMul, 32, x, y) &&
        inputs.contains(x) &&
        inputs.contains(y) &&
        !(g.checked is Some(checked) && checked.contains(@ir.SLOTS + i)) &&
        g.ranges.get(@ir.SLOTS + i) is Some(r) &&
        r.fits_normal() {
        products[x] += 1
        products[y] += 1
      }
    }
  }
  let needs : Map[Int32, Binary32] = Map([])
  fn require_bound(id : Int32, r : Binary32) -> Bool {
    guard g.ranges.get(id) is Some(proven) &&
      proven.unit >= r.unit &&
      proven.top <= r.top else {
      return false
    }
    needs[id] = match needs.get(id) {
      Some(old) => { unit: r.unit.max(old.unit), top: r.top.min(old.top), }
      None => r
    }
    true
  }
  for i = g.v.nodes.length() - 1; i >= 0; i = i - 1 {
    let id = @ir.SLOTS + i
    guard g.ranges.get(id) is Some(old) &&
      !inputs.contains(id) &&
      !(g.checked is Some(checked) && checked.contains(id)) else {
      continue
    }
    let requested = needs.get(id)
    match g.v.nodes[i] {
      FloatBinary(FAdd | FSub | FMul, 32, a, b) => {
        if !old.fits_normal() {
          guard requested is None else { return None }
          continue
        }
        guard g.ranges.get(a) is Some(x) &&
          g.ranges.get(b) is Some(y) &&
          a >= @ir.SLOTS &&
          b >= @ir.SLOTS &&
          a < id &&
          b < id else {
          return None
        }
        let output = requested.unwrap_or({ unit: -126, top: 127, })
        let mul = g.v.nodes[i] is FloatBinary(FMul, _, _, _)
        let range = x.combine_bounds(y, mul)
        guard range.unit >= output.unit && range.top <= output.top else {
          return None
        }
        let (left, right) : (Binary32, Binary32) = if mul {
          range.product_inputs(
            output,
            x,
            y,
            g.v.nodes[a - @ir.SLOTS] is Literal(_) ||
            (g.checked is Some(c) && c.contains(a)),
            g.v.nodes[b - @ir.SLOTS] is Literal(_) ||
            (g.checked is Some(c) && c.contains(b)),
            preference=products[a] - products[b],
          )
        } else {
          let r : Binary32 = { unit: output.unit, top: output.top - 1, }
          (r, r)
        }
        guard require_bound(a, left) && require_bound(b, right) else {
          return None
        }
      }
      Literal(_) => ()
      node => {
        guard requested is Some(r) else { continue }
        // FABS and FCHS keep both magnitude bounds. Any other
        // unrecognised source retains the original entry proof.
        let (x, y, mask) = match node {
          Bin(And, a, b) => (a, b, 0x7fffffffUL)
          Bin(Xor, a, b) => (a, b, 0x80000000UL)
          _ => return None
        }
        let from = if g.v.constant(y) == Some(mask) {
          x
        } else if g.v.constant(x) == Some(mask) {
          y
        } else {
          return None
        }
        guard from >= @ir.SLOTS && from < id && require_bound(from, r) else {
          return None
        }
      }
    }
  }
  let limits = Map([])
  for id, _ in inputs {
    let bound = needs.get(id).unwrap_or({ unit: -149, top: 128, })
    limits[id] = bound.input_limits()
  }
  Some(limits)
}
