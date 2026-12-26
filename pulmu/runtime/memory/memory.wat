;; SPDX-License-Identifier: MIT
;; Checked operands for the general instruction stream. The two pointers
;; live only for the duration of a single instruction, in CPU-private
;; temporary storage. No page service is called with a stripe held.
(module
  (import "adapter" "memory" (memory $guest i64 0 262144 shared))
  (import "engine" "state" (memory $state 1))
  (import "adapter" "cpuPage" (func $page (param i64 i32) (result i64)))
  (import "adapter" "cpuProbe" (func $probe (param i64 i64) (result i64)))
  (import "adapter" "sharing" (global $sharing i32))
  (import "adapter" "exclusive" (global $exclusive (mut i32)))
  (import "env" "lowPages" (global $lowPages i64))
  (global $held (mut i32) (i32.const 0))
  (global $low (mut i64) (i64.const 0))
  (global $high (mut i64) (i64.const 0))

  ;; Only a hit proves this translation belongs to the process. A page
  ;; returned by the service can also be an ordinary shared section.
  (func $mapping (param $frame i64) (param $va i64) (param $access i32) (result i64 i64)
    (local $p i64)
    (local.set $p (call $probe (local.get $frame)
      (i64.or (i64.and (local.get $va) (i64.const -4096)) (i64.extend_i32_u (local.get $access)))))
    (if (i64.ne (local.get $p) (i64.const -1))
      (then (return (local.get $p) (i64.extend_i32_u (i32.and (global.get $exclusive)
        (i64.eqz (i64.and (local.get $p) (i64.const 4095))))))))
    (call $page (local.get $va) (local.get $access))
    (i64.const 0))

  (func $fault (param $frame i64) (param $va i64) (param $code i32) (result i32)
    (i64.store $guest offset=1000 (local.get $frame) (local.get $va))
    (local.get $code))

  ;; flags bit 0 selects a write, bit 1 requires natural alignment.
  ;; A successful write to an executable alias returns 9. The instruction
  ;; commits before the next fetch, unless another check faults.
  (func (export "operandCheck") (param $frame i64) (param $va i64)
      (param $width i32) (param $flags i32) (param $out i32) (result i32)
    (local $end i64) (local $first i64) (local $last i64) (local $access i32)
    (local $mask i64) (local $err i32) (local $private i64)
    (local.set $mask (i64.extend_i32_u (i32.sub (local.get $width) (i32.const 1))))
    (if (i32.and (local.get $flags) (i32.const 2))
      (then
        (if (i64.ne (i64.and (local.get $va) (local.get $mask)) (i64.const 0))
          (then (return (call $fault (local.get $frame) (local.get $va) (i32.const 6)))))))
    ;; The index exposes resident private RW pages, excluding executable
    ;; aliases and clean write-watch entries. The low bit of the aligned
    ;; last page is free in this two-word, instruction-local record.
    (block $ordinary
      (br_if $ordinary (i64.eqz (global.get $lowPages)))
      (br_if $ordinary (i32.eqz (global.get $exclusive)))
      (br_if $ordinary (i64.gt_u
        (i64.add (i64.and (local.get $va) (i64.const 0xffffffff00000fff)) (local.get $mask))
        (i64.const 4095)))
      (local.set $first (i64.load32_u $guest (i64.add (global.get $lowPages)
        (i64.and (i64.shr_u (local.get $va) (i64.const 10)) (i64.const -4)))))
      (br_if $ordinary (i64.eqz (local.get $first)))
      (local.set $first (i64.shl (local.get $first) (i64.const 12)))
      (i64.store $state (local.get $out) (i64.or (local.get $first)
        (i64.and (local.get $va) (i64.const 4095))))
      (i64.store $state offset=8 (local.get $out) (i64.or (local.get $first) (i64.const 1)))
      (return (i32.const 0)))
    (local.set $access (i32.add (i32.const 1) (i32.and (local.get $flags) (i32.const 1))))
    (local.set $err (i32.add (i32.const 6) (local.get $access)))
    (local.set $end (i64.add (local.get $va) (local.get $mask)))
    (if (i64.lt_u (local.get $end) (local.get $va))
      (then (return (call $fault (local.get $frame) (local.get $va) (local.get $err)))))
    (call $mapping (local.get $frame) (local.get $va) (local.get $access))
    (local.set $private)
    (local.set $first)
    (if (i64.eq (local.get $first) (i64.const -1))
      (then (return (call $fault (local.get $frame) (local.get $va) (local.get $err)))))
    (local.set $last (local.get $first))
    (local.set $end (i64.and (local.get $end) (i64.const -4096)))
    (if (i64.gt_u (local.get $end) (local.get $va))
      (then
        ;; Both translations must qualify before either can skip a stripe.
        (call $mapping (local.get $frame) (local.get $end) (local.get $access))
        (local.get $private)
        i64.and
        (local.set $private)
        (local.set $last)
        (if (i64.eq (local.get $last) (i64.const -1))
          (then (return (call $fault (local.get $frame) (local.get $end) (local.get $err)))))))
    (i64.store $state (local.get $out) (i64.or (i64.and (local.get $first) (i64.const -4096))
      (i64.and (local.get $va) (i64.const 4095))))
    (i64.store $state offset=8 (local.get $out)
      (i64.or (i64.and (local.get $last) (i64.const -4096)) (local.get $private)))
    (select (i32.const 9) (i32.const 0)
      (i32.and (i32.and (local.get $flags) (i32.const 1))
        (i32.wrap_i64 (i64.or (local.get $first) (local.get $last))))))

  ;; Hash physical pages so that aliases always take the same stripe.
  ;; The low six bits of the mask are zero.
  (func $stripe (param $frame i64) (param $p i64) (result i64)
    (i64.add (i64.load $guest offset=1008 (local.get $frame))
      (i64.and (i64.load $guest offset=1016 (local.get $frame))
        (i64.xor (i64.shr_u (local.get $p) (i64.const 6))
                 (i64.shr_u (local.get $p) (i64.const 14))))))

  (func $take (param $p i64)
    (local $generation i64)
    (if (i32.eq (global.get $sharing) (i32.const 2))
      (then
        (loop $wait64
          (local.set $generation (i64.atomic.load (local.get $p)))
          (br_if $wait64 (i32.and (i32.wrap_i64 (local.get $generation)) (i32.const 1)))
          (br_if $wait64 (i64.ne (i64.atomic.rmw.cmpxchg
            (local.get $p) (local.get $generation) (i64.or (local.get $generation) (i64.const 1)))
            (local.get $generation)))))
      (else
        (loop $wait32
          (br_if $wait32 (i32.atomic.load (local.get $p)))
          (br_if $wait32 (i32.atomic.rmw.cmpxchg
            (local.get $p) (i32.const 0) (i32.const 1)))))))

  (func $drop (param $p i64)
    (local $next i64)
    (if (i32.eq (global.get $sharing) (i32.const 2))
      (then
        ;; Saturation permanently disables optimistic snapshots.
        (local.set $next (i64.add (i64.atomic.load (local.get $p)) (i64.const 1)))
        (i64.atomic.store (local.get $p)
          (select (i64.const -2) (local.get $next) (i64.eqz (local.get $next)))))
      (else (i32.atomic.store (local.get $p) (i32.const 0)))))

  (func $acquire (param $frame i64) (param $p i64) (param $last i64)
    (local $a i64) (local $b i64)
    (if (i32.or (global.get $held) (i32.eqz (global.get $sharing))) (then return))
    (local.set $a (call $stripe (local.get $frame) (local.get $p)))
    (local.set $b (call $stripe (local.get $frame) (local.get $last)))
    (global.set $low (select (local.get $a) (local.get $b) (i64.lt_u (local.get $a) (local.get $b))))
    (call $take (global.get $low))
    (if (i64.ne (local.get $a) (local.get $b))
      (then
        (global.set $high (select (local.get $a) (local.get $b) (i64.gt_u (local.get $a) (local.get $b))))
        (call $take (global.get $high)))
      (else (global.set $high (i64.const 0))))
    (global.set $held (i32.const 1)))

  (func $release (export "operandRelease")
    (if (global.get $held)
      (then
        (if (i64.ne (global.get $high) (i64.const 0)) (then (call $drop (global.get $high))))
        (call $drop (global.get $low))
        (global.set $held (i32.const 0)))))

  ;; A checked operand can name two nonadjacent backing pages. Use
  ;; unaligned native accesses for a complete word on either page.
  (func $pieces (param $p i64) (param $last i64) (param $off i32)
      (param $size i32) (param $write i32) (param $v i64) (result i64)
    (local $start i32) (local $ptr i64) (local $shift i64)
    (local.set $start (i32.add (i32.and (i32.wrap_i64 (local.get $p)) (i32.const 4095)) (local.get $off)))
    (local.set $ptr (i64.add (local.get $p) (i64.extend_i32_u (local.get $off))))
    (if (i32.ge_u (local.get $start) (i32.const 4096))
      (then
        (local.set $start (i32.sub (local.get $start) (i32.const 4096)))
        (local.set $ptr (i64.add (local.get $last) (i64.extend_i32_u (local.get $start))))))
    (if (i32.le_u (i32.add (local.get $start) (local.get $size)) (i32.const 4096))
      (then
        (if (local.get $write)
          (then
            (if (i32.eq (local.get $size) (i32.const 8))
              (then (i64.store $guest align=1 (local.get $ptr) (local.get $v)) (return (i64.const 0))))
            (if (i32.eq (local.get $size) (i32.const 4))
              (then (i64.store32 $guest align=1 (local.get $ptr) (local.get $v)) (return (i64.const 0))))
            (if (i32.eq (local.get $size) (i32.const 2))
              (then (i64.store16 $guest align=1 (local.get $ptr) (local.get $v)) (return (i64.const 0))))
            (if (i32.eq (local.get $size) (i32.const 1))
              (then (i64.store8 $guest (local.get $ptr) (local.get $v)) (return (i64.const 0)))))
          (else
            (if (i32.eq (local.get $size) (i32.const 8))
              (then (return (i64.load $guest align=1 (local.get $ptr)))))
            (if (i32.eq (local.get $size) (i32.const 4))
              (then (return (i64.load32_u $guest align=1 (local.get $ptr)))))
            (if (i32.eq (local.get $size) (i32.const 2))
              (then (return (i64.load16_u $guest align=1 (local.get $ptr)))))
            (if (i32.eq (local.get $size) (i32.const 1))
              (then (return (i64.load8_u $guest (local.get $ptr)))))))))
    (loop $each
      (if (i32.eq (local.get $start) (i32.const 4096))
        (then (local.set $ptr (local.get $last))))
      (if (local.get $write)
        (then (i64.store8 $guest (local.get $ptr) (i64.shr_u (local.get $v) (local.get $shift))))
        (else (local.set $v (i64.or (local.get $v)
          (i64.shl (i64.load8_u $guest (local.get $ptr)) (local.get $shift))))))
      (local.set $ptr (i64.add (local.get $ptr) (i64.const 1)))
      (local.set $shift (i64.add (local.get $shift) (i64.const 8)))
      (local.set $start (i32.add (local.get $start) (i32.const 1)))
      (br_if $each (local.tee $size (i32.sub (local.get $size) (i32.const 1)))))
    (local.get $v))

  ;; A split scalar move may finish without giving up the compiled
  ;; region when both translations are already covered by this CPU's
  ;; exclusive mapping lease. Never call a service between the probes.
  ;; A miss returns the ordinary replay request without changing memory.
  (func (export "cachedSplit") (param $frame i64) (param $va i64)
      (param $data i64) (param $width i32) (param $write i32) (result i64 i64)
    (local $page i64) (local $first i64) (local $last i64) (local $access i64)
    (block $miss
      (br_if $miss (i32.eqz (global.get $exclusive)))
      (local.set $page (i64.and (local.get $va) (i64.const -4096)))
      (br_if $miss (i64.eq (local.get $page) (i64.const -4096)))
      (local.set $access (i64.add (i64.const 1) (i64.extend_i32_u (local.get $write))))
      (local.set $first (call $probe (local.get $frame)
        (i64.or (local.get $page) (local.get $access))))
      (br_if $miss (i64.eq (local.get $first) (i64.const -1)))
      (local.set $last (call $probe (local.get $frame)
        (i64.or (i64.add (local.get $page) (i64.const 4096)) (local.get $access))))
      (br_if $miss (i64.eq (local.get $last) (i64.const -1)))
      ;; Executable aliases require the synchronized write path.
      (br_if $miss (i32.and (local.get $write)
        (i32.wrap_i64 (i64.or (local.get $first) (local.get $last)))))
      (local.set $data (call $pieces
        (i64.or (i64.and (local.get $first) (i64.const -4096))
                (i64.and (local.get $va) (i64.const 4095)))
        (i64.and (local.get $last) (i64.const -4096))
        (i32.const 0) (local.get $width) (local.get $write)
        (select (local.get $data) (i64.const 0) (local.get $write))))
      (return (select (i64.const 0) (local.get $data) (local.get $write)) (i64.const 0)))
    (i64.load $guest offset=128 (local.get $frame))
    (i64.const 26))

  (func (export "operandRead") (param $frame i64) (param $slot i32)
      (param $off i32) (param $size i32) (param $locked i32) (result i64)
    (local $p i64) (local $last i64) (local $s i64) (local $before i64) (local $v i64)
    (local.set $p (i64.load $state (local.get $slot)))
    (local.set $last (i64.load $state offset=8 (local.get $slot)))
    ;; A different operand may have visited a page service since check.
    (if (i32.and (i32.wrap_i64 (local.get $last)) (i32.const 1))
      (then
        (local.set $last (i64.and (local.get $last) (i64.const -4096)))
        ;; Bit zero is a guest LOCK. Bit one only asks to keep a
        ;; shared stripe until the following ordinary store.
        (if (i32.and (global.get $exclusive)
              (i32.eqz (i32.and (local.get $locked) (i32.const 1))))
          (then (return_call $pieces (local.get $p) (local.get $last)
            (local.get $off) (local.get $size) (i32.const 0) (i64.const 0))))))
    (block $exclusive
      (br_if $exclusive (local.get $locked))
      (br_if $exclusive (i32.ne (global.get $sharing) (i32.const 2)))
      (br_if $exclusive (i32.gt_u (i32.add (i32.and (i32.wrap_i64 (local.get $p)) (i32.const 4095))
        (i32.add (local.get $off) (local.get $size))) (i32.const 4096)))
      (local.set $s (call $stripe (local.get $frame) (local.get $p)))
      (local.set $before (i64.atomic.load (local.get $s)))
      (br_if $exclusive (i32.and (i32.wrap_i64 (local.get $before)) (i32.const 1)))
      (br_if $exclusive (i64.eq (local.get $before) (i64.const -2)))
      (local.set $v (call $pieces (local.get $p) (local.get $last)
        (local.get $off) (local.get $size) (i32.const 0) (i64.const 0)))
      (if (i64.eq (local.get $before) (i64.atomic.load (local.get $s)))
        (then (return (local.get $v)))))
    (call $acquire (local.get $frame) (local.get $p) (local.get $last))
    (call $pieces (local.get $p) (local.get $last)
      (local.get $off) (local.get $size) (i32.const 0) (i64.const 0))
    (if (i32.eqz (local.get $locked)) (then (call $release))))

  (func (export "operandWrite") (param $frame i64) (param $slot i32)
      (param $off i32) (param $size i32) (param $locked i32) (param $v i64)
    (local $p i64) (local $last i64)
    (local.set $p (i64.load $state (local.get $slot)))
    (local.set $last (i64.load $state offset=8 (local.get $slot)))
    (if (i32.and (i32.wrap_i64 (local.get $last)) (i32.const 1))
      (then
        (local.set $last (i64.and (local.get $last) (i64.const -4096)))
        (if (i32.and (global.get $exclusive) (i32.eqz (i32.or (global.get $held) (local.get $locked))))
          (then
            (drop (call $pieces (local.get $p) (local.get $last)
              (local.get $off) (local.get $size) (i32.const 1) (local.get $v)))
            (return)))))
    (call $acquire (local.get $frame) (local.get $p) (local.get $last))
    (drop (call $pieces (local.get $p) (local.get $last)
      (local.get $off) (local.get $size) (i32.const 1) (local.get $v)))
    (if (i32.eqz (local.get $locked)) (then (call $release)))))
