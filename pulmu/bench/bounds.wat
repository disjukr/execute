;; SPDX-License-Identifier: MIT
;; Repeated bounds transform, segment/box test and tree traversal.
;; Inputs have a checked outer frame and two disjoint argument
;; vectors. A hit may advance one node only in a branch node. Other
;; children and the end of the array are outside this control.
;; Return the updated index, node, owner and total instruction count.
;; The caller can run at either end of the trip. Its actual input is
;; the preceding vector test's guest return value in EAX.
(func $advance (param $s i64) (param $base i32) (param $index i32)
    (param $node i32) (param $done i64) (result i32 i32 i32 i64)
  (local $owner i32)
  (if (i32.load (i64.const 0))
    (then
      (if (i32.load (call $child (i64.extend_i32_u (i32.add (local.get $node) (i32.const 76)))))
        (then unreachable))
      (local.set $index (i32.add (local.get $index) (i32.const 1)))
      (local.set $done (i64.add (local.get $done) (i64.const 56))))
    (else
      (local.set $index (i32.add (local.get $index)
        (i32.load (call $skip (i64.extend_i32_u (local.get $node))))))
      (local.set $done (i64.add (local.get $done) (i64.const 54)))))
  (if (i32.ge_u (local.get $index)
      (i32.load (call $count (i64.extend_i32_u (i32.add (local.get $base) (i32.const 28))))))
    (then unreachable))
  (local.set $owner (i32.load (call $root (i64.extend_i32_u (i32.add (local.get $base) (i32.const 60))))))
  (local.set $node (i32.add (i32.mul (local.get $index) (i32.const 88))
    (i32.load (call $nodes (i64.extend_i32_u (i32.sub (local.get $owner) (i32.const 16)))))))
  (i32.store offset=60 (local.get $s) (i32.add (local.get $base) (i32.const 36)))
  (i32.store offset=56 (local.get $s) (i32.load (i64.const 56)))
  (i32.store offset=52 (local.get $s) (global.get $site))
  (local.get $index) (local.get $node) (local.get $owner) (local.get $done))

(func (export "f") (param i64 i64 i64 i64) (param $budget i64) (result i64)
  (local $base i32) (local $s i64) (local $index i32) (local $node i32)
  (local $a i64) (local $b i64) (local $h f32) (local $d f64)
  (local $box i32) (local $owner i32)
  (local $done i64)
  (local.set $base (i32.sub (i32.load (i64.const 32))
    (select (i32.const 12) (i32.const 0) (global.get $atLatch))))
  (local.set $index (i32.load (i64.const 24)))
  (local.set $node (i32.load (i64.const 48)))
  (local.set $box (i32.load (i64.const 8)))
  (loop $again
    (local.set $s (call $outer (i64.extend_i32_u (i32.sub (local.get $base) (i32.const 52)))))
    (if (global.get $atLatch) (then
      (call $advance (local.get $s) (local.get $base)
        (local.get $index) (local.get $node) (local.get $done))
      (local.set $done)
      (local.set $owner)
      (local.set $node)
      (local.set $index)
      (local.set $box (i32.add (local.get $node) (i32.const 4)))))
    (if (i32.ne (i32.load offset=52 (local.get $s)) (global.get $site)) (then unreachable))
    (; bounds transform ;)
    (if (i32.eqz (global.get $atLatch)) (then
      (call $advance (local.get $s) (local.get $base)
        (local.get $index) (local.get $node) (local.get $done))
      (local.set $done)
      (local.set $owner)
      (local.set $node)
      (local.set $index)
      (local.set $box (i32.add (local.get $node) (i32.const 4)))))
    (br_if $again (i64.lt_u (local.get $done) (local.get $budget))))
  ;; ADD x and SUB -x agree on result and overflow. For both
  ;; nonzero low nibbles invert carry and auxiliary carry.
  (if (global.get $atLatch)
    (then
      (call $sub32 (i32.sub (local.get $base) (i32.const 24)) (i32.const -24)))
    (else
      (call $sub32 (local.get $owner) (i32.const 20))
      (i64.store (i64.const 0) (i64.extend_i32_u (i32.add (local.get $base) (i32.const 36))))))
  (i64.store (i64.const 136) (i64.xor (i64.load (i64.const 136)) (i64.const 1)))
  (i64.store (i64.const 152) (i64.xor (i64.load (i64.const 152)) (i64.const 1)))
  (i64.store (i64.const 8) (i64.extend_i32_u (local.get $box)))
  (i64.store (i64.const 24) (i64.extend_i32_u (local.get $index)))
  (i64.store (i64.const 32) (i64.extend_i32_u (i32.add (local.get $base)
    (select (i32.const 12) (i32.const 0) (global.get $atLatch)))))
  (i64.store (i64.const 48) (i64.extend_i32_u (local.get $node)))
  (i64.store (i64.const 128) (global.get $entry))
  (local.get $done))
