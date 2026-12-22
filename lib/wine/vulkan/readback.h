/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Win32 link_send receives the whole reply synchronously. Pack the dirty
 * ranges in one staging buffer instead of mapping once per range. The caller
 * holds d->mu from range selection through the merge, so the bindings stay
 * live. merge_read still protects CPU writes made through the mapped pointer. */
static void win_read_buffers(struct kw_device *d, int count, struct kw_buffer **buffers,
                             uint64_t *offsets, uint64_t *sizes)
{
    /* Two frame words and the longest padded {"r":4294967295} reply. */
    uint64_t limit = (UINT32_MAX - 8u - 16u) & ~3u;
    if (d->pd->max_buffer < limit) limit = d->pd->max_buffer & ~3ull;
    if (!limit) {
        link_lose(d->link, "no room for a Vulkan staging buffer");
        return;
    }
    for (int i = 0; i < count && !d->link->dead;) {
        struct jb j = {0};
        uint64_t total = 0;
        JS(&j, "{\"op\":\"readBuffers\",\"ranges\":[");
        for (int k = i; k < count && total < limit; ++k) {
            uint64_t len = sizes[k] < limit - total ? sizes[k] : limit - total;
            jb_printf(&j, "%s[%u,%llu,%llu]", k == i ? "" : ",", buffers[k]->id,
                      (unsigned long long)offsets[k], (unsigned long long)len);
            total += len;
        }
        JS(&j, "]}");
        struct kw_reply *rep = link_call(d->link, &j, NULL, 0);
        jb_free(&j);
        if (kw_reply_lost(d->link, rep, "reading back buffers the GPU wrote")) {
            reply_free(rep);
            return;
        }
        if (!rep->bin || rep->binlen != total) {
            reply_free(rep);
            link_lose(d->link, "incomplete Vulkan buffer readback");
            return;
        }
        kw_stats.read_bytes += total;
        for (uint64_t used = 0; used < total;) {
            struct kw_buffer *b = buffers[i];
            uint64_t at = b->offset + offsets[i];
            uint64_t len = sizes[i] < total - used ? sizes[i] : total - used;
            /* The last GPU word can include padding outside the VkBuffer. */
            uint64_t size = b->size - offsets[i];
            if (size > len) size = len;
            merge_read(b->mem->shadow + at, b->mem->sent ? b->mem->sent + at : NULL, rep->bin + used, size);
            used += len;
            offsets[i] += len;
            sizes[i] -= len;
            if (!sizes[i]) ++i;
        }
        reply_free(rep);
    }
}
