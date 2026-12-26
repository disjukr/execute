;; SPDX-License-Identifier: MIT
;; Small scalar operations shared by the planner and dispatcher. The
;; caller owns the frame for the duration of a CPU slice.
(module
  (import "adapter" "memory" (memory $guest i64 0 262144 shared))
  (import "adapter" "sharing" (global $sharing i32))
  (import "adapter" "tagOffset" (global $tags i32))
  (func (export "canLease") (result i32)
    (i32.and (i32.eq (global.get $sharing) (i32.const 2))
      (i32.ne (global.get $tags) (i32.const 0))))
  (func $slot (param $frame i64) (param $i i32) (result i64)
    (i64.add (local.get $frame) (i64.shl (i64.extend_i32_u (local.get $i)) (i64.const 3))))
  (func (export "readSlot") (param $frame i64) (param $i i32) (result i64)
    (i64.load (call $slot (local.get $frame) (local.get $i))))
  (func (export "writeSlot") (param $frame i64) (param $i i32) (param $value i64)
    (i64.store (call $slot (local.get $frame) (local.get $i)) (local.get $value))))
