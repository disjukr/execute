// SPDX-License-Identifier: MIT

///|
test "many overlapping starts recycle only prepared actions" {
  let base = 0x100001000UL
  let bytes : Array[Byte] = Array::make(4096, 0x90)
  let image = @ir.Image::new(Bytes::from_array(bytes[:]), base)
  let visits = Map([])
  let page = WarmPage::new(image, visits)
  for offset in 0..<4096 {
    ignore(image.fetch(base + offset.to_uint64(), true))
  }
  // Preparing all suffixes independently would retain millions of
  // actions. Even eviction of a full group must preserve the image,
  // the identity of the entry counter and readiness for promotion.
  for k in 0..<64 {
    let offset = (k * 127) & 4095
    let pc = base + offset.to_uint64()
    let cell = Ref(k + 5)
    visits[pc] = cell
    assert_true(page.record(pc, cell, false))
    let run = page.groups[offset >> 7].unwrap()[offset & 127].unwrap()
    assert_true(physical_equal(run.visits, cell))
    assert_eq(run.size, (4096 - offset).to_uint64())
    assert_true(page.retained <= 4096 && page.retained >= run.size.to_int())
    assert_eq(image.cached(), 4096)
  }
  assert_eq(visits[base].val, 5)
  assert_true(page.record(base, visits[base], false))
  assert_eq(page.retained, 4096)
  page.discard(base)
  page.discard(base)
  assert_eq(page.retained, 0)
  assert_eq(visits.length(), 64)
  assert_eq(image.cached(), 4096)
}
