/* SPDX-License-Identifier: MIT */
/* Compile each kernel into a standalone i386 PE and into freestanding
 * Wasm. Only the Windows entry point imports a function. */
typedef unsigned int U;
#define NOINLINE __attribute__((noinline))
#define N 4096
static volatile U seed = 12229;
struct Item { U key, value, weight, next; };
static struct Item table[N], other[N];
static U a[N], b[N];
static unsigned short indices[N];

static U mix(U x) {
    x ^= x << 13;
    x ^= x >> 17;
    return x ^ (x << 5);
}

static void setup(void) {
    U x = seed;
    for (U i = 0; i < N; i++) {
        x = mix(x);
        indices[i] = x & (N - 1);
        table[i] = (struct Item){ x, i, x ^ i, (i * 5 + 1) & (N - 1) };
        a[i] = x;
        b[i] = i;
    }
}

NOINLINE static U gather(void) {
    U j = 0, s = 0;
    for (U i = 0; i < N * 1024; i++) {
        const struct Item *p = table + j;
        s += p->key + p->value;
        s ^= p->weight;
        j = p->next;
    }
    return s;
}

NOINLINE static U records(void) {
    struct Item *src = table, *dst = other;
    for (U j = 0; j < 800; j++) {
        for (U i = 0; i < N; i++) {
            const struct Item *p = src + i;
            struct Item *q = dst + i;
            q->key = p->key + p->weight;
            q->value = p->value + p->next;
            q->next = p->next ^ j;
            q->weight = p->weight + j;
        }
        struct Item *swap = src;
        src = dst;
        dst = swap;
    }
    U s = 0;
    for (U i = 0; i < N; i++) s += src[i].key ^ src[i].value ^ src[i].weight ^ src[i].next;
    return s;
}

NOINLINE static U stream(void) {
    for (U j = 0; j < 2048; j++) {
        U *src = j & 1 ? a : b, *dst = j & 1 ? b : a;
        for (U i = 0; i < N; i++) dst[i] += src[i] ^ j;
    }
    U s = 0;
    for (U i = 0; i < N; i++) s ^= a[i] + b[i];
    return s;
}

NOINLINE static U branch(void) {
    U s = 0;
    for (U j = 0; j < 768; j++) {
        for (U i = 0; i < N; i++) {
            U x = a[indices[i]];
            if (x & 0x8000) s += (x >> 3) ^ s;
            else if (x & 1) s ^= x + j;
            else s -= x;
            a[i] = x + s;
        }
    }
    return s;
}

NOINLINE static U partition(U l, U h) {
    U i = l, j = h, p = a[(h + l) >> 1];
    while (i <= j) {
        while (a[i] < p) i++;
        while (p < a[j]) j--;
        if (i <= j) {
            U t = a[i];
            a[i++] = a[j];
            a[j] = t;
            if (!j) break;
            j--;
        }
    }
    U s = p;
    if (l < j) s += partition(l, j);
    if (i < h) s += partition(i, h);
    return s;
}

NOINLINE static U sort(void) {
    U s = 0;
    for (U j = 0; j < 80; j++) {
        for (U i = 0; i < N; i++) a[i] = mix(a[i] + j);
        s ^= partition(0, N - 1);
        for (U i = 1; i < N; i++) if (a[i - 1] > a[i]) return 0;
        s += a[j] ^ a[N - 1 - j];
    }
    return s;
}

struct Point { float x, y, z; };
static struct Point v[N], u[N];

/* All coordinates and intermediate results fit in binary32. */
NOINLINE static void transform(const struct Point *src, struct Point *dst, float dx) {
    for (U i = 0; i < N; i++) {
        float x = src[i].x, y = src[i].y, z = src[i].z;
        dst[i].x = y + z * 0.5f + dx;
        dst[i].y = x - y * 0.5f - dx;
        dst[i].z = x + y + dx;
    }
}

NOINLINE static U points(void) {
    for (U i = 0; i < N; i++)
        v[i] = (struct Point){ a[i] & 255, (a[i] >> 8) & 255, (a[i] >> 16) & 255 };
    U s = 0;
    for (U j = 0; j < 160; j++) {
        transform(v, u, j);
        s += (U)(u[j * 25].x + u[j * 25].z);
        v[j].x = u[j].z * 0.5f;
    }
    for (U i = 0; i < N; i++) s += (U)(u[i].x + u[i].y + u[i].z);
    return s;
}

NOINLINE static U raster(void) {
    U s = 0;
    for (U pass = 0; pass < 3; pass++) {
        for (U j = 0; j < 256; j++) {
            for (U i = 0; i < N; i++) {
                U c = a[i], d = b[i];
                U rb = (((c & 0xff00ff) * j + (d & 0xff00ff) * (256 - j)) >> 8) & 0xff00ff;
                U g = (((c & 0xff00) * j + (d & 0xff00) * (256 - j)) >> 8) & 0xff00;
                b[i] = rb | g;
            }
            s += b[j * 7];
        }
    }
    return s;
}

static int checksum(void) {
    setup();
    return (CASE() & 0x3fffffffU) + 1;
}

#ifdef _WIN32
int _fltused;
__declspec(dllimport) __attribute__((stdcall,noreturn)) void ExitProcess(U);
void start(void) { ExitProcess(checksum()); }
#else
int start(void) { return checksum(); }
#endif
