;; SPDX-License-Identifier: MIT
;; From one vector return to the next. A hit advances one node, a
;; miss skips a subtree. The measured cycles all test another box.
;; An entry on the CALL block has already advanced the first node.
;; The first vector still consumes the recorded node and stack values.
;; The pointer table, node fields, stack and lookup pages were checked
;; separately on every recorded access. Keep all three PUSH/CALL words
;; visible to the test and keep the next motion vector input dynamic.
(func (export "f") (param i64 i64 i64 i64) (param $budget i64) (result i64)
  (local $sp i32) (local $s i64) (local $index i32) (local $node i32)
  (local $done i64) (local $steps i64)
  ;; An in-flight CALL already has a verified return address in memory.
  (if (i32.and (global.get $atCallee) (i64.eq (i64.load (i64.const 128)) (global.get $callee)))
    (then
      (local.set $done
        (call $vector (i64.const 0) (i64.const 0) (i64.const 0) (i64.const 0) (i64.const 0)))
      (if (i64.ge_u (local.get $done) (local.get $budget)) (then (return (local.get $done))))))
  (local.set $sp (i32.load (i64.const 32)))
  (local.set $s (call $args (i64.extend_i32_u (i32.sub (local.get $sp) (i32.const 28)))))
  (local.set $index (i32.load (i64.const 56)))
  (local.set $node (i32.load (i64.const 48)))
  (loop $again
    (if (i32.and (global.get $atCall) (i64.eq (i64.load (i64.const 128)) (global.get $firstPC)))
      (then (local.set $steps (i64.const 5)))
      (else
        (if (i32.load (i64.const 0))
          (then
            (local.set $index (i32.add (local.get $index) (i32.const 1)))
            (local.set $steps (i64.const 16)))
          (else
            (local.set $index (i32.add (local.get $index)
              (i32.load (call $skip (i64.extend_i32_u (local.get $node))))))
            (local.set $steps (i64.const 17))))
        (if (i32.ge_u (local.get $index)
            (i32.load (call $count (i64.extend_i32_u (i32.add (local.get $sp) (i32.const 36))))))
          (then unreachable))
        (local.set $node (i32.add (i32.shl (local.get $index) (i32.const 5))
          (i32.load (call $nodes (i64.extend_i32_u (i32.add (i32.load (i64.const 24)) (i32.const 36)))))))
        (if (i32.ne (i32.load (call $kind (i64.extend_i32_u (i32.add (local.get $node) (i32.const 28)))))
                    (i32.const -1)) (then unreachable))))
    (i32.store offset=24 (local.get $s) (i32.load (i64.const 40)))
    (i32.store offset=20 (local.get $s) (i32.add (local.get $sp) (i32.const 16)))
    (i32.store offset=16 (local.get $s) (global.get $head))
    (i64.store (i64.const 32) (i64.extend_i32_u (i32.sub (local.get $sp) (i32.const 12))))
    (i64.store (i64.const 8) (i64.extend_i32_u (i32.add (local.get $node) (i32.const 4))))
    (i64.store (i64.const 128) (global.get $callee))
    (local.set $done (i64.add (local.get $done) (i64.add (local.get $steps)
      (call $vector (i64.const 0) (i64.const 0) (i64.const 0) (i64.const 0) (i64.const 0)))))
    (br_if $again (i64.lt_u (local.get $done) (local.get $budget))))
  (i64.store (i64.const 48) (i64.extend_i32_u (local.get $node)))
  (i64.store (i64.const 56) (i64.extend_i32_u (local.get $index)))
  (local.get $done))
