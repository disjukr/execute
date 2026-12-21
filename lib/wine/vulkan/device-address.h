/* SPDX-License-Identifier: GPL-2.0-or-later
 * WebGPU has no native pointers. The renderer resolves a device-local
 * buffer ID and a byte offset when executing PhysicalStorageBuffer loads.
 * Never expose a guest or host virtual address to a shader. */
API VkDeviceAddress CALL kw_vkGetBufferDeviceAddress(VkDevice dh, const VkBufferDeviceAddressInfo *info)
{
    struct kw_device *d = DEV(dh);
    struct kw_buffer *b = HANDLE(struct kw_buffer, info->buffer);
    if (!b || !b->mem || !(b->usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT))
        return 0;

    pthread_mutex_lock(&d->mu);
    if (!b->addressed) {
        struct jb j = {0};
        jb_printf(&j, "{\"op\":\"vkGetBufferDeviceAddress\",\"buffer\":%u}", b->id);
        send_msg(d, &j, NULL, 0);
        b->addressed = 1;
    }
    pthread_mutex_unlock(&d->mu);
    return (VkDeviceAddress)b->id << 32;
}
