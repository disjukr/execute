// SPDX-License-Identifier: MIT

///|
/// A weighted component may have kept only the early returns of an
/// acyclic leaf. Complete the private proof on the same subscribed
/// code page, without adding any dispatch roots or changing exits in
/// the general body. The only CALL must return to the public head.
fn cycle_callee(
  blocks : Array[@cfg.Block],
  pages : Map[UInt64, @ir.Image],
) -> (Array[@cfg.Block], Int32)? {
  guard !blocks.is_empty() else { return None }
  let head = blocks[0].pc
  let mut target = None
  for b in blocks {
    guard b.steps.last() is Some(op) else { return None }
    if @cfg.call(op) {
      guard target is None &&
        op.next == head &&
        @cfg.fixed_target(op) is Some(pc) else {
        return None
      }
      target = Some(pc)
    }
  }
  guard target is Some(entry) &&
    head >> 12 != entry >> 12 &&
    blocks.any(b => {
      b.pc >> 12 == entry >> 12 &&
      @cfg.two_targets(b) &&
      b.successors.any(next => !blocks.any(k => k.pc == next))
    }) &&
    @trace.called_function(pages, blocks) is Some(body) &&
    pages.get(entry & 0xfffffffffffff000UL) is Some(image) else {
    return None
  }
  // Keep the observed instruction boundaries, including any splits
  // at hot labels. The precise fallback will still exit at a label
  // missing from that graph.
  let extra = body.filter(b => !blocks.any(k => k.pc == b.pc))
  guard !extra.is_empty() && extra.length() + blocks.length() <= 48 else {
    return None
  }
  let (flat, mask, _) = @baseline.prepare_region(
    extra,
    image,
    None,
    flat_data=true,
  )
  let all = blocks.copy()
  for b in flat {
    guard b.steps.last() is Some(last) else { return None }
    // A private RET needs a candidate edge. The lifter still checks
    // its actual stack value against the continuation of this CALL.
    let successors = if @cfg.returns(last) { [head] } else { b.successors }
    all.push({ ..b, root: false, successors, })
  }
  Some((all, mask))
}
