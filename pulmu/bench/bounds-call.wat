;; SPDX-License-Identifier: MIT
;; Public transform entry through ADD ESP, 24 and RET 8. The next
;; traversal is outside this interval. Read the actual guest return.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $base i32) (local $s i64) (local $box i32)
  (local $a i64) (local $b i64) (local $h f32) (local $d f64)
  (local $done i64)
  (local.set $base (i32.load (i64.const 32)))
  (local.set $box (i32.load (i64.const 8)))
  (local.set $s (call $outer (i64.extend_i32_u (i32.sub (local.get $base) (i32.const 52)))))
  (; bounds transform ;)
  ;; Invert the carry and auxiliary carry of SUB -24 for ADD 24.
  (call $sub32 (i32.sub (local.get $base) (i32.const 24)) (i32.const -24))
  (i64.store (i64.const 136) (i64.xor (i64.load (i64.const 136)) (i64.const 1)))
  (i64.store (i64.const 152) (i64.xor (i64.load (i64.const 152)) (i64.const 1)))
  (i64.store (i64.const 32) (i64.extend_i32_u (i32.add (local.get $base) (i32.const 12))))
  (i64.store (i64.const 128) (i64.load32_u offset=52 (local.get $s)))
  (i64.add (local.get $done) (i64.const 38)))
