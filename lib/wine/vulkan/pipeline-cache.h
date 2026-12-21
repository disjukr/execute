/* SPDX-License-Identifier: GPL-2.0-or-later
 * WebGPU manages compiled pipeline data internally. Even an empty Vulkan
 * cache serializes a versioned header with the physical device's UUID. */
API VkResult CALL kw_vkGetPipelineCacheData(VkDevice device,VkPipelineCache cache,
                                          size_t *size,void *data)
{
    const VkPhysicalDeviceProperties *props=&DEV(device)->pd->props;
    VkPipelineCacheHeaderVersionOne header={sizeof(header),VK_PIPELINE_CACHE_HEADER_VERSION_ONE,
                                           props->vendorID,props->deviceID};
    (void)cache;
    if (data) {
        if (*size<sizeof(header)) {
            *size=0;
            return VK_INCOMPLETE;
        }
        memcpy(header.pipelineCacheUUID,props->pipelineCacheUUID,VK_UUID_SIZE);
        memcpy(data,&header,sizeof(header));
    }
    *size=sizeof(header);
    return VK_SUCCESS;
}
