// SPDX-License-Identifier: MIT

///|
/// The build binds this single read port to the private profile table.
/// Only the synchronous compiler receives a reader from its CPU.
extern "wasm" fn read_profile(
  root : UInt64,
  pc : UInt64,
  field : Int32,
) -> UInt64 = "profile" "readProfile"

///|
#export_name("configureProcess")
pub fn configure_process(epoch_address : UInt64, cache_offset : Int32) -> Unit {
  process_epoch.val = epoch_address
  translation_tags.val = cache_offset != 0
}

///|
#export_name("observeBranches")
pub fn observe_branches(across : Bool, regroup : Bool) -> Unit {
  let plan = @region.discover(product.entries, read_profile, across~, regroup~)
  session.input_slot = -1
  session.image = plan.image
  product.observed = Some(plan.observed)
  // Discovery can populate this map lazily while opening a neighbor.
  // Explicit hints never override an earlier rejected site.
  if !plan.image.long_mode {
    if product.x87 is Some(hints) {
      for pc, hint in hints {
        plan.x87[pc] = plan.x87.get(pc).unwrap_or(0) | hint
      }
    }
    product.x87 = Some(plan.x87)
  }
  product.neighbor = plan.neighbor
  product.leaf = plan.leaf
  product.continuation = plan.continuation
}

///|
/// Reconstruct only local control flow. An unpredicted destination
/// always exits through the actual PC in the architectural frame.
#export_name("applyBaselineHint")
pub fn apply_baseline_hint(hint : Int32) -> Unit {
  let image = session.image
  let pc = image.base + (hint & 4095).to_uint64()
  if (hint & @ir.X87_HINT) != 0 {
    if product.x87 is None {
      product.x87 = Some(Map([]))
    }
    let table = product.x87.unwrap()
    // Several roots can report a site. Prefer the more conservative class.
    table[pc] = table.get(pc).unwrap_or(0) | hint
  } else if (hint & @profile.INDIRECT_HINT) != 0 {
    image.observe_indirect(image.base + ((hint >> 12) & 4095).to_uint64(), pc)
  } else {
    if product.observed is None {
      product.observed = Some(Map([]))
    }
    let visits = if (hint & @profile.SWEEP_HINT) != 0 { 1 } else { 2 }
    product.observed.unwrap()[pc] = Ref(visits)
  }
}
