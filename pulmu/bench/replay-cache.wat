;; SPDX-License-Identifier: MIT
;; Replay the data side of pulmu_page in Wasm. The imported page service
;; still decides faults, executable aliases and code epochs. The recording
;; only tells us which of its successful results may fill the CPU cache.
(module
  (import "env" "memory" (memory i64 0 262144 shared))
  (import "env" "lookup" (func $lookup (param i64 i32) (result i64)))
  (import "env" "tags" (global $tags i64))
  (import "env" "locks" (global $locks i64))

  ;; A recording has at most 256 distinct mappings. Store the nonzero
  ;; page | rights words in 512 slots, above the CPU and lock storage.
  (func $find (param $va i64) (result i64)
    (local $offset i64) (local $tag i64)
    (local.set $offset (i64.shr_u (local.get $va) (i64.const 9)))
    (loop $next
      (local.set $offset (i64.and (local.get $offset) (i64.const 4088)))
      (local.set $tag (i64.load offset=24576 (local.get $offset)))
      (if (i32.or (i64.eqz (local.get $tag))
            (i64.eq (i64.and (local.get $tag) (i64.const -4096)) (local.get $va)))
        (then (return (local.get $offset))))
      (local.set $offset (i64.add (local.get $offset) (i64.const 8)))
      (br $next))
    unreachable)

  (func (export "allow") (param $base i64) (param $rights i64)
    (i64.store offset=24576 (call $find (local.get $base))
      (i64.or (local.get $base) (local.get $rights))))

  (func (export "page") (param $va i64) (param $access i32) (result i64)
    (local $base i64) (local $slot i64) (local $tag i64) (local $host i64)
    (if (i32.gt_u (i32.sub (local.get $access) (i32.const 1)) (i32.const 1))
      (then (return_call $lookup (local.get $va) (local.get $access))))
    (local.set $base (i64.and (local.get $va) (i64.const -4096)))
    (local.set $slot (i64.add (global.get $tags)
      (i64.and (i64.const 504) (i64.xor (i64.shr_u (local.get $va) (i64.const 9))
        (i64.shr_u (local.get $va) (i64.const 15))))))
    (local.set $tag (i64.or (local.get $base) (i64.extend_i32_u (local.get $access))))
    (if (i64.eq (i64.and (i64.load (local.get $slot))
          (i64.or (local.get $tag) (i64.const -4))) (local.get $tag))
      (then (return (i64.load offset=512 (local.get $slot)))))
    (local.set $host (call $lookup (local.get $va) (local.get $access)))
    (if (i64.eq (local.get $host) (i64.const -1)) (then (return (local.get $host))))
    (local.set $tag (i64.load offset=24576 (call $find (local.get $base))))
    (if (i32.and (i32.wrap_i64 (local.get $tag)) (local.get $access))
      (then
        (i64.store offset=512 (local.get $slot) (local.get $host))
        (i64.store offset=1024 (local.get $slot)
          (i64.add (global.get $locks) (i64.and (i64.const 16320)
            (i64.xor (i64.shr_u (local.get $host) (i64.const 6))
                     (i64.shr_u (local.get $host) (i64.const 14))))))
        (i64.store (local.get $slot) (local.get $tag))))
    (local.get $host)))
