/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Private to one worker. Registration happens between CPU slices. The
 * browser owns the funcrefs, the guest never receives these addresses. */
struct pulmu_entry {
    uint64_t pc;
    uint32_t slot;
    uint16_t span, prefix;
    uint64_t heat;
};
struct pulmu_map {
    size_t capacity, count;
    uint64_t calls, retired, misses;
    struct pulmu_entry *selected;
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

EXPORT("installPulmu") unsigned install_pulmu(uint64_t pc, unsigned slot, unsigned span, unsigned prefix) {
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
                next->calls = map->calls;
                next->retired = map->retired;
                next->misses = map->misses;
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
    if (!entry->span) ++map->count;
    *entry = (struct pulmu_entry){ pc, slot, span, prefix, 0 };
    return 1;
}

struct pulmu_map *pulmu_context(void) {
    struct pulmu_map *map = active->pulmu;
    return map && map->count ? map : NULL;
}

uint64_t pulmu_lookup(struct pulmu_map *map, uint64_t pc) {
    struct pulmu_entry *entry = pulmu_find(map,pc);
    if (!entry->span) return 0;
    map->selected = entry;
    return ((uint64_t)entry->slot << 32) | ((uint64_t)entry->prefix << 16) | entry->span;
}

__attribute__((import_module("browser"),import_name("retirePulmu")))
extern void retire_pulmu(uint64_t pc);
__attribute__((import_module("browser"),import_name("profilePulmu")))
extern void profile_pulmu(uint64_t pc);

__attribute__((import_module("thread"),import_name("callPulmu")))
extern uint64_t call_pulmu(unsigned,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);

uint64_t pulmu_enter(struct pulmu_map *map, unsigned slot, uint64_t state, uint64_t cpu,
                     uint64_t code, uint64_t budget, uint64_t mark_epoch, uint64_t stripes, unsigned threshold) {
    struct pulmu_entry *entry = map->selected;
    uint64_t retired = call_pulmu(slot,state,cpu,code,budget,mark_epoch,stripes);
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
        if (entry->heat < threshold && (entry->heat += retired) >= threshold)
            profile_pulmu(entry->pc);
    } else ++map->misses;
    return retired;
}

EXPORT("pulmuCalls") uint64_t pulmu_calls(void) { return active->pulmu ? active->pulmu->calls : 0; }
EXPORT("pulmuRetired") uint64_t pulmu_retired(void) { return active->pulmu ? active->pulmu->retired : 0; }
EXPORT("pulmuMisses") uint64_t pulmu_misses(void) { return active->pulmu ? active->pulmu->misses : 0; }
/* Includes kwemu's charge for repeated string operations. */
EXPORT("threadInstructionCharge") uint64_t thread_instruction_charge(void) { return active ? active->icount : 0; }
