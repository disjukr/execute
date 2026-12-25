// SPDX-License-Identifier: MIT

///|
/// Page lookup for embedders that do not supply their own page table.
/// On a write lookup, mark an executable alias in bit zero. Physical
/// pages are 4 KiB aligned and MISS is distinguished before this flag.
let space : @mmu.Space = @mmu.Space::new()

///|
#export_name("map")
pub fn map_page(va : UInt64, frame : UInt64, permissions : Int32) -> Bool {
  space.map(va, frame, permissions)
}

///|
#export_name("page")
pub fn page(va : UInt64, access : Int32) -> UInt64 {
  let frame = space.page(va, access)
  if frame != @mmu.MISS && (access & @mmu.WRITE) != 0 && space.written(frame) {
    frame | 1UL
  } else {
    frame
  }
}

///|
#export_name("epoch")
pub fn epoch() -> UInt64 {
  space.epoch()
}
