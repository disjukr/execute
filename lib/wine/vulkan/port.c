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

#include "kw-protocol.inc"

struct kw_link *link_open(void)
{
    struct kw_link *l = calloc(1, sizeof *l);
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
    GuiRequest(NULL, 0xffff0120u, CLOSE, &packet);
    while (l->done) {
        struct kw_reply *next = l->done->next;
        reply_free(l->done);
        l->done = next;
    }
    free(l);
}

static struct kw_reply *receive(struct kw_link *l, uint32_t id, uint32_t size)
{
    if (size < 8) return NULL;
    uint32_t *frame = malloc(size);
    struct vk_packet packet = {l->fd, id, size, 0, frame};
    struct kw_reply *rep = NULL;
    if (!frame || GuiRequest(NULL, 0xffff0120u, RECEIVE, &packet) != 1 ||
        frame[0] != size - 8 || frame[1] > frame[0]) goto done;
    uint32_t len = frame[1], padded = (len + 3) & ~3u;
    if (padded > frame[0]) goto done;
    rep = calloc(1, sizeof *rep);
    if (!rep) goto done;
    rep->r = id;
    rep->json = malloc(len + 1);
    rep->binlen = frame[0] - padded;
    if (rep->binlen) rep->bin = malloc(rep->binlen);
    if (!rep->json || (rep->binlen && !rep->bin)) {
        reply_free(rep);
        rep = NULL;
        goto done;
    }
    memcpy(rep->json, frame + 2, len);
    rep->json[len] = 0;
    if (rep->binlen) memcpy(rep->bin, (char *)(frame + 2) + padded, rep->binlen);
done:
    free(frame);
    return rep;
}

static uint32_t send_frame(struct kw_link *l, HWND hwnd, struct jb *msg, const void *bin, size_t size, int want)
{
    pthread_mutex_lock(&l->send_mu);
    uint32_t id = 0;
    if (l->dead) goto done;
    if (want) {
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
    struct vk_packet packet = {l->fd, id, (uint32_t)msg->n, (uint32_t)size, msg->p, bin};
    unsigned result = GuiRequest(hwnd, 0xffff0120u, SEND, &packet);
    if (want) {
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
    return send_frame(l, NULL, b, bin, n, want);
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
    return link_wait(l, send_frame(l, hwnd, b, NULL, 0, 1));
}
