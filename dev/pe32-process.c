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

/* Expand two packed four-bit indices through read-only byte and
 * dword tables. The source and output stay on writable pages. */
NOINLINE static U palette(void) {
    static const unsigned char reverse[] = {
        0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15
    };
    static const U rgb[] = {
        0x132231, 0x234462, 0x4e7091, 0x81a2c4,
        0xf3e6c2, 0xeec686, 0xcc7832, 0x93371d,
        0x27503d, 0x487461, 0x70ae81, 0xa4d299,
        0xc85e82, 0xf4a3a2, 0x935782, 0x574069
    };
    for (U pass = 0; pass < 256; pass++) {
        for (U i = 0; i < N; i++) {
            U v = a[i] + (b[i] >> 12) + pass;
            U l = rgb[reverse[v & 15]], r = rgb[(v >> 4) & 15];
            b[i] += ((l & 0xfefefe) + (r & 0xfefefe)) >> 1;
        }
    }
    U s = 0;
    for (U i = 0; i < N; i++) s ^= b[i] + i;
    return s;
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

/* Walk an intrusive hash chain. Every fourth search starts in a
 * different bucket and terminates at the null link. The checksum
 * depends on the payload, never on the representation of a pointer. */
struct Link { U payload; struct Link *next; };
static struct Link items[N], *heads[128];

NOINLINE static U links(void) {
    for (U i = 0; i < N; i++) {
        U h = table[i].key & 127;
        items[i] = (struct Link){ table[i].weight, heads[h] };
        heads[h] = &items[i];
    }
    U s = 0;
    for (U j = 0; j < N * 32; j++) {
        U i = indices[(j + (j >> 12)) & (N - 1)];
        U bucket = (table[i].key & 127) ^ ((j & 3) == 0);
        const struct Link *p = heads[bucket];
        while (p && p != &items[i]) p = p->next;
        s += p ? p->payload : i;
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

/* Classify each sample against a record's ordered limits. Every arm
 * reads a distinct payload and feeds the next checksum. */
struct Band { U lower, middle, upper, bias[4]; };
static struct Band bands[64];

NOINLINE static U thresholds(void) {
    for (U i = 0; i < 64; i++) {
        U offset = table[i].key & 0x1fffffffU;
        bands[i] = (struct Band){
            offset + 0x30000000U, offset + 0x70000000U, offset + 0xb0000000U,
            { a[i], a[i + 64], a[i + 128], a[i + 192] }
        };
    }
    U s = 0;
    for (U j = 0; j < 192; j++) {
        for (U i = 0; i < N; i++) {
            const struct Band *p = &bands[(i + j) & 63];
            U x = a[i] ^ s;
            if (x < p->lower) s += p->bias[0];
            else if (x < p->middle) s ^= p->bias[1];
            else if (x < p->upper) s -= p->bias[2];
            else s = x + p->bias[3];
        }
    }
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

/* Mix two stereo buffers with a separate gain for every sample.
 * The PE selects single precision for x87 arithmetic so that products
 * and sums round at the same points as the Wasm reference. */
struct Stereo { float left, right; };
static struct Stereo input1[N], input2[N], gain1[N], gain2[N], output[N];

NOINLINE static void combine(const struct Stereo *x, const struct Stereo *y,
                             const struct Stereo *p, const struct Stereo *q,
                             struct Stereo *z) {
    for (U i = 0; i < N; i++) {
        z[i].left = x[i].left * p[i].left + y[i].left * q[i].left;
        z[i].right = x[i].right * p[i].right + y[i].right * q[i].right;
    }
}

NOINLINE static U stereo(void) {
#if defined(_WIN32) && !defined(__SSE2__)
    unsigned short saved, single = 0x7f;
    __asm__ volatile ("fnstcw %0" : "=m"(saved));
    __asm__ volatile ("fldcw %0" : : "m"(single) : "memory");
#endif
    for (U i = 0; i < N; i++) {
        U value = a[i];
        input1[i] = (struct Stereo){ value & 255, (value >> 8) & 255 };
        input2[i] = (struct Stereo){ (value >> 16) & 255, value >> 24 };
        gain1[i] = (struct Stereo){ value * 0x1p-32f, (value & 63) * 0x1p-6f };
        gain2[i] = (struct Stereo){ (value & 511) * 0x1p-9f, (value ^ i) * 0x1p-32f };
    }
    U sum = 0;
    for (U pass = 0; pass < 96; pass++) {
        combine(input1, input2, gain1, gain2, output);
        sum += (U)(output[pass].right * 65536.0f);
        input1[pass * 31].left = output[pass].left;
    }
    for (U i = 0; i < N; i++) {
        union { float f; U bits; } left = { output[i].left }, right = { output[i].right };
        sum = (sum * 33 + left.bits) ^ right.bits;
    }
#if defined(_WIN32) && !defined(__SSE2__)
    __asm__ volatile ("fldcw %0" : : "m"(saved) : "memory");
#endif
    return sum;
}

/* Build componentwise intervals from a center and three half-widths.
 * Both the low and high endpoints contribute to the final checksum. */
struct Interval { struct Point low, high; };
static struct Interval boxes[N];

NOINLINE static void endpoints(const struct Point *p, const struct Point *w, struct Interval *out) {
    out->low.x = p->x - w->x;
    out->low.y = p->y - w->y;
    out->low.z = p->z - w->z;
    out->high.x = p->x + w->x;
    out->high.y = p->y + w->y;
    out->high.z = p->z + w->z;
}

static U hash_point(U hash, const struct Point *p) {
    union { float f; U bits; } x = { p->x }, y = { p->y }, z = { p->z };
    return ((hash * 33 + x.bits) ^ y.bits) * 33 + z.bits;
}

NOINLINE static U extents(void) {
#if defined(_WIN32) && !defined(__SSE2__)
    unsigned short saved, single = 0x7f;
    __asm__ volatile ("fnstcw %0" : "=m"(saved));
    __asm__ volatile ("fldcw %0" : : "m"(single) : "memory");
#endif
    for (U i = 0; i < N; i++) {
        U x = a[i];
        v[i] = (struct Point){ x * 0x1p-24f, x & 255, (x >> 8) & 255 };
        u[i] = (struct Point){ x & 15, (x >> 16) & 31, x >> 27 };
    }
    U sum = 0;
    for (U pass = 0; pass < 96; pass++) {
        for (U i = 0; i < N; i++) endpoints(v + i, u + i, boxes + i);
        v[pass].x = boxes[pass * 31].high.z;
        sum = hash_point(sum, &boxes[pass].low);
    }
    for (U i = 0; i < N; i++) {
        sum = hash_point(sum, &boxes[i].low);
        sum = hash_point(sum, &boxes[i].high);
    }
#if defined(_WIN32) && !defined(__SSE2__)
    __asm__ volatile ("fldcw %0" : : "m"(saved) : "memory");
#endif
    return sum;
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

/* Read a byte stream through an offset pointer. Update a word-sized
 * counter for each case-folded ASCII character. */
static unsigned char text[N];
static unsigned short histogram[256];

NOINLINE static U tokens(void) {
    for (U i = 0; i < N; i++) text[i] = 32 + (a[i] % 95);
    U s = 0;
    for (U j = 0; j < 512; j++) {
        for (U i = j & 7; i < N; i++) {
            U c = text[i];
            if (c - 'A' < 26) c += 'a' - 'A';
            s += ++histogram[c];
        }
    }
    for (U i = 0; i < 256; i++) s += histogram[i];
    return s;
}

/* Scatter weighted votes into two histograms. Keep every update
 * observable through the final scan, including 16-bit wraparound. */
static unsigned short hits[1024];
static U totals[1024];

NOINLINE static U bins(void) {
    for (U i = 0; i < 1024; i++) hits[i] = 65000;
    for (U j = 0; j < 256; j++) {
        for (U i = 0; i < N; i++) {
            U k = (a[i] + j) & 1023;
            ++hits[k];
            if (a[i] & 1024) totals[k] += i;
            else totals[k] ^= j;
        }
    }
    U s = 0;
    for (U i = 0; i < 1024; i++) s = (s * 31 + hits[i]) ^ totals[i];
    return s;
}

/* Stream a record into caller-provided space. Volatile keeps the
 * cursor and the running checksum observable between output bytes. */
struct Reader { volatile U pos, size, sum; unsigned char data[1024]; };
static struct Reader reader;

NOINLINE static void take(struct Reader *in, unsigned char *dst, U space) {
    do {
        if (in->pos >= in->size) break;
        U value = in->data[in->pos];
        *dst++ = (unsigned char)value;
        ++in->pos;
        in->sum += value;
    } while (--space);
}

NOINLINE static U consume(void) {
    for (U i = 0; i < 1024; i++) reader.data[i] = (unsigned char)a[i];
    U result = 0;
    for (U i = 0; i < 1024; i++) {
        reader.pos = i & 7;
        reader.size = 1024 - (i & 31);
        take(&reader, text, 960 + (a[i] & 127));
        result ^= reader.sum + 31 * reader.pos + text[(i * 5) & 511];
    }
    return result;
}

/* Change a short group of fields across two records. The caller also
 * consumes the return value, so both register and memory results count. */
NOINLINE static U accumulate(struct Item *out, const struct Item *in) {
    U tint = in->key + in->next;
    out->value += tint;
    if (in->weight & 32) out->weight ^= tint;
    return out->value ^ out->weight;
}

NOINLINE static U layers(void) {
    U checksum = 0;
    for (U j = 0; j < 144; j++) {
        for (U i = 0; i < N; i++) {
            checksum += accumulate(&other[i], &table[(i + j) & (N - 1)]);
        }
    }
    for (U i = 0; i < N; i++) checksum ^= other[i].weight + 3 * other[i].value;
    return checksum;
}

/* Transpose two rows of four records. The i386 build can use either
 * word moves or unaligned vectors for these structure assignments. */
NOINLINE static void pack_rows(struct Item *dst, const struct Item *src) {
    dst[0] = src[0]; dst[1] = src[4];
    dst[2] = src[1]; dst[3] = src[5];
    dst[4] = src[2]; dst[5] = src[6];
    dst[6] = src[3]; dst[7] = src[7];
}

NOINLINE static U repack(void) {
    U s = 0;
    for (U pass = 0; pass < 384; pass++) {
        for (U i = 0; i < N; i += 8) {
            U start = (indices[i] + s) & (N - 8);
            pack_rows(other + i, table + start);
            s += other[i + (pass & 7)].weight;
        }
    }
    for (U i = 0; i < N; i++) {
        const struct Item *p = &other[i];
        s = s * 31 + (p->key ^ p->value ^ p->weight ^ p->next);
    }
    return s;
}

/* Translate a stream of source IDs into both a record update and a
 * dependent scatter. Several source IDs may name the same record. */
NOINLINE static U scatter(void) {
    U s = 0;
    for (U j = 0; j < 224; j++) {
        for (U i = 0; i < N; i++) {
            struct Item *dst = &other[indices[i]];
            dst->key += a[i] ^ j;
            dst->value += i;
            dst->weight ^= dst->key + b[i];
            dst->next += dst->weight;
        }
    }
    for (U i = 0; i < N; i++) {
        const struct Item *p = &other[i];
        s = s * 31 + (p->key ^ p->value ^ p->weight ^ p->next);
    }
    return s;
}

/* Two consecutive calls to the same helper, with independent weights.
 * Each product stays within a 16-bit lane, including the sum. */
NOINLINE static U scale_pair(U rg, U weight) {
    return (rg & 0x00ff00ffu) * weight;
}

NOINLINE static U blend_pair(U left, U right, U alpha) {
    U x = scale_pair(left, alpha);
    U y = scale_pair(right, 256 - alpha);
    return ((x + y) >> 8) & 0x00ff00ffu;
}

NOINLINE static U blend(void) {
    U sum = 0;
    for (U j = 0; j < 96; j++) {
        for (U i = 0; i < N; i++) {
            U alpha = (a[i] >> 24) + 1;
            U output = blend_pair(a[i], b[i], alpha);
            b[i] = output;
            sum += output;
        }
    }
    return sum;
}

/* Three short callbacks with a data-dependent destination. Keep
 * the indirect call in both the PE and its checksum reference. */
typedef U (*Action)(const struct Item *, U);
NOINLINE static U add_weight(const struct Item *p, U s) { return s + p->weight; }
NOINLINE static U xor_key(const struct Item *p, U s) { return (s ^ p->key) + p->value; }
NOINLINE static U subtract_value(const struct Item *p, U s) { return s - p->value; }
static Action volatile actions[] = { add_weight, xor_key, subtract_value, add_weight };

NOINLINE static U callbacks(void) {
    U s = 0;
    for (U j = 0; j < 256; j++) {
        for (U i = 0; i < N; i++) {
            const struct Item *p = table + i;
            s = actions[(s + p->next) & 3](p, s);
        }
        s += j;
    }
    return s;
}

/* The fractions are exactly representable, including all products
 * and sums. Signed conversion must truncate toward zero even when
 * the x87 control word initially selects nearest. */
static float samples[N];

NOINLINE static U quantize(void) {
    for (U i = 0; i < N; i++) samples[i] = ((int)(a[i] & 65535) - 32768) * 0.0625f;
    U s = 0;
    for (U j = 0; j < 128; j++) {
        float offset = ((int)j - 64) * 0.25f;
        for (U i = 0; i < N; i++) {
            int v = (int)(samples[i] * 1.125f + offset);
            s = (s << 1) ^ (U)v;
            b[i] += (U)v;
        }
    }
    for (U i = 0; i < N; i++) s += b[i];
    return s;
}

/* For every offset, accumulate one dot product in a live register.
 * Terms and all partial sums are nonnegative integers below 2^24, so
 * an x87 accumulator and a wasm32 f32 must produce the same checksum. */
static float taps[N];

NOINLINE static float correlate(const float *input, const float *weights) {
    float sum = 0;
    for (U i = 0; i < N / 2; i++) sum += input[i] * weights[i];
    return sum;
}

NOINLINE static U correlation(void) {
    for (U i = 0; i < N; i++) {
        samples[i] = (float)(a[i] & 63);
        taps[i] = (float)((a[i] >> 9) & 63);
    }
    U check = 0;
    for (U offset = 0; offset < 256; offset++) {
        float dot = correlate(&samples[offset], taps);
        check = mix(check + (U)dot);
    }
    return check;
}

/* Look up a key in a two-choice table. Only matching tags can
 * consume a value. Keep misses and hits in the checksum. */
NOINLINE static U lookup_pair(const struct Item *entry, U key) {
    if ((entry->key & 255) == key) return entry->value;
    if ((entry->weight & 255) == key) return entry->next;
    return key + 1;
}

NOINLINE static U lookups(void) {
    U sum = 0;
    for (U pass = 0; pass < 128; pass++) {
        for (U i = 0; i < N; i++) {
            U key = (pass ^ a[i]) & 255;
            sum += lookup_pair(&table[indices[i]], key);
        }
    }
    return sum;
}

/* Force the Win32 kernels with binary64 results to use the same
 * rounding precision as Wasm. All operands stay far inside the
 * binary64 exponent range. Fold both words into the checksum. */
static double channel[N], buffer[N];

static void setup_double(void) {
#ifdef _WIN32
    unsigned short control = 0x27f;
    __asm__ volatile ("fldcw %0" : : "m"(control) : "memory");
#endif
    for (U i = 0; i < N; i++) {
        channel[i] = ((int)(a[i] >> 8) - 8388608) / 8191.0;
        buffer[i] = (double)(a[i] & 65535) + 1.25;
    }
}

static U fold_double(double d) {
    union { double d; U half[2]; } v = { d };
    return mix(v.half[0]) ^ v.half[1];
}

/* A live x87 accumulator crosses both rounded divisions and sums.
 * The input shifts by one element at a time. */
NOINLINE static double ratio_sum(const double *x, const double *y) {
    double total = 0;
    for (U i = 0; i < N / 2; i++) total += x[i] / y[i];
    return total;
}

NOINLINE static U ratios(void) {
    setup_double();
    U sum = 0;
    for (U i = 0; i < 384; i++)
        sum = mix(sum) + fold_double(ratio_sum(channel + i, buffer));
    return sum;
}

/* A one-pole filter stores every output and feeds it into the next
 * iteration. A store can overwrite C1 while PE stays set. */
NOINLINE static void lowpass(double *dst, const double *src, double alpha) {
    double previous = src[N - 1];
    for (U i = 0; i < N; i++) {
        previous += alpha * (src[i] - previous);
        dst[i] = previous;
    }
}

NOINLINE static U smoothing(void) {
    setup_double();
    for (U i = 0; i < 96; i++) {
        lowpass(buffer, channel, 0.3725);
        lowpass(channel, buffer, 0.825);
    }
    U sum = 0;
    for (U i = 0; i < N; i++)
        sum = mix(sum) + fold_double(channel[i]) + fold_double(buffer[i]);
    return sum;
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
