;; SPDX-License-Identifier: MIT
;; A flat, bounded chain over the shared paged entry ABI. On an ordinary
;; compiled hit all operands come from a six-word private link line. Its
;; final word packs a table slot, tier, and accounting flags. No CPU
;; object, host function or register copy participates in the fast path.
(module
  (type $entry (func (param i64 i64 i64 i64 i64) (result i64)))
  (import "adapter" "memory" (memory $guest i64 0 262144 shared))
  (import "engine" "state" (memory $state 1))
  (import "registry" "targets" (table $targets 1 funcref))
  (import "adapter" "epochAddress" (global $epochAddress i64))
  (import "adapter" "trace" (global $trace i32))
  (import "env" "chaining" (global $chaining i32))
  (import "env" "version" (func $version (result i64)))
  (import "env" "mappingEpoch" (func $mappingEpoch (result i64)))
  (import "tier0" "f" (func $tier0 (type $entry)))
  (import "engine" "linkBase" (func $links (result i32)))
  (import "engine" "refill" (func $refill (param i64 i64 i64) (result i32)))
  (import "engine" "selectWarm" (func $selectWarm (param i32) (result i32)))
  (import "engine" "completeWarm" (func $completeWarm (param i64) (result i32)))
  (import "engine" "chargeShort" (func $charge (param i32 i64) (result i32)))
  (import "engine" "retryWarm" (func $retryWarm (param i32 i64) (result i64)))
  (import "engine" "account" (func $account (param i32 i64 i32)))
  (import "engine" "beginSamples" (func $beginSamples))
  (import "engine" "beginBody" (func $begin (param i32 i64)))
  (import "engine" "beginWindow" (func $beginWindow (param i32) (result i32)))
  (import "engine" "finishWindow" (func $finishWindow (param i32 i64 i64 i64 i32)))
  (import "engine" "sampleEdge" (func $sample (param i32 i64 i64 i32 i64)))
  (import "engine" "miss" (func $miss (param i64 i64 i64)))
  (import "engine" "mayEnter" (func $mayEnter (param i64) (result i32)))

  (import "adapter" "exclusive" (global $exclusive (mut i32)))
  (import "adapter" "tagOffset" (global $tagOffset i32))
  (global $leaseTags (export "leaseTags") (mut i32) (i32.const 0))
  ;; 0 off, 1 include move counters, 2 sample execution with private
  ;; translations. Expose the mode so older engines cannot silently
  ;; collect a full move trace when the host requests execution samples.
  (export "dispatchTraceMode" (global $trace))

  ;; After normal code validation one CC byte is a complete block.
  ;; All modes share this body. A wrapping PE32 PC still uses the
  ;; instruction with its ordinary address-size rules.
  (func (export "int3") (type $entry)
      (param $frame i64) (param i64 i64 i64) (param $budget i64) (result i64)
    (if (i64.eqz (local.get $budget)) (then (return (i64.const 0))))
    (i64.store $guest offset=128 (local.get $frame)
      (i64.add (i64.load $guest offset=128 (local.get $frame)) (i64.const 1)))
    (i64.store $guest offset=992 (local.get $frame) (i64.const 11))
    (i64.const 1))

  ;; ProcessExecution holds one mapping reader for this CPU. Converting
  ;; 1 to -2 excludes new readers and writers without waiting for peers.
  ;; An address of zero disables the lease on other embeddings. The
  ;; Windows quantum is 50,000 instructions, including linked prefixes.
  (global $readers (mut i64) (i64.const 0))
  (global $yield (mut i32) (i32.const 0))
  (global $attempts (export "leaseAttempts") (mut i64) (i64.const 0))
  (global $retired (export "leaseRetired") (mut i64) (i64.const 0))
  (global $contended (export "leaseContended") (mut i64) (i64.const 0))
  (global $restarts (export "pollRestarts") (mut i64) (i64.const 0))

  ;; A participant may arrange for all its readers and writers to
  ;; announce contention before sleeping on a CPU-owned mapping.
  (global $announce (mut i32) (i32.const 0))
  (func (export "useMappingLease") (param $word i64) (param $announceWaits i32)
    (global.set $readers (local.get $word))
    (global.set $announce (local.get $announceWaits)))

  (func $beginLease (param $budget i64)
    (if (i64.eqz (global.get $readers)) (then (return)))
    (if (i64.gt_u (local.get $budget) (i64.const 50000)) (then (return)))
    (if (global.get $yield) (then
      (global.set $yield (i32.sub (global.get $yield) (i32.const 1)))
      (return)))
    (if (i32.atomic.load offset=4 (global.get $readers)) (then (return)))
    (if (global.get $trace)
      (then (global.set $attempts (i64.add (global.get $attempts) (i64.const 1)))))
    (if (i32.ne (i32.atomic.load (global.get $readers)) (i32.const 1)) (then (return)))
    (if (i32.eq (i32.atomic.rmw.cmpxchg (global.get $readers)
          (i32.const 1) (i32.const -2)) (i32.const 1))
      (then
        (global.set $exclusive (i32.const 1))
        ;; Only the move trace needs all moves routed through the adapter.
        (if (i32.eqz (i32.and (global.get $trace) (i32.const 1)))
          (then (global.set $leaseTags (global.get $tagOffset)))))))

  ;; Drop the fast path before publishing the reader. A section or
  ;; library call can relinquish the lease in the middle of a chain.
  ;; That CPU finishes the chain using normal synchronized accesses.
  (func $endLease (param $n i64)
    (if (i32.eqz (global.get $exclusive)) (then (return)))
    (global.set $leaseTags (i32.const 0))
    (global.set $exclusive (i32.const 0))
    (if (global.get $trace)
      (then (global.set $retired (i64.add (global.get $retired) (local.get $n)))))
    ;; Publish the reader and inspect contention in one atomic step.
    ;; A waiter arriving later sees the new value in its compareExchange
    ;; or in wait's value check. Outside this protocol always notify.
    (if (i32.and (global.get $announce)
          (i32.ne (i32.atomic.rmw.xchg (global.get $readers) (i32.const 1)) (i32.const -3)))
      (then (return)))
    (if (memory.atomic.notify (global.get $readers) (i32.const -1))
      (then
        ;; Give blocked workers a chance to acquire a reader first.
        (global.set $yield (i32.const 32))
        (if (global.get $trace)
          (then (global.set $contended (i64.add (global.get $contended) (i64.const 1))))))))

  (func (export "releaseMappingLease")
    (call $endLease (i64.const 0)))

  (global $tick (mut i32) (i32.const 4093))
  ;; Keep the minimum work for admission and completion identical.
  (global $minWindow i64 (i64.const 8192))
  ;; A zero-length stop can follow successful entries in this chain.
  ;; Save only the PC of an entry that made no progress.
  (global $empty (mut i64) (i64.const -1))
  (func (export "emptyEntry") (param $pc i64) (result i32)
    (i64.eq (global.get $empty) (local.get $pc)))
  ;; After a nonempty body $next can replace the local PC with -1.
  ;; Keep the owner of that call separate from the committed resume PC.
  (global $previousEntry (mut i64) (i64.const -1))
  (func (export "exitEntry") (result i64)
    (select (global.get $previousEntry) (global.get $empty)
      (i64.eq (global.get $empty) (i64.const -1))))
  (global $lastEpoch (mut i64) (i64.const 0))
  (global $lastMapping (mut i64) (i64.const 0))
  (func (export "resetDispatch")
    (global.set $lastEpoch (i64.const 0))
    (global.set $lastMapping (i64.const 0))
    (global.set $tick (i32.const 4093)))

  ;; Only an embedding with a live, aligned epoch word can change
  ;; code asynchronously. Mapping leases prove private RX pages stable.
  ;; Bound all other paths, including internal JIT loops and Tier 0
  ;; batches, with the same entry budget and ordinary committed exit.
  (func $concurrent (export "sharedEpoch") (result i32)
    (i64.ne (global.get $epochAddress) (i64.const 0)))
  (func $window (export "pollBudget") (param $budget i64) (param $stable i64) (result i64)
    (select (i64.const 64) (local.get $budget)
      (i32.and (call $concurrent)
        (i32.and (i64.eqz (local.get $stable)) (i64.gt_u (local.get $budget) (i64.const 64))))))

  (func $next (export "next") (param $frame i64) (param $epoch i64) (result i64)
    (if (i32.eqz (global.get $chaining)) (then (return (i64.const -1))))
    (if (i64.ne (i64.load $guest offset=992 (local.get $frame)) (i64.const 1))
      (then (return (i64.const -1))))
    (if (i64.ne (local.get $epoch)
          (if (result i64) (i64.eqz (global.get $epochAddress))
            (then (call $version)) (else (i64.atomic.load (global.get $epochAddress)))))
      (then (return (i64.const -1))))
    (i64.load $guest offset=128 (local.get $frame)))

  (func $hash (param $pc i64) (result i32)
    (local $x i32)
    (local.set $x (i32.wrap_i64 (i64.xor (local.get $pc)
      (i64.shr_u (local.get $pc) (i64.const 28)))))
    (i32.and (i32.xor (local.get $x) (i32.shr_u (local.get $x) (i32.const 14))) (i32.const 16383)))

  (func $chain (export "runChain") (param $frame i64) (param $budget i64)
      (param $epoch i64) (param $pc i64) (result i64)
    (local $base i32) (local $slot i32) (local $p i32) (local $id i32)
    (local $left i64) (local $previous i64) (local $mapping i64) (local $n i64)
    (local $limit i32) (local $tick i32) (local $flags i32) (local $slice i64)
    (local $head i64) (local $first i64) (local $own i64) (local $work i64)
    (local $timing i32) (local $visits i32) (local $peer i64) (local $dest i64)
    (if (i64.eqz (local.get $budget)) (then (return (i64.const 0))))
    (if (global.get $trace) (then (call $beginSamples)))
    (if (i64.ne (local.get $epoch) (global.get $lastEpoch))
      (then
        (global.set $lastEpoch (local.get $epoch))
        (global.set $lastMapping (call $mappingEpoch))))
    (local.set $mapping (global.get $lastMapping))
    (local.set $base (call $links))
    (call $beginLease (local.get $budget))
    (local.set $tick (global.get $tick))
    (local.set $left (local.get $budget))
    (local.set $previous (local.get $pc))
    (block $done
      (block $unresolved
        (loop $edge
          ;; Keep successive full-budget calls in a small inner loop.
          ;; A hit that needs accounting leaves it with the same slot
          ;; and descriptor. No second lookup or speculative refill.
          (block $observe
            (block $retired
              (block $slow
                (loop $linked
                  (local.set $slot (call $hash (local.get $pc)))
                  (local.set $p (i32.add (local.get $base) (i32.mul (local.get $slot) (i32.const 48))))
                  (block $ready
                    (block $cold
                      (br_if $cold (i64.ne (i64.load $state (local.get $p)) (local.get $pc)))
                      (br_if $cold (i32.eqz (local.tee $id (i32.load $state offset=40 (local.get $p)))))
                      (br_if $ready (i64.eq (i64.load $state offset=8 (local.get $p)) (local.get $epoch)))
                      (br_if $cold (i64.eqz (local.get $mapping)))
                      (br_if $ready (i64.eq (i64.load $state offset=16 (local.get $p)) (local.get $mapping))))
                    (local.set $id (call $refill (local.get $pc) (local.get $epoch) (local.get $mapping)))
                    (br_if $unresolved (i32.eqz (local.get $id))))
                  (local.set $flags (i32.load8_u $state offset=45 (local.get $p)))
                  (br_if $slow (i32.eqz (i32.and (local.get $flags) (i32.const 32))))
                  (local.set $n (call_indirect $targets (type $entry)
                    (local.get $frame) (i64.load $state offset=24 (local.get $p)) (local.get $epoch)
                    (i64.load $state offset=32 (local.get $p)) (local.get $left) (local.get $id)))
                  ;; Inline the shared-epoch case of $next here. Other
                  ;; embeddings use the ordinary retirement path below.
                  (br_if $retired (i32.eqz (global.get $chaining)))
                  (br_if $retired (i64.eqz (global.get $epochAddress)))
                  (br_if $done (i64.eqz (local.get $n)))
                  (br_if $done (i64.eqz (local.tee $left (i64.sub (local.get $left) (local.get $n)))))
                  (local.set $previous (local.get $pc))
                  (br_if $done (i64.ne (i64.load $guest offset=992 (local.get $frame)) (i64.const 1)))
                  (br_if $done (i64.ne (local.get $epoch) (i64.atomic.load (global.get $epochAddress))))
                  (br_if $done (i64.eq (local.tee $pc (i64.load $guest offset=128 (local.get $frame))) (i64.const -1)))
                  (local.set $tick (i32.sub (local.get $tick) (i32.const 1)))
                  (br_if $linked (local.get $tick))
                  (br $observe)))
              ;; A version-checking JIT body can consume the full quantum
              ;; without implying anything about the next code generation.
              (local.set $slice (call $window (local.get $left)
                (i64.or (i64.load $state offset=16 (local.get $p))
                  (i64.extend_i32_u (i32.and (local.get $flags) (i32.const 16))))))
              (if (i32.ne (local.get $id) (i32.const -1))
                (then
                  ;; One clock pair per uninterrupted span of linked calls.
                  ;; PC identity survives link table collisions. Returning
                  ;; from this chain always drops an unfinished interval.
                  (if (i32.and (local.get $flags) (i32.const 64))
                    (then
                      ;; Hundreds of tiny calls can fit after the last
                      ;; complete window. None can reserve another one.
                      (if (i32.and (i64.eqz (local.get $first))
                            (i64.ge_u (local.get $left) (global.get $minWindow)))
                        (then
                          (if (local.tee $timing (call $beginWindow (local.get $slot)))
                            (then
                              (local.set $visits (i32.const 0))
                              (local.set $head (local.get $pc))
                              (local.set $first (local.get $left))
                              (local.set $own (i64.const 0))))))))
                  (if (i32.and (local.get $flags) (i32.const 4))
                    (then (call $begin (local.get $slot) (local.get $slice))))
                  (local.set $n (call_indirect $targets (type $entry)
                    (local.get $frame) (i64.load $state offset=24 (local.get $p)) (local.get $epoch)
                    (i64.load $state offset=32 (local.get $p)) (local.get $slice) (local.get $id)))
                  ;; A complete loop can return to its public head with
                  ;; too little of the artificial 64-instruction window
                  ;; to enter again. Refill only after progress at that PC.
                  ;; $next still checks the epoch before every re-entry.
                  (if (i32.and (local.get $flags) (i32.const 128))
                    (then
                      (if (i32.and (i64.ne (local.get $slice) (local.get $left))
                            (i64.gt_u (local.get $n) (i64.const 0)))
                        (then
                          (if (i32.and
                                (i64.eq (i64.load $guest offset=992 (local.get $frame)) (i64.const 24))
                                (i64.eq (i64.load $guest offset=128 (local.get $frame)) (local.get $pc)))
                            (then
                              (i64.store $guest offset=992 (local.get $frame) (i64.const 1))
                              (if (global.get $trace)
                                (then (global.set $restarts
                                  (i64.add (global.get $restarts) (i64.const 1)))))))))))
                  (if (i32.and (local.get $flags) (i32.const 64))
                    (then
                      (if (i32.and (i64.ne (local.get $first) (i64.const 0))
                            (i64.eq (local.get $head) (local.get $pc)))
                        (then
                          ;; One quote belongs to a single observed destination.
                          ;; Only the short Tier 1 price trial reads the successor.
                          (if (i32.eq (local.get $timing) (i32.const 2))
                            (then
                              (local.set $dest (i64.load $guest offset=128 (local.get $frame)))
                              (local.set $peer (select (local.get $dest) (i64.const -1)
                                (i32.and
                                  (i32.or (i32.eqz (local.get $visits))
                                    (i64.eq (local.get $peer) (local.get $dest)))
                                  (i32.and (i64.ne (local.get $n) (i64.const 0))
                                    (i64.eq (i64.load $guest offset=992 (local.get $frame)) (i64.const 1))))))
                              (local.set $visits (i32.add (local.get $visits) (i32.const 1)))))
                          (local.set $own (i64.add (local.get $own) (local.get $n)))
                          (local.set $work (i64.add (local.get $n)
                            (i64.sub (local.get $first) (local.get $left))))
                          (if (i64.ge_u (local.get $work) (global.get $minWindow))
                            (then
                              (call $finishWindow (local.get $slot) (local.get $work)
                                (local.get $own) (local.get $peer) (local.get $visits))
                              (local.set $first (i64.const 0))))))))
                  (if (i32.and (local.get $flags) (i32.const 1))
                    (then
                      (block $charged
                        ;; With no active trial or trace, a short call can
                        ;; leave the promotion balance strictly positive.
                        ;; All other cases go through full accounting.
                        (if (i32.and (local.get $flags) (i32.const 8))
                          (then (br_if $charged (call $charge (local.get $slot) (local.get $n)))))
                        (call $account (local.get $slot) (local.get $n)
                          (i32.load $guest offset=992 (local.get $frame)))))))
                (else
                  (if (i32.load $state offset=32 (local.get $p))
                    (then
                      (local.set $n (call $retryWarm (local.get $slot) (local.get $slice))))
                    (else
                      (local.set $limit (call $selectWarm (local.get $slot)))
                      (br_if $unresolved (i32.lt_s (local.get $limit) (i32.const 0)))
                      (local.set $n (call $tier0 (local.get $frame) (i64.load $state offset=24 (local.get $p))
                        (local.get $epoch) (i64.or (i64.extend_i32_u (local.get $limit)) (i64.const 0x100000000))
                        (local.get $slice)))
                      (br_if $unresolved (call $completeWarm (local.get $n)))))))
              ;; Only an artificial budget stop becomes NEXT. A trap,
              ;; promotion or guard on instruction 64 retains its exact exit.
              (if (i64.ne (local.get $slice) (local.get $left))
                (then
                  (if (i32.and (i64.eq (local.get $n) (local.get $slice))
                        (i64.eqz (i64.load $guest offset=992 (local.get $frame))))
                    (then (i64.store $guest offset=992 (local.get $frame) (i64.const 1)))))))
            (br_if $done (i64.eqz (local.get $n)))
            (br_if $done (i64.eqz (local.tee $left (i64.sub (local.get $left) (local.get $n)))))
            (local.set $previous (local.get $pc))
            (local.set $pc (call $next (local.get $frame) (local.get $epoch)))
            (br_if $done (i64.eq (local.get $pc) (i64.const -1)))
            (local.set $tick (i32.sub (local.get $tick) (i32.const 1)))
            (br_if $edge (local.get $tick)))
          ;; Both loops sample only a completed, chainable transition.
          (local.set $tick (i32.const 4093))
          (if (i32.or (global.get $trace)
                (i32.and (i32.load8_u $state offset=45 (local.get $p)) (i32.const 2)))
            (then (call $sample (local.get $slot) (local.get $previous) (local.get $pc)
              (i32.load8_u $state offset=44 (local.get $p)) (local.get $n))))
          (br $edge)))
      (call $miss (local.get $previous) (local.get $pc) (local.get $epoch)))
    (global.set $previousEntry (local.get $previous))
    (global.set $empty (select (local.get $pc) (i64.const -1) (i64.eqz (local.get $n))))
    (call $endLease (i64.sub (local.get $budget) (local.get $left)))
    (global.set $tick (local.get $tick))
    (i64.sub (local.get $budget) (local.get $left)))

  ;; A JS caller without a native prefix can take the same linked
  ;; route. Report a completed slice only if all feedback queues are
  ;; still empty. A zero-progress trap also needs an exact handback.
  (global $prefix (mut i64) (i64.const 0))
  (global $prefixEpoch (mut i64) (i64.const 0))
  (func (export "slicePrefix") (result i64) (global.get $prefix))
  (func (export "sliceEpoch") (result i64) (global.get $prefixEpoch))
  (func (export "runSlice") (param $frame i64) (param $budget i64) (result i32)
    (local $n i64) (local $epoch i64)
    (if (i32.eqz (call $mayEnter (local.get $frame))) (then (return (i32.const 0))))
    (i64.store $guest offset=992 (local.get $frame) (i64.const 0))
    (i64.store $guest offset=1000 (local.get $frame) (i64.const 0))
    (local.set $epoch (call $version))
    (local.set $n (call $chain (local.get $frame) (local.get $budget)
      (local.get $epoch) (i64.load $guest offset=128 (local.get $frame))))
    (if (i32.and (i64.eq (local.get $n) (local.get $budget))
                 (i64.eqz (i64.load $guest offset=992 (local.get $frame))))
      (then (if (call $mayEnter (local.get $frame)) (then (return (i32.const 1))))))
    (global.set $prefix (local.get $n))
    (global.set $prefixEpoch (local.get $epoch))
    (i32.const 2))

  (func (export "runWarm") (param $frame i64) (param $budget i64)
      (param $epoch i64) (param $pc i64) (result i64)
    (if (i32.eqz (call $mayEnter (local.get $frame))) (then (return (i64.const 0))))
    (return_call $chain (local.get $frame) (local.get $budget) (local.get $epoch) (local.get $pc))))
