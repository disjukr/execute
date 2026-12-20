/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Resource-free queries use the same ICD calculations as existing objects.
 * No host resource ID, memory binding or WebGPU allocation is needed. */
static void kw_dedicated_requirements(void *chain)
{
    for (VkBaseOutStructure *next=chain;next;next=next->pNext) {
        if (next->sType==VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS) {
            VkMemoryDedicatedRequirements *dedicated=(void *)next;
            dedicated->prefersDedicatedAllocation=VK_FALSE;
            dedicated->requiresDedicatedAllocation=VK_FALSE;
        }
    }
}

API void CALL kw_vkGetDeviceBufferMemoryRequirements(VkDevice device,
        const VkDeviceBufferMemoryRequirements *query,VkMemoryRequirements2 *result)
{
    const VkBufferCreateInfo *info=query->pCreateInfo;
    struct kw_buffer buffer={.size=info->size,.usage=info->usage};
    kw_vkGetBufferMemoryRequirements(device,(VkBuffer)(uintptr_t)&buffer,&result->memoryRequirements);
    kw_dedicated_requirements(result->pNext);
}

API void CALL kw_vkGetDeviceImageMemoryRequirements(VkDevice device,
        const VkDeviceImageMemoryRequirements *query,VkMemoryRequirements2 *result)
{
    const VkImageCreateInfo *info=query->pCreateInfo;
    struct kw_image image={.format=info->format,.extent=info->extent};
    kw_vkGetImageMemoryRequirements(device,(VkImage)(uintptr_t)&image,&result->memoryRequirements);
    kw_dedicated_requirements(result->pNext);
}

API void CALL kw_vkGetDeviceImageSparseMemoryRequirements(VkDevice device,
        const VkDeviceImageMemoryRequirements *query,uint32_t *count,VkSparseImageMemoryRequirements2 *result)
{
    /* This device exposes no sparse image formats. */
    *count=0;
}
