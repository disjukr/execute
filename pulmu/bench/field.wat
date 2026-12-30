;; SPDX-License-Identifier: MIT
;; Read a variable-width unsigned field, ending at the caller's sign
;; branch. Enter through the prologue, the two-channel update, or
;; the inner call block. All guest memory is translated
;; with the same per-access page checks as the other replay controls.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $n i64) (local $sp i64) (local $s i64) (local $bp i64) (local $parent i64)
  (local $table i64) (local $src i64) (local $dst i64) (local $value f32)
  (local $index i64) (local $lane i32) (local $i i32) (local $count i32)
  (local $obj i64) (local $stream i64) (local $p i64) (local $width i32)
  (local $offset i32) (local $end i32) (local $mask i32) (local $shift i32)
  (local $bits i32)
  (local.set $n (i64.const 33))
  (if (global.get $outer)
    (then
      (; field prefix ;)
      (i64.store offset=88 (local.get $s)
        (i64.xor (i64.load (call $word (global.get $cookie))) (local.get $bp)))
      (i64.store offset=48 (local.get $s) (global.get $callerPC))
      (i64.store offset=56 (local.get $s) (local.get $stream))
      (i64.store offset=64 (local.get $s) (local.get $bp))
      (i64.store offset=72 (local.get $s) (i64.load (i64.const (; field saved ;))))
      (i64.store offset=40 (local.get $s) (local.get $obj))
      (i64.store (i64.const 24) (local.get $stream)))
    (else
      (local.set $sp (i64.load (i64.const 32)))
      (local.set $s (call $stack (i64.sub (local.get $sp) (i64.const 48))))
      (local.set $obj (i64.load (i64.const 8)))
      (local.set $stream (i64.load (i64.const 16)))
      (i64.store offset=56 (local.get $s) (i64.load (i64.const 24)))
      (i64.store offset=64 (local.get $s) (i64.load (i64.const 40)))
      (i64.store offset=72 (local.get $s) (i64.load (i64.const 48)))
      (i64.store offset=40 (local.get $s) (i64.load (i64.const 56)))))
  ;; Preserve the real stack and the callee's scratch word.
  (i64.store (i64.const 56) (i64.extend_i32_u (i32.load8_s (call $byte (i64.add (local.get $obj) (i64.const 53))))))
  (local.set $width (i32.load8_s (call $byte (i64.add (local.get $obj) (i64.const 58)))))
  (i64.store (local.get $s) (global.get $returnPC))
  (; field bits ;)
