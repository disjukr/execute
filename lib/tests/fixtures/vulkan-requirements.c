/* Compare allocation planning with the actual objects on a guest device. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define VK_NO_PROTOTYPES
#include <wine/vulkan.h>

#define PROC(name) PFN_##name name=(void *)GetProcAddress(library,#name); if (!name) ExitProcess(2)
#include "vulkan-compute.h"
#include "vulkan-graphics.h"

static BOOL matches(VkMemoryRequirements planned,VkMemoryRequirements actual)
{
    return planned.size && planned.alignment && planned.memoryTypeBits &&
        planned.size==actual.size && planned.alignment==actual.alignment &&
        planned.memoryTypeBits==actual.memoryTypeBits;
}

void start(void)
{
    HMODULE library=LoadLibraryW(L"vulkan-1.dll");
    if (!library) ExitProcess(1);
    PROC(vkCreateInstance);
    PROC(vkDestroyInstance);
    PROC(vkEnumeratePhysicalDevices);
    PROC(vkGetDeviceProcAddr);
    PROC(vkCreateDevice);
    PROC(vkDestroyDevice);
    PROC(vkCreateBuffer);
    PROC(vkDestroyBuffer);
    PROC(vkGetBufferMemoryRequirements);
    PROC(vkGetDeviceBufferMemoryRequirements);
    PROC(vkCreateImage);
    PROC(vkDestroyImage);
    PROC(vkGetImageMemoryRequirements);
    PROC(vkGetDeviceImageMemoryRequirements);
    PROC(vkGetDeviceImageSparseMemoryRequirements);
    PROC(vkGetPhysicalDeviceProperties);
    PROC(vkGetPhysicalDeviceFeatures2);
    PROC(vkCreatePipelineCache);
    PROC(vkGetPipelineCacheData);
    PROC(vkDestroyPipelineCache);
    VkInstance instance;
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    if (vkCreateInstance(&ci,NULL,&instance)!=VK_SUCCESS) ExitProcess(3);
    uint32_t count=1;
    VkPhysicalDevice adapter;
    if (vkEnumeratePhysicalDevices(instance,&count,&adapter)<0 || count!=1) ExitProcess(4);
    float priority=1;
    VkDeviceQueueCreateInfo queue={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueCount=1,.pQueuePriorities=&priority};
    VkPhysicalDeviceProvokingVertexFeaturesEXT provoking={
        .sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
    VkPhysicalDeviceDynamicRenderingFeatures rendering={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES,
        .pNext=&provoking};
    VkPhysicalDeviceBufferDeviceAddressFeatures address={
        .sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,.pNext=&rendering};
    VkPhysicalDeviceFeatures2 features={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,.pNext=&address};
    vkGetPhysicalDeviceFeatures2(adapter,&features);
    if (!address.bufferDeviceAddress || !rendering.dynamicRendering || !features.features.logicOp) ExitProcess(48);
    if (!features.features.geometryShader || !features.features.multiViewport ||
        !features.features.vertexPipelineStoresAndAtomics || !provoking.provokingVertexLast) ExitProcess(49);
    VkPhysicalDeviceFeatures enabled={.logicOp=VK_TRUE,.geometryShader=VK_TRUE,.multiViewport=VK_TRUE,.multiDrawIndirect=VK_TRUE,
        .vertexPipelineStoresAndAtomics=VK_TRUE,.fragmentStoresAndAtomics=VK_TRUE};
    const char *extension=VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME;
    VkDeviceCreateInfo create={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.pNext=&address,
        .enabledExtensionCount=1,.ppEnabledExtensionNames=&extension,
        .queueCreateInfoCount=1,.pQueueCreateInfos=&queue,.pEnabledFeatures=&enabled};
    VkDevice device;
    if (vkCreateDevice(adapter,&create,NULL,&device)!=VK_SUCCESS) ExitProcess(5);
    if (!vkGetDeviceProcAddr(device,"vkGetDeviceImageMemoryRequirements") ||
        !vkGetDeviceProcAddr(device,"vkGetDeviceBufferMemoryRequirements")) ExitProcess(6);

    VkPipelineCacheCreateInfo cacheInfo={.sType=VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    VkPipelineCache cache;
    size_t size;
    VkPipelineCacheHeaderVersionOne header={0};
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(adapter,&props);
    if (vkCreatePipelineCache(device,&cacheInfo,NULL,&cache)!=VK_SUCCESS ||
        vkGetPipelineCacheData(device,cache,&size,NULL)!=VK_SUCCESS || size!=sizeof(header)) ExitProcess(25);
    size--;
    if (vkGetPipelineCacheData(device,cache,&size,&header)!=VK_INCOMPLETE ||
        size || header.headerSize) ExitProcess(26);
    size=sizeof(header);
    if (vkGetPipelineCacheData(device,cache,&size,&header)!=VK_SUCCESS ||
        size!=sizeof(header) || header.headerSize!=size ||
        header.headerVersion!=VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
        header.vendorID!=props.vendorID || header.deviceID!=props.deviceID) ExitProcess(27);
    for (int i=0;i<VK_UUID_SIZE;i++)
        if (header.pipelineCacheUUID[i]!=props.pipelineCacheUUID[i]) ExitProcess(28);
    vkDestroyPipelineCache(device,cache,NULL);

    VkMemoryDedicatedRequirements dedicated={.sType=VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 planned={.sType=VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2,.pNext=&dedicated};
    VkMemoryRequirements actual;
    VkBufferCreateInfo bufferInfo={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkDeviceBufferMemoryRequirements b={.sType=VK_STRUCTURE_TYPE_DEVICE_BUFFER_MEMORY_REQUIREMENTS,.pCreateInfo=&bufferInfo};
    const uint32_t sizes[]={1,255,256,257,65537};
    for (int i=0;i<ARRAYSIZE(sizes);i++) {
        VkBuffer buffer;
        bufferInfo.size=sizes[i];
        dedicated.requiresDedicatedAllocation=dedicated.prefersDedicatedAllocation=VK_TRUE;
        vkGetDeviceBufferMemoryRequirements(device,&b,&planned);
        if (vkCreateBuffer(device,&bufferInfo,NULL,&buffer)!=VK_SUCCESS) ExitProcess(7);
        vkGetBufferMemoryRequirements(device,buffer,&actual);
        if (planned.memoryRequirements.size<sizes[i] || !matches(planned.memoryRequirements,actual) ||
            dedicated.requiresDedicatedAllocation || dedicated.prefersDedicatedAllocation) ExitProcess(8);
        vkDestroyBuffer(device,buffer,NULL);
    }
    VkImageCreateInfo imageInfo={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType=VK_IMAGE_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,.extent={31,17,1},
        .mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_SAMPLED_BIT};
    VkDeviceImageMemoryRequirements i={.sType=VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS,.pCreateInfo=&imageInfo};
    VkImage image;
    dedicated.requiresDedicatedAllocation=dedicated.prefersDedicatedAllocation=VK_TRUE;
    vkGetDeviceImageMemoryRequirements(device,&i,&planned);
    if (vkCreateImage(device,&imageInfo,NULL,&image)!=VK_SUCCESS) ExitProcess(9);
    vkGetImageMemoryRequirements(device,image,&actual);
    if (!matches(planned.memoryRequirements,actual) || dedicated.requiresDedicatedAllocation ||
        dedicated.prefersDedicatedAllocation || planned.pNext!=&dedicated) ExitProcess(10);
    count=123;
    vkGetDeviceImageSparseMemoryRequirements(device,&i,&count,NULL);
    if (count) ExitProcess(11);
    vkDestroyImage(device,image,NULL);
    check_compute(library,device,adapter);
    check_graphics(library,device,adapter);
    vkDestroyDevice(device,NULL);
    vkDestroyInstance(instance,NULL);
    ExitProcess(42);
}
