;; SPDX-License-Identifier: MIT
;; Public entry after CALL, through the actual RET. The saved return
;; address is input data and the caller's branch has not executed.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $n i64) (local $sp i64) (local $s i64)
  (local $stream i64) (local $p i64) (local $width i32)
  (local $offset i32) (local $end i32) (local $mask i32) (local $shift i32)
  (local $bits i32)
  (local.set $n (i64.const 20))
  (local.set $sp (i64.load (i64.const 32)))
  (local.set $s (call $stack (local.get $sp)))
  (local.set $stream (i64.load (i64.const 8)))
  (local.set $width (i32.load (i64.const 16)))
  (; field bits ;)
