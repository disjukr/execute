;; SPDX-License-Identifier: MIT
;; Diagnostic predicates for normal binary32 intermediates or zero.
;; No CPU frame, page table, return PC, or simulated x87 stack.
(module
  (memory (export "memory") 1)
  ;; Two independent boxes, each [center.xyz, halfExtent.xyz].
  ;; Return first separating axis in guest order, or -1 for overlap.
  (func (export "separation") (param $a i32) (param $b i32) (result i32)
    (local $axis i32)
    (local.set $axis (i32.const 2))
    (local.set $a (i32.add (local.get $a) (i32.const 8)))
    (local.set $b (i32.add (local.get $b) (i32.const 8)))
    (loop $next
      (if (f32.gt
            (f32.abs (f32.sub (f32.load (local.get $a)) (f32.load (local.get $b))))
            (f32.add (f32.load offset=12 (local.get $a)) (f32.load offset=12 (local.get $b))))
        (then (return (local.get $axis))))
      (if (local.get $axis) (then
        (local.set $a (i32.sub (local.get $a) (i32.const 4)))
        (local.set $b (i32.sub (local.get $b) (i32.const 4)))
        (local.set $axis (i32.sub (local.get $axis) (i32.const 1)))
        (br $next))))
    (i32.const -1))

  (func $dot (param $n i32) (param $v i32) (result f32)
    (f32.add
      (f32.add
        (f32.mul (f32.load offset=4 (local.get $n)) (f32.load offset=4 (local.get $v)))
        (f32.mul (f32.load (local.get $n)) (f32.load (local.get $v))))
      (f32.mul (f32.load offset=8 (local.get $n)) (f32.load offset=8 (local.get $v)))))

  ;; A01, 0x9cc14b. Return the branch and the signed starting distance.
  ;; 0 behind plane, 1 short of plane, 2 continue to bounds checks.
  (func (export "plane") (param $p i32) (param $position i32) (param $motion i32)
      (result i32 f32) (local $distance f32)
    (local.set $distance (f32.add (call $dot (local.get $p) (local.get $position))
                                  (f32.load offset=12 (local.get $p))))
    (if (f32.lt (local.get $distance) (f32.const 0))
      (then (return (i32.const 0) (local.get $distance))))
    (select (i32.const 2) (i32.const 1)
      (f32.ge (f32.neg (call $dot (local.get $p) (local.get $motion))) (local.get $distance)))
    (local.get $distance))

  ;; Projected 2D columns b,c and right hand side r. See triangle.wat.
  ;; -1 outside recorded numerical domain, 0 miss, 1 needs contact handling.
  (func (export "face") (param $bx f32) (param $by f32) (param $cx f32) (param $cy f32)
      (param $rx f32) (param $ry f32) (param $scale f32) (param $edge f64) (result i32)
    (local $det f32) (local $u f32) (local $v f32) (local $limit f32) (local $inv f32)
    (local.set $det (f32.sub (f32.mul (local.get $bx) (local.get $cy)) (f32.mul (local.get $cx) (local.get $by))))
    (local.set $limit (f32.mul (f32.abs (local.get $det)) (local.get $scale)))
    (local.set $u (f32.sub (f32.mul (local.get $rx) (local.get $cy)) (f32.mul (local.get $cx) (local.get $ry))))
    (local.set $v (f32.sub (f32.mul (local.get $bx) (local.get $ry)) (f32.mul (local.get $rx) (local.get $by))))
    (if (i32.or (f32.ge (f32.abs (local.get $u)) (local.get $limit))
                (f32.ge (f32.abs (local.get $v)) (local.get $limit))) (then (return (i32.const -1))))
    (local.set $inv (f32.div (f32.const 1) (local.get $det)))
    (local.set $u (f32.mul (local.get $inv) (local.get $u)))
    (local.set $v (f32.mul (local.get $v) (local.get $inv)))
    (if (f32.lt (f32.min (local.get $u) (local.get $v)) (f32.const 0)) (then (return (i32.const 0))))
    (f64.le (f64.promote_f32 (f32.add (local.get $u) (local.get $v))) (local.get $edge)))

  ;; CCallbackSceneVehicleCarAfterContacts, 0x84c269 and 0x84c2a4.
  ;; Host resolves the collection and supplies each entry in enumeration order.
  (func (export "afterContactsHeader") (param $vehicle i32)
    (memory.copy (i32.add (local.get $vehicle) (i32.const 0x2f8))
                 (i32.add (local.get $vehicle) (i32.const 0x3a0)) (i32.const 168)))
  (func (export "afterContactsEntry") (param $entry i32)
    (memory.copy (i32.add (local.get $entry) (i32.const 0x16c))
                 (i32.add (local.get $entry) (i32.const 0x1d0)) (i32.const 100)))
  ;; ComputeForces, 0x852989. Model the saved locals in a disjoint output buffer.
  (func (export "takeVectors") (param $vehicle i32) (param $out i32)
    (local $src i32)
    (local.set $src (i32.add (local.get $vehicle) (i32.const 0x818)))
    (memory.copy (local.get $out) (local.get $src) (i32.const 24))
    (memory.fill (local.get $src) (i32.const 0) (i32.const 24))))
