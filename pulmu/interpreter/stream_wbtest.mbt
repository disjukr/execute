// SPDX-License-Identifier: MIT

///|
test "a frame stream keeps the same work and promotion data without retaining replay actions" {
  let base = 0x140001000UL
  for
    code in [
      b"\x48\x8b\x03\x48\x85\xc0\x75\xf8", b"\x01\xd0\xff\xc9\x75\xfa", b"\x48\x0f\xaf\xc1\x75\xfa",
      b"\x48\x8b\x03\x48\x8b\x4b\x08\xc3",
    ] {
    let stream = Stream::new()
    let runs = []
    for profile in [true, false] {
      let image = @ir.Image::new(code, base)
      let warm = WarmPage::new(image, Map([]))
      let tape = stream.decode(image, base, true)
      assert_true(warm.record(base, Ref(32), true, tape=Some(tape), profile~))
      let run = warm.at(base).unwrap()
      assert_eq(!run.steps.is_empty(), profile)
      runs.push(run)
    }
    assert_eq(runs[0].work, runs[1].work)
    assert_eq(runs[0].size, runs[1].size)
    assert_eq(runs[0].tape.unwrap().words, runs[1].tape.unwrap().words)
    assert_eq(runs[0].repeat is None, runs[1].repeat is None)
  }
}
