// SPDX-License-Identifier: MIT
// Independent, offline native calculation control. Build for a little-
// endian host with binary32 and binary64, round to nearest, no contraction.
// Work is always bounded to the private copy of a recorded window.
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
static uint64_t now(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
static double nanos(void) {
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    return 1e9 / (double)hz.QuadPart;
}
#else
#include <time.h>
static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * UINT64_C(1000000000) + t.tv_nsec;
}
static double nanos(void) { return 1; }
#endif

_Static_assert(FLT_RADIX == 2 && FLT_MANT_DIG == 24 && DBL_MANT_DIG == 53, "binary IEEE precision");
_Static_assert(FLT_EVAL_METHOD == 0, "do not extend intermediate expressions");
typedef uint8_t byte;
typedef uint32_t u32;
typedef uint64_t u64;

static void require(int ok) {
    if (!ok) {
        fputs("Native cycle outside its verified input\n", stderr);
        exit(2);
    }
}

static void read_bytes(void *out, size_t size) {
    require(fread(out, 1, size, stdin) == size);
}

static u32 read_word(void) {
    u32 v;
    read_bytes(&v, 4);
    return v;
}

#define CODEC(name, T)                                              \
static inline T get_##name(const byte *p) {                         \
    T t; memcpy(&t, p, sizeof(t)); return t;                        \
}                                                                   \
static inline void set_##name(byte *p, T t) { memcpy(p, &t, sizeof(t)); }
CODEC(u32, u32)
CODEC(u64, u64)
CODEC(f32, float)

typedef struct {
    u32 n;
    u64 page[128], bias[128];
} Slot;
typedef struct {
    byte *data;
    u32 size, site, leaf;
    Slot slots[7];
} Heap;

static inline byte *address(Heap *h, int slot, u64 va, u32 size) {
    const Slot *s = h->slots + slot;
    u32 i = 0;
    if (s->n != 1) {
        while (i < s->n && (va >> 12) != s->page[i]) ++i;
        require(i < s->n);
    }
    u64 offset = va + s->bias[i];
    require(offset <= h->size - size);
    return h->data + offset;
}

static u64 parity(u32 v) { return !__builtin_parity(v & 255); }
static void subtract32(u64 *r, u32 a, u32 b) {
    u32 x = a ^ b, d = a - b;
    r[17] = a < b;
    r[18] = parity(d);
    r[19] = ((x ^ d) >> 4) & 1;
    r[20] = !d;
    r[21] = d >> 31;
    r[22] = (x & (a ^ d)) >> 31;
}

static void extended(u64 *r, int slot, float value) {
    double d = value;
    u64 bits;
    memcpy(&bits, &d, 8);
    r[slot] = value == 0 ? 0 : (bits << 11) | (UINT64_C(1) << 63);
    r[slot+1] = ((bits >> 48) & 0x8000) |
        (value == 0 ? 0 : ((bits >> 52) & 2047) + 15360);
}

static inline float dot(const byte *p, const byte *v, float *z) {
    float xy = get_f32(p+4)*get_f32(v+4) + get_f32(p)*get_f32(v);
    *z = get_f32(p+8)*get_f32(v+8);
    return xy + *z;
}

// Keep stack spills as observable bytes even after the stack is popped.
static u32 plane(Heap *h, u64 *r, u32 budget) {
    u32 c = r[1], obj = r[3], sp = r[4], bp = r[5], item = r[6], i = r[7];
    byte *s = address(h, 6, sp - 72, 144);
    u32 a, d, index, last, used = 0;
    do {
        index = get_u32(s+84);
        set_u32(s+16, bp);
        set_u32(s+12, item);
        set_u32(s+8, i);
        set_u32(s+4, index);
        set_u32(s, h->leaf);
        u32 table = get_u32(address(h, 0, c+20, 4));
        const byte *p = address(h, 1, table + get_u32(s+4)*32, 16);
        require(get_u32(s) == h->leaf);
        const byte *v = address(h, 2, get_u32(s+76), 12);
        float z, value = dot(p, v, &z) + get_f32(p+12);
        set_f32(s+76, value);
        value = get_f32(s+76);
        if (value < 0) {
            last = 72;
            used += 58;
        } else {
            float dist = value;
            set_u32(s+4, obj);
            v = address(h, 3, get_u32(s+80), 12);
            set_f32(s+76, dot(p, v, &z));
            set_f32(s+76, -get_f32(s+76));
            value = get_f32(s+76);
            require(value < dist);
            obj = get_u32(s+4);
            extended(r, 82, z);
            last = 138;
            used += 79;
        }
        extended(r, 84, value);
        extended(r, 86, value);
        i = get_u32(s+8)+1;
        bp = get_u32(s+16);
        require(get_u32(s+72) == h->site && i < get_u32(s+132));
        item = i*32 + get_u32(address(h, 4, obj+36, 4));
        index = get_u32(address(h, 5, item+28, 4));
        require(index != UINT32_MAX);
        c = get_u32(s+140);
        d = get_u32(s+136);
        set_u32(s+92, c);
        set_u32(s+88, d);
        set_u32(s+84, index);
        a = get_u32(s+128);
        set_u32(s+80, bp);
        set_u32(s+76, a);
        c = obj;
        set_u32(s+72, h->site);
    } while (used < budget);
    r[0]=a; r[1]=c; r[2]=d; r[3]=obj; r[5]=bp; r[6]=item; r[7]=i;
    subtract32(r, index, UINT32_MAX);
    r[60] = (r[60] & 0xb8ff) | 256;
    r[68] = r[16] + last;
    r[69] = sp+4;
    r[70] = 0x5d8;
    return used;
}

static u32 scan(Heap *h, u64 *r, u32 budget) {
    u64 at=r[11], end=r[6], found;
    u32 used=0;
    do {
        found = get_u64(address(h, 0, at+24, 8));
        require(found != r[3]);
        at += 40;
        require(at != end);
        used += 7;
    } while (used < budget);
    r[9]=at-32; r[10]=found; r[11]=at;
    u64 x=at^end, d=at-end;
    r[17]=at<end; r[18]=parity((u32)d); r[19]=((x^d)>>4)&1;
    r[20]=!d; r[21]=d>>63; r[22]=(x&(at^d))>>63;
    return used;
}

static int16_t pcm(const byte *p) {
    int16_t sample;
    memcpy(&sample, p, 2);
    return sample;
}

static u32 stereo(Heap *h, u64 *r, u32 budget) {
    byte *pos=address(h,2,r[7],8);
    const byte *step=address(h,0,r[6],8);
    float scale=get_f32((byte *)(r+48)), fraction=get_f32((byte *)(r+50));
    u32 count=r[5], used=0, index=0, sample=0;
    u64 dst=r[11], phase=0, prior[4];
    float lanes[11];
    do {
        phase=get_u64(pos);
        for (int i=0; i<4; ++i) {
            index=(u32)(phase>>32)*2;
            const byte *p=address(h,1,r[10]+(u64)index*2,8);
            float t=(float)(u32)phase*fraction, u=1.0f-t;
            float left=pcm(p+4)*scale*t + pcm(p)*scale*u;
            int16_t current=pcm(p+2);
            sample=(u32)current;
            float tail=current*scale*u;
            lanes[10-2*i]=left;
            lanes[i==3?1:9-2*i]=pcm(p+6)*scale*t + tail;
            lanes[2]=t; lanes[3]=u; lanes[0]=tail;
            prior[i]=phase;
            phase+=get_u64(step);
            set_u64(pos,phase);
        }
        byte *out=address(h,3,dst,32);
        for (int i=0;i<8;++i) set_f32(out+4*i,lanes[i==7?1:10-i]);
        dst+=32;
        require(--count != 0);
        used+=155;
    } while (used<budget);
    r[0]=sample; r[1]=phase; r[2]=index; r[5]=count;
    r[8]=prior[3]; r[9]=prior[2]; r[11]=dst;
    subtract32(r,count+1,1);
    for (int i=0;i<11;++i) {
        r[26+2*i]=get_u32((byte *)(lanes+i));
        r[27+2*i]=0;
    }
    return used;
}

typedef struct {
    u32 budget;
    u64 before[126], expected[126];
    byte *source, *result;
} Window;

static double measure(Heap *h, const Window *windows, u32 n, u32 repeats, u32 trips,
                      u32 (*run)(Heap *, u64 *, u32)) {
    u64 ticks=0, frame[126];
    for (u32 i=0;i<repeats;++i) for (u32 j=0;j<n;++j) {
        const Window *w=windows+j;
        memcpy(frame,w->before,sizeof(frame));
        memcpy(h->data,w->source,h->size);
        u64 begin=now();
        u32 retired=run(h,frame,w->budget);
        ticks+=now()-begin;
        require(retired==w->budget);
        for (u32 k=0;k<126;++k) if (w->expected[k]!=frame[k]) {
            fprintf(stderr,"Native window %u differs at frame[%u]\n",j,k);
            exit(1);
        }
        require(!memcmp(h->data,w->result,h->size));
    }
    return ticks*nanos()/repeats/trips;
}

int main(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    Heap h={0};
    require(read_word()==0x504d4301);
    u32 kind=read_word(), n=read_word(), trips=read_word(), size=read_word();
    u32 rounds=read_word(), repeats=read_word(), warmup=read_word();
    h.site=read_word(); h.leaf=read_word();
    u32 slots=read_word();
    require(kind>=1 && kind<=3 && slots==(kind==1?7:kind==2?1:4));
    require(n>0 && n<=65536 && size>=4096 && size<=128*4096 &&
            (u64)size*n<=128*1024*1024 && trips>=n && trips<=65536);
    require(rounds<=10000 && repeats>0 && repeats<=100000 && warmup<=100000);
    for (u32 i=0;i<slots;++i) {
        Slot *s=&h.slots[i];
        s->n=read_word();
        require(s->n<=128);
        for (u32 j=0;j<s->n;++j) {
            read_bytes(s->page+j,8);
            read_bytes(s->bias+j,8);
        }
    }
    h.data=malloc(h.size=size);
    Window *windows=calloc(n,sizeof(Window));
    require(h.data && windows);
    for (u32 i=0;i<n;++i) {
        Window *w=windows+i;
        w->budget=read_word();
        require(w->budget && w->budget<=65536);
        w->source=malloc(size);
        w->result=malloc(size);
        require(w->source && w->result);
        read_bytes(w->before,sizeof(w->before));
        read_bytes(w->expected,sizeof(w->expected));
        read_bytes(w->source,size);
        read_bytes(w->result,size);
    }
    require(getchar()==EOF);
    u32 (*run)(Heap *,u64 *,u32) = kind==1?plane:kind==2?scan:stereo;
    printf("{\"firstNs\":%.6f,\"tickNs\":%.6f,\"ns\":[",measure(&h,windows,n,1,trips,run),nanos());
    if (warmup) measure(&h,windows,n,warmup,trips,run);
    for (u32 i=0;i<rounds;++i) {
        printf("%s%.6f",i?",":"",measure(&h,windows,n,repeats,trips,run));
    }
    puts("]}");
    for (u32 i=0;i<n;++i) {
        free(windows[i].source);
        free(windows[i].result);
    }
    free(h.data);
    free(windows);
    return 0;
}
