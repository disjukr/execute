/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Only the loader of our embedded images publishes these hints. Every
 * worker sees one process-local table. A slot contains a 48-bit PC and
 * the offset of the corresponding INT3 within the private gate page.
 * Collisions just leave one thunk to the normal decoder. */
struct builtin_leaf_table {
    uint64_t gates;
    uint64_t slots[1024];
};
static struct builtin_leaf_table builtin_leaves;

static unsigned builtin_leaf_index(uint64_t pc) {
    return ((pc >> 2) ^ (pc >> 12)) & 1023;
}

EXPORT("bindBuiltinLeaves") void bind_builtin_leaves(unsigned image, uint64_t base) {
    if (!base || (base & (PAGE-1)) || base >= VA_LIMIT) return;
    for (unsigned i=0; i<sizeof(builtin_leaf_thunks)/sizeof(*builtin_leaf_thunks); ++i) {
        if (builtin_leaf_thunks[i].image != image) continue;
        const uint64_t pc = base + builtin_leaf_thunks[i].rva;
        const uint64_t offset = 2 + 2*builtin_leaf_thunks[i].service;
        if (pc >= VA_LIMIT || (pc & (PAGE-1)) > PAGE-12 || offset >= PAGE) continue;
        __atomic_store_n(&builtin_leaves.slots[builtin_leaf_index(pc)], pc | (offset << 48), __ATOMIC_RELEASE);
    }
    __atomic_store_n(&builtin_leaves.gates, gates, __ATOMIC_RELEASE);
}

EXPORT("unbindBuiltinLeaves") void unbind_builtin_leaves(uint64_t base) {
    for (unsigned i=0; i<sizeof(builtin_leaf_thunks)/sizeof(*builtin_leaf_thunks); ++i) {
        const uint64_t pc = base + builtin_leaf_thunks[i].rva;
        uint64_t expected = pc | ((uint64_t)(2 + 2*builtin_leaf_thunks[i].service) << 48);
        __atomic_compare_exchange_n(&builtin_leaves.slots[builtin_leaf_index(pc)], &expected, 0,
                                    0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }
}

const struct builtin_leaf_table *builtin_leaf_context(void) {
    return __atomic_load_n(&builtin_leaves.gates, __ATOMIC_ACQUIRE) ? &builtin_leaves : NULL;
}
