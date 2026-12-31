// SPDX-License-Identifier: MIT

///|
/// FPREM uses truncation, FPREM1 nearest-even. Work on magnitudes so
/// the three quotient bits are independent of the dividend's sign.
/// A partial reduction drops 32..63 exponent bits and leaves C2 set.
fn remainder(a : Value, b : Value, nearest : Bool) -> Evaluated {
  if b.exp == ZERO || a.exp == SPECIAL {
    return Evaluated::new(indefinite(), INVALID)
  }
  if a.exp == ZERO || b.exp == SPECIAL {
    return Evaluated::new(a, 0)
  }
  let delta = a.exp - b.exp
  if delta < 0 {
    if nearest && delta == -1 && a.sig > b.sig {
      return Evaluated::new(
        normalized(!a.neg, a.exp, (b.sig << 1) - a.sig),
        0x200,
      )
    }
    return Evaluated::new(a, 0)
  }
  let steps = if delta < 64 { delta } else { 32 + (delta & 31) }
  let mut q = (a.sig >= b.sig).to_int()
  let mut r = if q != 0 { a.sig - b.sig } else { a.sig }
  for _ in 0..<steps {
    let twice = r << 1
    let bit = r >= TOP || twice >= b.sig
    q = ((q << 1) & 7) | bit.to_int()
    r = if bit { twice - b.sig } else { twice }
  }
  if delta >= 64 {
    return Evaluated::new(normalized(a.neg, a.exp - steps, r), 0x400)
  }
  let other = b.sig - r
  let inc = nearest && (r > other || (r == other && (q & 1) != 0))
  if inc {
    q += 1
  }
  let cc = ((q & 4) << 6) | ((q & 2) << 13) | ((q & 1) << 9)
  Evaluated::new(
    normalized(a.neg != inc, b.exp, if inc { other } else { r }),
    cc,
  )
}
