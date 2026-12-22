/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private to one worker. Registration happens between CPU slices. The
 * browser owns the funcrefs, the guest never receives these addresses. */
struct pulmu_entry {
    uint64_t pc;
    uint32_t slot;
    uint16_t span;
    uint16_t prefix:14, precompiled:2; /* 1 inline, 2 lazy DLL pack */
    uint32_t heat, cycle;
};
struct pulmu_map {
    size_t capacity, count;
    uint64_t first, last;
    uint64_t calls, retired, misses, cycle_retired, precompiled_retired, packed_retired;
    struct pulmu_entry *selected;
    unsigned capturing;
    struct pulmu_entry entries[];
};

static size_t pulmu_bytes(size_t capacity) {
    return (sizeof(struct pulmu_map) + capacity*sizeof(struct pulmu_entry) + PAGE-1) & ~(size_t)(PAGE-1);
}

static struct pulmu_entry *pulmu_find(struct pulmu_map *map, uint64_t pc) {
    size_t mask = map->capacity-1;
    size_t i = (pc ^ (pc >> 7) ^ (pc >> 15)) & mask;
    while (map->entries[i].span && map->entries[i].pc != pc) i = (i+1) & mask;
    return &map->entries[i];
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
        *pulmu_find(map,move.pc) = move;
    }
}

EXPORT("uninstallPulmu") void uninstall_pulmu(uint64_t pc) {
    struct pulmu_map *map = active->pulmu;
    if (!map) return;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (entry->span) pulmu_remove(map,entry);
}

EXPORT("installPulmu") unsigned install_pulmu(uint64_t pc, unsigned slot, unsigned span, unsigned prefix, unsigned precompiled) {
    unsigned off = pc & (PAGE-1);
    if (pc >= VA_LIMIT || prefix > off || span <= prefix || span - prefix > PAGE - off) return 0;
    struct guest_thread *t = active;
    struct pulmu_map *map = t->pulmu;
    if (!map || map->count * 2 >= map->capacity) {
        size_t capacity = map ? 2 * map->capacity : 128;
        begin_mapping();
        struct pulmu_map *next = vm_frames(pulmu_bytes(capacity));
        if (next) {
            next->capacity = capacity;
            if (map) {
                next->count = map->count;
                next->first = map->first;
                next->last = map->last;
                next->calls = map->calls;
                next->retired = map->retired;
                next->misses = map->misses;
                next->cycle_retired = map->cycle_retired;
                next->precompiled_retired = map->precompiled_retired;
                next->packed_retired = map->packed_retired;
                next->capturing = map->capturing;
                for (size_t i = 0; i < map->capacity; ++i) {
                    struct pulmu_entry entry = map->entries[i];
                    if (entry.span) *pulmu_find(next, entry.pc) = entry;
                }
                vm_release_frames(map,pulmu_bytes(map->capacity));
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
    *entry = (struct pulmu_entry){ .pc=pc, .slot=slot, .span=span, .prefix=prefix, .precompiled=precompiled };
    return 1;
}

EXPORT("installPulmuCycle") unsigned install_pulmu_cycle(uint64_t pc, unsigned slot) {
    struct pulmu_map *map = active->pulmu;
    if (!map) return 0;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (!entry->span) return 0;
    entry->cycle = slot + 1;
    /* A cycle must earn its own launch hint, independently of the
     * retired count that triggered sampling of the original function. */
    entry->heat = 0;
    return 1;
}

struct pulmu_map *pulmu_context(void) {
    struct pulmu_map *map = active->pulmu;
    return map && map->count ? map : NULL;
}

uint64_t pulmu_lookup(struct pulmu_map *map, uint64_t pc) {
    /* Packaged functions usually occupy a small part of a single DLL.
     * A removed entry may widen this interval, never exclude a hit. */
    if (pc - map->first > map->last - map->first) return 0;
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (!entry->span) return 0;
    map->selected = entry;
    return ((uint64_t)entry->slot << 32) | ((uint64_t)entry->prefix << 16) | entry->span;
}

__attribute__((import_module("browser"),import_name("retirePulmu")))
extern void retire_pulmu(uint64_t pc);
__attribute__((import_module("browser"),import_name("profilePulmu")))
extern unsigned profile_pulmu(uint64_t pc, uint64_t next, uint64_t retired, unsigned promoted);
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
extern uint64_t call_pulmu(unsigned,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);

uint64_t pulmu_enter(struct pulmu_map *map, unsigned slot, uint64_t state, uint64_t cpu,
                     uint64_t code, uint64_t budget, uint64_t mark_epoch, uint64_t stripes, unsigned threshold) {
    struct pulmu_entry *entry = map->selected;
    const double start = active->trace_pulmu ? pulmu_clock() : 0;
    uint64_t retired = 0;
    if (entry->cycle) {
        retired = call_pulmu(entry->cycle-1,state,cpu,code,budget,mark_epoch,stripes);
        if (retired == UINT64_MAX) {
            /* One of the predicted pages changed. Recheck the entry
             * independently before invalidating its regular translation. */
            entry->cycle = 0;
            entry->heat = threshold;
            retired = 0;
        }
        map->cycle_retired += retired;
    }
    const unsigned learnable = !entry->cycle || retired != 0;
    if (!retired) {
        retired = call_pulmu(slot,state,cpu,code,budget,mark_epoch,stripes);
        if (entry->precompiled && retired != UINT64_MAX) {
            map->precompiled_retired += retired;
            if (entry->precompiled == 2) map->packed_retired += retired;
        }
    }
    if (active->trace_pulmu) active->pulmu_ms += pulmu_clock() - start;
    if (retired == UINT64_MAX) {
        uint64_t pc = entry->pc;
        pulmu_remove(map,entry);
        retire_pulmu(pc);
        retired = 0;
    }
    if (retired) {
        ++map->calls;
        map->retired += retired;
        /* Learn once, using the same heat threshold as this CPU's JIT. */
        unsigned promoted = 0;
        if (learnable && entry->heat < threshold) {
            promoted = retired >= threshold - entry->heat;
            entry->heat = promoted ? threshold : entry->heat + (unsigned)retired;
        }
        if (promoted || map->capturing)
            map->capturing = profile_pulmu(entry->pc, ((const uint64_t *)state)[16], retired, promoted);
    } else ++map->misses;
    return retired;
}

EXPORT("pulmuCalls") uint64_t pulmu_calls(void) { return active->pulmu ? active->pulmu->calls : 0; }
EXPORT("pulmuRetired") uint64_t pulmu_retired(void) { return active->pulmu ? active->pulmu->retired : 0; }
EXPORT("pulmuCycleRetired") uint64_t pulmu_cycle_retired(void) { return active->pulmu ? active->pulmu->cycle_retired : 0; }
EXPORT("pulmuPrecompiledRetired") uint64_t pulmu_precompiled_retired(void) {
    return active->pulmu ? active->pulmu->precompiled_retired : 0;
}
EXPORT("pulmuPackedRetired") uint64_t pulmu_packed_retired(void) {
    return active->pulmu ? active->pulmu->packed_retired : 0;
}
EXPORT("pulmuMisses") uint64_t pulmu_misses(void) { return active->pulmu ? active->pulmu->misses : 0; }
/* Includes kwemu's charge for repeated string operations. */
EXPORT("threadInstructionCharge") uint64_t thread_instruction_charge(void) { return active ? active->icount : 0; }
