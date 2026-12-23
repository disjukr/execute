/* SPDX-License-Identifier: MIT */
/* Update the same complete binary tree three ways. The compiler chooses the
 * Win64 register allocation, spills and branch layout in each traversal. */
typedef float Vec __attribute__((vector_size(16)));
typedef struct Node Node;
typedef void (*Transform)(Node *, const Node *);

struct Node {
    Vec local, world;
    float scale;
    Node *left, *right;
    Transform transform;
};
static Node nodes[COUNT];
int _fltused;

#if MODE == 2
#define DEFINE_TRANSFORM(name, scale) \
    static void name(Node *n, const Node *parent) { \
        n->world = n->local + parent->world * (scale); \
    }
DEFINE_TRANSFORM(shrink, 0.95f)
DEFINE_TRANSFORM(move, 1.0f)
DEFINE_TRANSFORM(grow, 1.1f)
DEFINE_TRANSFORM(contract, 0.875f)
static Transform const functions[] = {shrink, move, grow, contract};
#else
static const float scales[] = {0.95f, 1.0f, 1.1f, 0.875f};
#endif

static inline void update(Node *n, const Node *parent) {
#if MODE == 2
    n->transform(n, parent);
#else
    n->world = n->local + parent->world * n->scale;
#endif
}

#if MODE != 0
static void visit(Node *n, const Node *parent) {
    update(n, parent);
    if (n->left) {
        visit(n->left, n);
        visit(n->right, n);
    }
}
#endif

int start(void) {
    for (unsigned i = 1; i < COUNT; ++i) {
        Node *n = nodes + i;
        n->local = (Vec){i & 7, i % 17, i % 29, i % 37};
        unsigned k = (i ^ (i >> 4) ^ (i >> 8)) & 3;
#if MODE == 2
        n->transform = functions[k];
#else
        n->scale = scales[k];
#endif
        if (2*i < COUNT) {
            n->left = nodes + 2*i;
            n->right = n->left + 1;
        }
    }
    unsigned sum = 0;
    for (unsigned tick = 1; tick <= FRAMES; ++tick) {
        nodes[0].world = (Vec){tick, tick + 1, tick + 2, tick + 3};
#if MODE == 0
        for (unsigned i = 1; i < COUNT; ++i)
            update(nodes + i, nodes + (i >> 1));
#else
        visit(nodes + 1, nodes);
#endif
        for (unsigned i = 1; i < COUNT; ++i) {
            union { Vec v; unsigned bits[4]; } result = {nodes[i].world};
            for (unsigned j = 0; j < 4; ++j)
                sum += result.bits[j];
        }
    }
    return sum == EXPECTED ? 42 : 1;
}
