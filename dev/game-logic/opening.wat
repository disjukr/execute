;; SPDX-License-Identifier: MIT
;; Analysis of the first menu path. Caller supplies the original level0 bytes,
;; button releases between accepted submits and coroutine wakeups.
(module
  (memory (export "memory") 2)
  ;; Move past a length-prefixed, four-byte-aligned Int32 array.
  (func $skip (param $p i32) (result i32)
    (i32.add (i32.add (local.get $p) (i32.const 4))
      (i32.shl (i32.load (local.get $p)) (i32.const 2))))
  ;; Return the next serialized element and address of its outcome array.
  (func $element (param $p i32) (result i32 i32)
    (local $achiev i32) (local $answers i32)
    ;; success, name, newChara, newSprite, animationTime occupy 44 bytes.
    (local.set $achiev (i32.add (call $skip (local.get $p)) (i32.const 44)))
    (local.set $answers (call $skip (i32.add (local.get $achiev)
      (i32.and (i32.add (i32.load (local.get $achiev)) (i32.const 7)) (i32.const -4)))))
    (call $skip (local.get $answers)) (local.get $answers))
  ;; GoalSprite.Dialogue + Update. Result is a dialogue index, -1 for the
  ;; next scene, -2 for widget, -3 for quit, -4 outside this menu path.
  (func $submit (export "submit") (param $index i32) (param $choice i32) (result i32)
    (local $p i32) (local $answers i32) (local $action i32) (local $menu i32)
    (if (i32.ge_u (local.get $index) (i32.load (i32.const 47088)))
      (then (return (i32.const -4))))
    (local.set $p (i32.const 47092))
    (block $ready (loop $find
      (br_if $ready (i32.eqz (local.get $index)))
      (call $element (local.get $p)) drop local.set $p
      (local.set $index (i32.sub (local.get $index) (i32.const 1)))
      (br $find)))
    (local.set $menu (i32.eq (i32.load offset=4 (local.get $p)) (i32.const -1)))
    (call $element (local.get $p)) local.set $answers drop
    (if (i32.eqz (local.get $menu)) (then (local.set $choice (i32.const 0))))
    (if (i32.ge_u (local.get $choice) (i32.load (local.get $answers)))
      (then (return (i32.const -4))))
    (local.set $action (i32.load offset=4 (i32.add (local.get $answers)
      (i32.shl (local.get $choice) (i32.const 2)))))
    (if (i32.lt_u (local.get $action) (i32.const 100)) (then (return (local.get $action))))
    (if (i32.eq (local.get $action) (i32.const 101))
      (then (return (select (i32.const -2) (i32.const -1) (local.get $menu)))))
    (select (i32.const -3) (i32.const -4) (i32.eq (local.get $action) (i32.const 103))))
  ;; First-run route under repeated accepted Submit events, initial selection 0.
  ;; The output buffer starts above the original scene bytes.
  (func (export "opening") (param $start i32) (param $choice i32) (result i32 i32)
    (local $n i32)
    (loop $advance
      (i32.store (i32.add (i32.const 65536) (i32.mul (local.get $n) (i32.const 4))) (local.get $start))
      (local.set $n (i32.add (local.get $n) (i32.const 1)))
      (local.set $start (call $submit (local.get $start) (local.get $choice)))
      (br_if $advance (i32.and (i32.ge_s (local.get $start) (i32.const 0))
                               (i32.lt_u (local.get $n) (i32.const 32)))))
    (local.get $start) (local.get $n))
  ;; Player.Starter after the 0.5s wait. Return inMenu and playerTurn.
  (func (export "starter") (param $cutscene i32) (result i32 i32)
    (i32.const 0) (i32.eqz (local.get $cutscene)))

  ;; UnityPlayer eeb77a -> eeb790 -> ee7830 -> eeb7ba.
  ;; Packed buffers: left, right, interleaved input, bit data.
  (func (export "channels") (param $n i32) (param $offset i32) (param $width i32) (result i32)
    (local $i i32) (local $x i32) (local $bits i32)
    (loop $pair
      (local.set $x (i32.shl (local.get $i) (i32.const 1)))
      (f32.store (local.get $i) (f32.add (f32.load (local.get $i)) (f32.load offset=16 (local.get $x))))
      (f32.store offset=8 (local.get $i)
        (f32.add (f32.load offset=8 (local.get $i)) (f32.load offset=20 (local.get $x))))
      (local.set $i (i32.add (local.get $i) (i32.const 4)))
      (br_if $pair (i32.lt_u (local.get $i) (i32.shl (local.get $n) (i32.const 1)))))
    (local.set $bits (i32.load8_u (i32.const 32)))
    (if (i32.gt_u (i32.add (local.get $offset) (local.get $width)) (i32.const 8))
      (then (local.set $bits (i32.load16_u (i32.const 32)))))
    (i32.and (i32.shr_u (local.get $bits) (local.get $offset))
      (i32.sub (i32.shl (i32.const 1) (local.get $width)) (i32.const 1))))
  ;; UnityPlayer small-copy paths, 0x12a5f70. Relative scratch offsets.
  (func (export "copy") (param $dst i32) (param $src i32) (param $size i32)
    (memory.copy (local.get $dst) (local.get $src) (local.get $size)))
  ;; Search a sequence of 40-byte records. Return first matching index or count.
  (func (export "scan") (param $n i32) (param $key i64) (result i32) (local $i i32)
    (block $done (loop $next
      (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
      (br_if $done (i64.eq (i64.load offset=24 (i32.mul (local.get $i) (i32.const 40))) (local.get $key)))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br $next)))
    (local.get $i)))
