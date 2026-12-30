// SPDX-License-Identifier: MIT

///|
test "call inputs and each RET distinguish byte merges from 32-bit definitions" {
  // TEST CL,1 / JZ other / MOV AH,7 / RET
  // other: MOV R8D,1 / ADD R15,R8 / RET
  let image = @ir.Image::new(
    b"\xf6\xc1\x01\x74\x03\xb4\x07\xc3\x41\xb8\x01\x00\x00\x00\x4d\x01\xc7\xc3",
    0UL,
  )
  let (read, exits) = call_liveness(@trace.function_blocks(image, 0UL).unwrap())
  assert_eq(read, 0x8013)
  assert_eq(exits.length(), 2)
  assert_true(exits.contains(0x11))
  assert_true(exits.contains(0x8110))
}

///|
test "entry liveness crosses joins and loops without treating a backedge as a first definition" {
  // TEST ECX,ECX / JZ other / MOV EBX,7 / JMP join
  // other: MOV EBX,9
  // join: ADD EAX,EBX / DEC ECX / JNZ join / RET
  let image = @ir.Image::new(
    b"\x85\xc9\x74\x07\xbb\x07\x00\x00\x00\xeb\x05\xbb\x09\x00\x00\x00\x01\xd8\x49\x75\xfb\xc3",
    0UL,
    long_mode=false,
  )
  let (read, exits) = call_liveness(@trace.function_blocks(image, 0UL).unwrap())
  assert_eq(read, 0x13)
  assert_eq(exits, [0x1b])
  // The incoming EBX is used when one arm skips its definition.
  let arm = @ir.Image::new(
    b"\x85\xc9\x74\x05\xbb\x07\x00\x00\x00\x01\xd8\xc3",
    0UL,
    long_mode=false,
  )
  let (used, changed) = call_liveness(@trace.function_blocks(arm, 0UL).unwrap())
  assert_eq(used, 0x1b)
  assert_eq(changed, [0x19])
}
