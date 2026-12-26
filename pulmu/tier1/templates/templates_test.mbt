// SPDX-License-Identifier: MIT

///|
test "a template field must fit its slot and preserve the instruction's effects" {
  fn image(body : Bytes) -> @ir.Image {
    @ir.Image::new(b"\x90\x90\x90\x90\x90\x90\x90\x90" + body, 0x1000UL)
  }
  let input = image(b"\x48\xb8\x11\x00\x00\x00\x00\x00\x00\x00\xc3")
  let blocks = @cfg.discover(input, [input.base], paged=true)
  let groups = @templates.templates(blocks, input, force=true).unwrap()
  let (_, pattern) = groups[0].pattern(input, 1).unwrap()
  let scratch = @ir.StepBuffer::new()
  fn bind(code : Bytes) -> @templates.Binding? {
    pattern.bind(image(code), input.base, scratch)
  }
  assert_true(
    bind(b"\x48\xb8\xff\xff\xff\xff\x00\x00\x00\x00\xc3")
    is Some({ values: 0xffffffffUL, .. }),
  )
  // A high bit outside the slot, a different destination, and a
  // truncated instruction all share the lookup prefix.
  assert_true(bind(b"\x48\xb8\x11\x00\x00\x00\x01\x00\x00\x00\xc3") is None)
  assert_true(bind(b"\x48\xb9\x11\x00\x00\x00\x00\x00\x00\x00\xc3") is None)
  assert_true(bind(b"\x48\xb8\x11\x00\x00") is None)
}
