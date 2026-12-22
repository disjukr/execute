// SPDX-License-Identifier: GPL-2.0-or-later
// Windows transport for unkernel kwvk. Each link belongs to one guest process.
// A synchronous host call finishes a reply before returning the submission ID.
#include "kwvk.h"

unsigned GuiRequest(HWND, unsigned, unsigned, const void *);
enum vk_message { OPEN = 1, SEND, RECEIVE, CLOSE };
struct vk_packet {
    uint32_t id, reply, length, binary_length;
    void *data;
    const void *binary;
};

int kw_vsnprintf(char *out, size_t size, const char *format, va_list args)
{
    return __stdio_common_vsprintf(2, out, size, format, NULL, args);
}
int kw_snprintf(char *out, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = kw_vsnprintf(out, size, format, args);
    va_end(args);
    return length;
}
uint64_t kw_physical_memory(void)
{
    MEMORYSTATUSEX m = { sizeof m };
    return GlobalMemoryStatusEx(&m) ? m.ullTotalPhys : 0;
}
int64_t kw_now(void)
{
    LARGE_INTEGER counter, frequency;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return counter.QuadPart / frequency.QuadPart * 1000000000 +
           counter.QuadPart % frequency.QuadPart * 1000000000 / frequency.QuadPart;
}
void kw_stats_tick(void)
{
    char stats[160];
    snprintf(stats, sizeof stats, "kwvk submitted %lld command batches, presented %lld frames",
             (long long)kw_stats.submits, (long long)kw_stats.presents);
    OutputDebugStringA(stats);
}
void *memmem(const void *haystack, size_t n, const void *needle, size_t len)
{
    if (n < len) return NULL;
    for (size_t i = 0; i <= n - len; ++i) {
        char *s = (char *)haystack + i;
        if (!memcmp(s, needle, len)) return s;
    }
    return NULL;
}
void kw_err(const char *fmt, ...)
{
    char message[1024] = {0};
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof message, fmt, args);
    va_end(args);
    OutputDebugStringA(message);
}
void kw_log(const char *fmt, ...)
{
    if (!getenv("KWVK_DEBUG")) return;
    va_list args;
    va_start(args, fmt);
    char message[1024] = {0};
    vsnprintf(message, sizeof message, fmt, args);
    va_end(args);
    OutputDebugStringA(message);
}

/* Command fields are literal JSON, integer IDs, byte offsets and constant
 * strings. Append these directly instead of running the CRT's general
 * formatting machinery for every draw. Leave other formats to jb_printf. */
static int append_fields(struct jb *b, const char *fmt, va_list args)
{
    const size_t start = b->n;
    while (*fmt) {
        const char *literal = fmt;
        while (*fmt && *fmt != '%') ++fmt;
        if (fmt != literal) jb_put(b, literal, fmt - literal);
        if (!*fmt) break;
        ++fmt;
        if (*fmt == 'u') jb_u64(b, va_arg(args, unsigned));
        else if (*fmt == 'd') jb_i64(b, va_arg(args, int));
        else if (*fmt == 's') {
            const char *s = va_arg(args, const char *);
            if (!s) goto fallback;
            jb_put(b, s, strlen(s));
        } else if (*fmt == 'z' && fmt[1] == 'u') {
            jb_u64(b, va_arg(args, size_t));
            ++fmt;
        } else if (*fmt == 'l' && fmt[1] == 'l' && fmt[2] == 'u') {
            jb_u64(b, va_arg(args, unsigned long long));
            fmt += 2;
        } else goto fallback;
        ++fmt;
    }
    return 1;
fallback:
    b->n = start;
    if (b->p) b->p[start] = 0;
    return 0;
}

/* The ICD uses %.9g. Integer viewport coordinates, depth bounds and
 * clear values with at most nine digits have an exact decimal form.
 * Keep signed zero and let the CRT handle fractions and exponents. */
static int append_integral_float(struct jb *b, double value)
{
    if (!(value >= -999999999 && value <= 999999999)) return 0;
    int integer = (int)value;
    if (value != integer) return 0;
    if (!integer && signbit(value)) JS(b, "-0");
    else jb_i64(b, integer);
    return 1;
}

#include "kw-protocol.inc"

/* A Win32 request crosses two worker boundaries. Coalesce consecutive
 * one-way resource messages on the link while holding send_mu. Stage up
 * to one Win32 allocation granule. Larger packets still go directly. */
struct win_link {
    struct kw_link link;
    uint32_t used;
    unsigned char pending[64 * 1024];
};
static int flush_frames(struct win_link *w)
{
    if (!w->used) return 1;
    static char batch[] = "{\"op\":\"batch\"}";
    struct vk_packet packet = {w->link.fd, 0, sizeof(batch)-1, w->used, batch, w->pending};
    w->used = 0;
    return GuiRequest(NULL, 0xffff0120u, SEND, &packet) == 1;
}

struct kw_link *link_open(void)
{
    struct kw_link *l = calloc(1, sizeof(struct win_link));
    if (!l) return NULL;
    l->fd = GuiRequest(NULL, 0xffff0120u, OPEN, NULL);
    if (l->fd <= 0) {
        free(l);
        return NULL;
    }
    l->next_id = l->next_r = 1;
    return l;
}
void link_close(struct kw_link *l)
{
    struct vk_packet packet = {l->fd};
    if (!l->dead) flush_frames((struct win_link *)l);
    GuiRequest(NULL, 0xffff0120u, CLOSE, &packet);
    while (l->done) {
        struct kw_reply *next = l->done->next;
        reply_free(l->done);
        l->done = next;
    }
    free(l);
}

/* The link owns a reply and its payload as one allocation. The driver
 * only borrows json and bin until it releases that reply. */
void reply_free(struct kw_reply *rep)
{
    free(rep);
}

static struct kw_reply *receive(struct kw_link *l, uint32_t id, uint32_t size)
{
    if (size < 8) return NULL;
    struct kw_reply *rep = malloc(sizeof(*rep) + size);
    if (!rep) return NULL;
    uint32_t *frame = (uint32_t *)(rep + 1);
    struct vk_packet packet = {l->fd, id, size, 0, frame};
    if (GuiRequest(NULL, 0xffff0120u, RECEIVE, &packet) != 1 ||
        frame[0] != size - 8 || frame[1] > frame[0]) goto failed;
    uint32_t len = frame[1], padded = (len + 3) & ~3u;
    if (padded > frame[0]) goto failed;
    rep->r = id;
    rep->next = NULL;
    rep->binlen = frame[0] - padded;
    rep->bin = rep->binlen ? (uint8_t *)(frame + 2) + padded : NULL;
    /* Reuse the header for NUL termination even if JSON ends exactly
     * on a word boundary. Keep the potentially large binary in place. */
    rep->json = (char *)frame;
    memmove(rep->json, frame + 2, len);
    rep->json[len] = 0;
    return rep;
failed:
    free(rep);
    return NULL;
}

enum delivery { DEFER_RESOURCE, SEND_NOW, GET_REPLY };
static uint32_t send_frame(struct kw_link *l, HWND hwnd, struct jb *msg, const void *bin, size_t size, enum delivery mode)
{
    struct win_link *w = (struct win_link *)l;
    pthread_mutex_lock(&l->send_mu);
    uint32_t id = 0;
    if (l->dead) goto done;
    if (mode == GET_REPLY) {
        if (!l->next_r) ++l->next_r;
        id = l->next_r++;
        if (!msg->n || msg->p[msg->n - 1] != '}') goto failed;
        --msg->n;
        jb_printf(msg, ",\"r\":%u}", id);
    }
    /* The transport returns the complete frame length as a DWORD. Include
     * the two header words and pad only the JSON portion to a word. */
    if (msg->n > UINT32_MAX || size > UINT32_MAX ||
        8 + ((msg->n + 3) & ~(size_t)3) + size > UINT32_MAX) goto failed;
    const size_t padded = (msg->n + 3) & ~(size_t)3, bytes = 8 + padded + size;
    if (mode == DEFER_RESOURCE && bytes <= sizeof(w->pending)) {
        if (bytes > sizeof(w->pending) - w->used && !flush_frames(w)) goto failed;
        unsigned char *dst = w->pending + w->used;
        uint32_t header[] = {(uint32_t)bytes - 8, (uint32_t)msg->n};
        memcpy(dst, header, 8);
        memcpy(dst + 8, msg->p, msg->n);
        if (padded != msg->n) memset(dst + 8 + msg->n, 0, padded - msg->n);
        if (size) memcpy(dst + 8 + padded, bin, size);
        w->used += bytes;
        if (w->used == sizeof(w->pending) && !flush_frames(w)) goto failed;
        goto done;
    }
    if (!flush_frames(w)) goto failed;
    struct vk_packet packet = {l->fd, id, (uint32_t)msg->n, (uint32_t)size, msg->p, bin};
    unsigned result = GuiRequest(hwnd, 0xffff0120u, SEND, &packet);
    if (mode == GET_REPLY) {
        struct kw_reply *rep = receive(l, id, result);
        if (!rep) goto failed;
        pthread_mutex_lock(&l->mu);
        rep->next = l->done;
        l->done = rep;
        pthread_mutex_unlock(&l->mu);
    } else if (result != 1) goto failed;
    goto done;
failed:
    link_lose(l, "Win32 transport failed");
done:
    pthread_mutex_unlock(&l->send_mu);
    return id;
}

uint32_t link_send(struct kw_link *l, struct jb *b, const void *bin, size_t n, int want)
{
    return send_frame(l, NULL, b, bin, n, want ? GET_REPLY : DEFER_RESOURCE);
}
uint32_t kw_submit_now(struct kw_link *l, struct jb *b, const struct jb *payload, int want)
{
    /* A queue submission must make progress even without a fence or a
     * subsequent host call. Do not delay it until the next resource. */
    return send_frame(l, NULL, b, payload->p, payload->n, want ? GET_REPLY : SEND_NOW);
}
struct kw_reply *link_wait(struct kw_link *l, uint32_t r)
{
    pthread_mutex_lock(&l->mu);
    struct kw_reply *rep = take(l, r, 1);
    pthread_mutex_unlock(&l->mu);
    return rep;
}
struct kw_reply *link_wait_timeout(struct kw_link *l, uint32_t r, int64_t timeout_ns, int *timed_out)
{
    *timed_out = 0;
    return link_wait(l, r);
}
int link_poll(struct kw_link *l, uint32_t r)
{
    pthread_mutex_lock(&l->mu);
    int ready = take(l, r, 0) != NULL;
    pthread_mutex_unlock(&l->mu);
    return ready;
}
struct kw_reply *link_call(struct kw_link *l, struct jb *b, const void *bin, size_t n)
{
    return link_wait(l, link_send(l, b, bin, n, 1));
}
struct kw_reply *kw_present(struct kw_link *l, HWND hwnd, struct jb *b)
{
    return link_wait(l, send_frame(l, hwnd, b, NULL, 0, GET_REPLY));
}
