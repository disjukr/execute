;; SPDX-License-Identifier: MIT
;; One outer call, the complete transform and vector test, both
;; returns and the branch consuming their boolean. The guest
;; pointer arguments and both return words are materialized.
(func (export "f") (param i64 i64 i64 i64 i64) (result i64)
  (local $base i32) (local $s i64) (local $box i32)
  (local $owner i32) (local $node i32) (local $miss i64)
  (local $a i64) (local $b i64) (local $h f32) (local $d f64)
  (local $done i64)
  (local.set $base (i32.sub (i32.load (i64.const 32)) (i32.const 12)))
  (local.set $s (call $outer (i64.extend_i32_u (i32.sub (local.get $base) (i32.const 52)))))
  (local.set $owner (i32.load (call $root (i64.extend_i32_u
    (i32.add (local.get $base) (i32.const 60))))))
  (local.set $node (i32.add (i32.mul (i32.load (i64.const 24)) (i32.const 88))
    (i32.load (call $nodes (i64.extend_i32_u (i32.sub (local.get $owner) (i32.const 16)))))))
  (i32.store offset=60 (local.get $s) (i32.add (local.get $base) (i32.const 36)))
  (i32.store offset=56 (local.get $s) (i32.load (i64.const 56)))
  (i32.store offset=52 (local.get $s) (global.get $site))
  (i64.store (i64.const 48) (i64.extend_i32_u (local.get $node)))
  (local.set $box (i32.add (local.get $node) (i32.const 4)))
  (; bounds transform ;)
  (i64.store (i64.const 32) (i64.extend_i32_u (i32.add (local.get $base) (i32.const 12))))
  (local.set $miss (i64.extend_i32_u (i32.eqz (i32.load (i64.const 0)))))
  (i64.store (i64.const 136) (i64.const 0))
  (i64.store (i64.const 144) (local.get $miss))
  (i64.store (i64.const 152) (i64.const 0))
  (i64.store (i64.const 160) (local.get $miss))
  (i64.store (i64.const 168) (i64.const 0))
  (i64.store (i64.const 176) (i64.const 0))
  (i64.store (i64.const 128) (i64.extend_i32_u
    (i32.add (i32.load offset=52 (local.get $s))
      (select (i32.const 4) (i32.const 8) (i32.wrap_i64 (local.get $miss))))))
  (i64.add (local.get $done) (i64.const 50)))
