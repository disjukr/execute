;; SPDX-License-Identifier: MIT
;; Snapshot comparison includes all six arithmetic flags, even if the
;; instruction following the chosen window would overwrite them.
(func $sub32 (param $a i32) (param $b i32)
  (local $x i32) (local $r i32)
  (local.set $x (i32.xor (local.get $a) (local.get $b)))
  (local.set $r (i32.sub (local.get $a) (local.get $b)))
  (i64.store (i64.const 136) (i64.extend_i32_u (i32.lt_u (local.get $a) (local.get $b))))
  (i64.store (i64.const 144) (i64.extend_i32_u
    (i32.eqz (i32.and (i32.popcnt (i32.and (local.get $r) (i32.const 255))) (i32.const 1)))))
  (i64.store (i64.const 152) (i64.extend_i32_u
    (i32.and (i32.shr_u (i32.xor (local.get $x) (local.get $r)) (i32.const 4)) (i32.const 1))))
  (i64.store (i64.const 160) (i64.extend_i32_u (i32.eqz (local.get $r))))
  (i64.store (i64.const 168) (i64.extend_i32_u (i32.shr_u (local.get $r) (i32.const 31))))
  (i64.store (i64.const 176) (i64.extend_i32_u (i32.shr_u
    (i32.and (local.get $x) (i32.xor (local.get $r) (local.get $a))) (i32.const 31)))))
