/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private to one worker. Registration happens between CPU slices. The
 * browser owns the funcrefs, the guest never receives these addresses. */
enum pulmu_kind { PULMU_BASE, PULMU_INLINE, PULMU_PACK, PULMU_TIER2, PULMU_CANDIDATE, PULMU_JUMP, PULMU_CALL };
struct pulmu_window {
    uint64_t retired, successor, sampled;
    double elapsed;
    uint32_t calls, misses, balance, interval, length;
};
struct pulmu_entry {
    uint64_t pc;
    uint32_t slot;
    uint16_t span;
    uint16_t prefix:13, kind:3;
    uint32_t heat, cycle;
    uint16_t required;
    uint16_t trace_length:15, inlined:1;
    uint8_t failures, retry;
    uint16_t retry_slice;
    struct pulmu_window window;
};
/* Trace-only, indexed in parallel with entries. The worker copies these
 * counters between slices, before replacing or removing the entry. */
struct pulmu_stats {
    uint64_t calls, retired, misses, traced, longest;
    double elapsed;
    uint64_t length, balance;
    uint64_t pc;
    uintptr_t changed;
    uint64_t skipped, short_budget;
};
struct pulmu_map {
    size_t capacity, count;
    uint64_t first, last;
    uint64_t calls, retired, misses, cycle_retired, inlined_retired, precompiled_retired, packed_retired, tier2_retired;
    struct pulmu_entry *selected;
    struct pulmu_stats *stats;
    unsigned capturing;
    uint16_t slice;
    struct pulmu_entry entries[];
};

static size_t pulmu_bytes(size_t capacity, unsigned tracing) {
    size_t stride = sizeof(struct pulmu_entry) + (tracing ? sizeof(struct pulmu_stats) : 0);
    return (sizeof(struct pulmu_map) + capacity*stride + PAGE-1) & ~(size_t)(PAGE-1);
}

static void pulmu_free(struct pulmu_map *map) {
    vm_release_frames(map,pulmu_bytes(map->capacity,map->stats != NULL));
}

static struct pulmu_entry *pulmu_find(struct pulmu_map *map, uint64_t pc) {
    size_t mask = map->capacity-1;
    size_t i = (pc ^ (pc >> 7) ^ (pc >> 15)) & mask;
    while (map->entries[i].span && map->entries[i].pc != pc) i = (i+1) & mask;
    return &map->entries[i];
}

EXPORT("pulmuEntryStats") uintptr_t pulmu_entry_stats(uint64_t pc) {
    struct pulmu_map *map = active->pulmu;
    if (!map || !map->stats) return 0;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    return entry->span ? (uintptr_t)&map->stats[entry-map->entries] : 0;
}

/* Build a temporary list only between slices. Keep a dirty marker,
 * never a pointer into a previous table, while the CPU can rehash it.
 * The JS client consumes the list before the next mutation. */
EXPORT("pulmuChangedStats") uintptr_t pulmu_changed_stats(void) {
    struct pulmu_map *map = active->pulmu;
    if (!map || !map->stats) return 0;
    uintptr_t head = 0;
    for (size_t i = 0; i < map->capacity; ++i) {
        struct pulmu_stats *s = &map->stats[i];
        if (!map->entries[i].span || s->changed != UINTPTR_MAX) continue;
        s->pc = map->entries[i].pc;
        s->changed = head;
        head = (uintptr_t)s;
    }
    return head;
}

static void pulmu_rehash(struct pulmu_map *dest, struct pulmu_map *src, size_t i, struct pulmu_entry move) {
    struct pulmu_entry *slot = pulmu_find(dest,move.pc);
    *slot = move;
    if (dest->stats && src->stats) dest->stats[slot-dest->entries] = src->stats[i];
}

/* Close the probe chain on deletion. A process can load and unload DLLs
 * repeatedly at different addresses without growing the table forever. */
static void pulmu_remove(struct pulmu_map *map, struct pulmu_entry *entry) {
    size_t i = entry - map->entries;
    entry->span = 0;
    --map->count;
    for (;;) {
        i = (i+1) & (map->capacity-1);
        struct pulmu_entry move = map->entries[i];
        if (!move.span) break;
        map->entries[i].span = 0;
        pulmu_rehash(map,map,i,move);
    }
}

EXPORT("uninstallPulmu") void uninstall_pulmu(uint64_t pc) {
    struct pulmu_map *map = active->pulmu;
    if (!map) return;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (entry->span) pulmu_remove(map,entry);
}

EXPORT("installPulmu") unsigned install_pulmu(uint64_t pc, unsigned slot, unsigned span, unsigned prefix,
                                          unsigned kind, unsigned required) {
    unsigned off = pc & (PAGE-1);
    if (pc >= VA_LIMIT || prefix > off || span <= prefix || span > PAGE || span - prefix > VA_LIMIT - pc) return 0;
    struct guest_thread *t = active;
    struct pulmu_map *map = t->pulmu;
    if (!map || map->count * 2 >= map->capacity) {
        size_t capacity = map ? 2 * map->capacity : 128;
        begin_mapping();
        struct pulmu_map *next = vm_frames(pulmu_bytes(capacity,t->trace_pulmu));
        if (next) {
            next->capacity = capacity;
            if (t->trace_pulmu) next->stats = (struct pulmu_stats *)(next->entries+capacity);
            if (map) {
                next->count = map->count;
                next->first = map->first;
                next->last = map->last;
                next->calls = map->calls;
                next->retired = map->retired;
                next->misses = map->misses;
                next->cycle_retired = map->cycle_retired;
                next->inlined_retired = map->inlined_retired;
                next->precompiled_retired = map->precompiled_retired;
                next->packed_retired = map->packed_retired;
                next->tier2_retired = map->tier2_retired;
                next->capturing = map->capturing;
                next->slice = map->slice;
                for (size_t i = 0; i < map->capacity; ++i) {
                    struct pulmu_entry entry = map->entries[i];
                    if (entry.span) pulmu_rehash(next,map,i,entry);
                }
                pulmu_free(map);
            }
            t->pulmu = next;
        }
        end_mapping();
        if (!next) return 0;
        map = next;
    }
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (!map->count || pc < map->first) map->first = pc;
    if (!map->count || pc > map->last) map->last = pc;
    if (!entry->span) ++map->count;
    if (map->stats) map->stats[entry-map->entries] = (struct pulmu_stats){0};
    *entry = (struct pulmu_entry){ .pc=pc, .slot=slot, .span=span, .prefix=prefix, .kind=kind, .required=required };
    return 1;
}

static void pulmu_unlink(struct pulmu_entry *entry) {
    entry->cycle = entry->inlined = entry->trace_length = 0;
    entry->failures = entry->retry = 0;
    entry->heat = 0;
    entry->window = (struct pulmu_window){0};
}

EXPORT("uninstallPulmuCycle") void uninstall_pulmu_cycle(uint64_t pc) {
    struct pulmu_map *map = active->pulmu;
    if (!map) return;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (entry->span && entry->cycle) pulmu_unlink(entry);
}

EXPORT("installPulmuCycle") unsigned install_pulmu_cycle(uint64_t pc, unsigned slot, unsigned trace_length,
                                                       unsigned inlined) {
    struct pulmu_map *map = active->pulmu;
    if (!map || !trace_length || trace_length > PAGE) return 0;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (!entry->span) return 0;
    entry->cycle = slot + 1;
    entry->inlined = !!inlined;
    entry->trace_length = trace_length;
    entry->failures = entry->retry = 0;
    entry->window = (struct pulmu_window){0};
    /* A trace must earn its own launch hint, independently of the
     * retired count that triggered sampling of the original function. */
    entry->heat = 0;
    return 1;
}

struct pulmu_map *pulmu_context(void) {
    struct pulmu_map *map = active->pulmu;
    if (!map || !map->count) return NULL;
    /* kwemu may link many blocks in one native region and revisit our
     * dispatcher only at the next budget boundary. Do not count those
     * sparse visits against a retry delay from an earlier run. A wrap
     * can at worst defer a probe until the next slice. */
    ++map->slice;
    return map;
}

uint64_t pulmu_lookup(struct pulmu_map *map, uint64_t pc) {
    /* Packaged functions usually occupy a small part of a single DLL.
     * A removed entry may widen this interval, never exclude a hit. */
    if (pc - map->first > map->last - map->first) return 0;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (!entry->span) return 0;
    /* Repeated failures at the first instruction can dominate a loop.
     * Let kwemu run these visits, including all its usual mapping and
     * code checks. Never pin a transient miss for the life of the PC. */
    if (entry->retry) {
        if (entry->retry_slice == map->slice) {
            --entry->retry;
            if (map->stats) {
                struct pulmu_stats *s = &map->stats[entry-map->entries];
                s->changed = UINTPTR_MAX;
                ++s->skipped;
            }
            return 0;
        }
        entry->retry = 0;
    }
    map->selected = entry;
    return ((uint64_t)entry->slot << 32) | ((uint64_t)entry->prefix << 16) | entry->span;
}

__attribute__((import_module("browser"),import_name("retirePulmu")))
extern void retire_pulmu(uint64_t pc, unsigned trace_only);
__attribute__((import_module("browser"),import_name("profilePulmu")))
extern unsigned profile_pulmu(uint64_t pc, uint64_t next, uint64_t retired, unsigned promoted);
__attribute__((import_module("browser"),import_name("observePulmu")))
extern unsigned observe_pulmu(uint64_t pc, uint64_t successor, uint64_t retired,
                              unsigned calls, unsigned misses, unsigned balance, double ms, unsigned length);
__attribute__((import_module("browser"),import_name("pulmuClock")))
extern double pulmu_clock(void);

/* Trace-only worker times. The guest's QPC can be paced by a frame clock
 * and must never be changed by a compiler diagnostic. */
EXPORT("tracePulmu") void trace_pulmu(void) { active->trace_pulmu = 1; }
EXPORT("cpuMs") double cpu_ms(void) { return active ? active->cpu_ms : 0; }
EXPORT("pulmuMs") double pulmu_ms(void) { return active ? active->pulmu_ms : 0; }
EXPORT("serviceMs") double service_ms(void) { return active ? active->service_ms : 0; }

extern uint64_t pulmu_ready_code(uint64_t cpu, uint64_t va, uint64_t len);
EXPORT("pulmuPage") uint64_t pulmu_page(uint64_t cpu, uint64_t va, uint64_t len) {
    return pulmu_ready_code(cpu,va,len);
}

__attribute__((import_module("thread"),import_name("callPulmu")))
extern uint64_t call_pulmu(unsigned,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);

/* Only after the first heat notification. Sample one call in 127 and
 * vote for (successor, retired length). The residual vote count is a
 * lower bound, never an assumption about untaken branches. */
static unsigned pulmu_observe(struct pulmu_entry *entry, uint64_t next, uint64_t retired, int sampled, double ms) {
    struct pulmu_window *w = &entry->window;
    if (!retired) {
        if (++w->misses >= w->interval) w->interval = 0;
        return 0;
    }
    ++w->calls;
    w->retired += retired;
    const unsigned length = retired <= entry->span ? (unsigned)retired : 0;
    if (!w->balance) {
        w->successor = next;
        w->length = length;
    }
    if (w->successor == next && w->length == length) ++w->balance;
    else --w->balance;
    if (sampled) {
        w->sampled += retired;
        w->elapsed += ms;
    }
    if (w->retired < w->interval) return 0;
    double estimate = w->sampled ? w->elapsed * ((double)w->retired / (double)w->sampled) : 0;
    unsigned more = observe_pulmu(entry->pc,w->successor,w->retired,w->calls,w->misses,w->balance,estimate,w->length);
    unsigned interval = w->interval;
    if (interval <= UINT32_MAX / 2) interval *= 2;
    *w = (struct pulmu_window){ .interval = (more & 1) ? interval : 0 };
    return more >> 1; /* sample the actual call and its immediate successor */
}

uint64_t pulmu_enter(struct pulmu_map *map, unsigned slot, uint64_t state, uint64_t cpu,
                     uint64_t code, uint64_t budget, uint64_t mark_epoch, uint64_t stripes, uint64_t pair, unsigned threshold) {
    struct pulmu_entry *entry = map->selected;
    /* A one-instruction import jump is expensive per retired instruction.
     * Collect its target vote in the first heat window. */
    if (entry->kind == PULMU_JUMP && !entry->cycle && !entry->heat && !entry->window.interval)
        entry->window.interval = threshold;
    /* A tight loop can alternate a full slice and an unusable tail.
     * Neither count that tail as a failed speculation nor time only it. */
    const int observing = entry->window.interval != 0 && budget >= entry->required;
    const int sample = observing && (entry->window.calls + entry->window.misses) % 127 == 0;
    const int timed = active->trace_pulmu || sample;
    const double start = timed ? pulmu_clock() : 0;
    uint64_t retired = 0;
    if (entry->cycle) {
        retired = call_pulmu(entry->cycle-1,state,cpu,code,budget,mark_epoch,stripes,pair);
        /* A different callee can still retire the prefix before CALL.
         * Discount short budgets. Abandon a repeatedly wrong prediction
         * without losing the original translation or repeating a write. */
        unsigned stale = retired == UINT64_MAX;
        if (stale) retired = 0;
        if (entry->inlined) map->inlined_retired += retired;
        else map->cycle_retired += retired;
        if (budget >= entry->trace_length) {
            if (retired >= entry->trace_length) entry->window.misses = 0;
            else if (++entry->window.misses >= 64) stale = 1;
        }
        if (stale) {
            pulmu_unlink(entry);
            retire_pulmu(entry->pc,1);
        }
    }
    const unsigned learnable = !entry->cycle || (retired && retired >= entry->trace_length);
    const uint64_t traced = retired;
    if (!retired) {
        retired = call_pulmu(slot,state,cpu,code,budget,mark_epoch,stripes,pair);
        if (retired != UINT64_MAX) {
            if (entry->kind == PULMU_TIER2) map->tier2_retired += retired;
            if (entry->kind == PULMU_INLINE || entry->kind == PULMU_PACK) {
                map->precompiled_retired += retired;
                if (entry->kind == PULMU_PACK) map->packed_retired += retired;
            }
        }
    }
    const double elapsed = timed ? pulmu_clock() - start : 0;
    if (map->stats) {
        struct pulmu_stats *s = &map->stats[entry-map->entries];
        s->changed = UINTPTR_MAX;
        active->pulmu_ms += elapsed;
        s->elapsed += elapsed;
        if (retired && retired != UINT64_MAX) {
            ++s->calls;
            s->retired += retired;
            s->traced += traced;
            if (retired > s->longest) s->longest = retired;
            /* Offline layout training is confined to traced runs of
             * shipped code. Ignore executions through a dynamic trace.
             * A loop longer than the source span votes for no layout. */
            if (entry->kind == PULMU_PACK && !traced) {
                const uint64_t length = retired > entry->span ? 0 : retired;
                if (!s->balance) s->length = length;
                if (s->length == length) ++s->balance;
                else --s->balance;
            }
        } else {
            ++s->misses;
            if (!retired && budget < entry->required) ++s->short_budget;
        }
    }
    if (observing && retired != UINT64_MAX)
        map->capturing |= pulmu_observe(entry,((const uint64_t *)state)[16],retired,sample,elapsed);
    if (retired == UINT64_MAX) {
        uint64_t pc = entry->pc;
        retire_pulmu(pc,0);
        pulmu_remove(map,entry);
        ++map->misses;
        return 0;
    }
    if (retired) {
        entry->failures = 0;
        ++map->calls;
        map->retired += retired;
        /* Follow a known hot call site on its first observed exit.
         * This one-shot hint must neither earn a profile entry nor
         * interrupt an existing observation of a different path. */
        unsigned follow = 0;
        if (entry->kind == PULMU_CALL) {
            entry->kind = PULMU_CANDIDATE;
            follow = !entry->cycle && !map->capturing;
        }
        /* Learn once, using the same heat threshold as this CPU's JIT. */
        unsigned promoted = 0;
        if (learnable && entry->heat < threshold) {
            promoted = retired >= threshold - entry->heat;
            entry->heat = promoted ? threshold : entry->heat + (unsigned)retired;
            if (promoted && entry->kind == PULMU_CANDIDATE && !entry->cycle) entry->window.interval = threshold;
        }
        if (promoted || map->capturing)
            map->capturing = profile_pulmu(entry->pc, ((const uint64_t *)state)[16], retired, promoted);
        else if (follow)
            profile_pulmu(entry->pc, ((const uint64_t *)state)[16], retired, 2);
    } else {
        ++map->misses;
        /* Ignore short slice tails. Retry the first miss immediately
         * (e.g. cold data TLB), then space probes linearly. */
        if (budget >= entry->required) {
            entry->retry = entry->failures;
            entry->retry_slice = map->slice;
            if (entry->failures != UINT8_MAX) ++entry->failures;
        }
    }
    return retired;
}

EXPORT("pulmuCalls") uint64_t pulmu_calls(void) { return active->pulmu ? active->pulmu->calls : 0; }
EXPORT("pulmuRetired") uint64_t pulmu_retired(void) { return active->pulmu ? active->pulmu->retired : 0; }
EXPORT("pulmuCycleRetired") uint64_t pulmu_cycle_retired(void) { return active->pulmu ? active->pulmu->cycle_retired : 0; }
EXPORT("pulmuInlinedRetired") uint64_t pulmu_inlined_retired(void) {
    return active->pulmu ? active->pulmu->inlined_retired : 0;
}
EXPORT("pulmuPrecompiledRetired") uint64_t pulmu_precompiled_retired(void) {
    return active->pulmu ? active->pulmu->precompiled_retired : 0;
}
EXPORT("pulmuPackedRetired") uint64_t pulmu_packed_retired(void) {
    return active->pulmu ? active->pulmu->packed_retired : 0;
}
EXPORT("pulmuTier2Retired") uint64_t pulmu_tier2_retired(void) {
    return active->pulmu ? active->pulmu->tier2_retired : 0;
}
EXPORT("pulmuMisses") uint64_t pulmu_misses(void) { return active->pulmu ? active->pulmu->misses : 0; }
/* Includes kwemu's charge for repeated string operations. */
EXPORT("threadInstructionCharge") uint64_t thread_instruction_charge(void) { return active ? active->icount : 0; }
