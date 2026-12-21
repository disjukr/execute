/* SPDX-License-Identifier: MIT
 * Off-screen color readback from the guest Vulkan graphics queue. */
#include "spirv-graphics.inc"

static VkDeviceMemory allocation(HMODULE library,VkDevice device,VkPhysicalDevice adapter,
                                 VkMemoryRequirements req,VkMemoryPropertyFlags flags)
{
    PROC(vkGetPhysicalDeviceMemoryProperties);
    PROC(vkAllocateMemory);
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(adapter,&props);
    VkMemoryAllocateInfo info={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size};
    VkDeviceMemory memory;
    for (uint32_t i=0;i<props.memoryTypeCount;i++) {
        if (!(req.memoryTypeBits&(1u<<i)) || (props.memoryTypes[i].propertyFlags&flags)!=flags) continue;
        info.memoryTypeIndex=i;
        if (vkAllocateMemory(device,&info,NULL,&memory)==VK_SUCCESS) return memory;
    }
    ExitProcess(50);
}

static VkShaderModule shader_module(HMODULE library,VkDevice device,const uint32_t *code,size_t size)
{
    PROC(vkCreateShaderModule);
    VkShaderModuleCreateInfo info={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=size,.pCode=code};
    VkShaderModule module;
    if (vkCreateShaderModule(device,&info,NULL,&module)) ExitProcess(51);
    return module;
}

static void check_graphics(HMODULE library,VkDevice device,VkPhysicalDevice adapter)
{
    PROC(vkCreateImage);
    PROC(vkGetImageMemoryRequirements);
    PROC(vkBindImageMemory);
    PROC(vkCreateImageView);
    PROC(vkCreateBuffer);
    PROC(vkGetBufferMemoryRequirements);
    PROC(vkBindBufferMemory);
    PROC(vkMapMemory);
    PROC(vkCreatePipelineLayout);
    PROC(vkCreateGraphicsPipelines);
    PROC(vkCreateCommandPool);
    PROC(vkAllocateCommandBuffers);
    PROC(vkBeginCommandBuffer);
    PROC(vkCmdBeginRendering);
    PROC(vkCmdBindPipeline);
    PROC(vkCmdBindVertexBuffers);
    PROC(vkCmdSetScissor);
    PROC(vkCmdDraw);
    PROC(vkCmdEndRendering);
    PROC(vkCmdPipelineBarrier);
    PROC(vkCmdCopyImageToBuffer);
    PROC(vkEndCommandBuffer);
    PROC(vkGetDeviceQueue);
    PROC(vkQueueSubmit);
    PROC(vkQueueWaitIdle);
    PROC(vkDestroyCommandPool);
    PROC(vkDestroyPipeline);
    PROC(vkDestroyShaderModule);
    PROC(vkDestroyPipelineLayout);
    PROC(vkUnmapMemory);
    PROC(vkDestroyBuffer);
    PROC(vkDestroyImageView);
    PROC(vkDestroyImage);
    PROC(vkFreeMemory);

    enum { W=16,H=8,READ=256 };
    VkImageCreateInfo imageInfo={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType=VK_IMAGE_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,.extent={W,H,1},
        .mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
    VkImage image;
    VkMemoryRequirements req;
    if (vkCreateImage(device,&imageInfo,NULL,&image)) ExitProcess(52);
    vkGetImageMemoryRequirements(device,image,&req);
    VkDeviceMemory pixels=allocation(library,device,adapter,req,0);
    VkImageViewCreateInfo viewInfo={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=imageInfo.format,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VkImageView view;
    if (vkBindImageMemory(device,image,pixels,0) || vkCreateImageView(device,&viewInfo,NULL,&view)) ExitProcess(53);

    VkBufferCreateInfo bufferInfo={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=READ+W*H*4,
        .usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkBuffer buffer;
    if (vkCreateBuffer(device,&bufferInfo,NULL,&buffer)) ExitProcess(54);
    vkGetBufferMemoryRequirements(device,buffer,&req);
    VkDeviceMemory host=allocation(library,device,adapter,req,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    uint32_t *mapped;
    if (vkBindBufferMemory(device,buffer,host,0) ||
        vkMapMemory(device,host,0,req.size,0,(void **)&mapped)) ExitProcess(55);
    static const float vertices[]={-1,-1,0,1, 3,-1,0,1, -1,3,0,1};
    for (uint32_t i=0;i<12;i++) ((float *)mapped)[i]=vertices[i];

    VkPipelineLayoutCreateInfo plan={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout layout;
    if (vkCreatePipelineLayout(device,&plan,NULL,&layout)) ExitProcess(56);
    VkPipelineShaderStageCreateInfo stages[]={
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.pName="main",
         .module=shader_module(library,device,packedVertex,sizeof(packedVertex))},
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.pName="main",
         .module=shader_module(library,device,solidFragment,sizeof(solidFragment))},
    };
    VkVertexInputBindingDescription binding={0,16,VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attribute={0,0,VK_FORMAT_R32G32B32A32_SFLOAT,0};
    VkPipelineVertexInputStateCreateInfo vi={.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount=1,.pVertexBindingDescriptions=&binding,
        .vertexAttributeDescriptionCount=1,.pVertexAttributeDescriptions=&attribute};
    VkPipelineInputAssemblyStateCreateInfo ia={.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport viewport={0,0,W,H,0,1};
    VkRect2D area={{0,0},{W,H}};
    VkPipelineViewportStateCreateInfo vp={.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount=1,.pViewports=&viewport,.scissorCount=1};
    VkPipelineRasterizationStateCreateInfo rs={.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode=VK_POLYGON_MODE_FILL,.lineWidth=1};
    VkPipelineMultisampleStateCreateInfo ms={.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState mask={.colorWriteMask=15};
    VkPipelineColorBlendStateCreateInfo cb={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .logicOpEnable=VK_TRUE,.logicOp=VK_LOGIC_OP_XOR,.attachmentCount=1,.pAttachments=&mask};
    VkDynamicState states[]={VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic={.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount=1,.pDynamicStates=states};
    VkPipelineRenderingCreateInfo rendering={.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount=1,.pColorAttachmentFormats=&imageInfo.format};
    VkGraphicsPipelineCreateInfo info={.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.pNext=&rendering,
        .layout=layout,.stageCount=2,.pStages=stages,.pVertexInputState=&vi,.pInputAssemblyState=&ia,.pViewportState=&vp,
        .pRasterizationState=&rs,.pMultisampleState=&ms,.pColorBlendState=&cb,.pDynamicState=&dynamic};
    VkPipeline pipeline;
    if (vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,NULL,&pipeline)) ExitProcess(57);

    VkCommandPoolCreateInfo poolInfo={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandPool pool;
    if (vkCreateCommandPool(device,&poolInfo,NULL,&pool)) ExitProcess(58);
    VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer cmd;
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkAllocateCommandBuffers(device,&alloc,&cmd) || vkBeginCommandBuffer(cmd,&begin)) ExitProcess(59);
    VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.image=image,
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,.subresourceRange=viewInfo.subresourceRange};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0,0,NULL,0,NULL,1,&barrier);
    VkRenderingAttachmentInfo target={.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,.imageView=view,
        .imageLayout=barrier.newLayout,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,.storeOp=VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue.color.float32={0,1,1,1}};
    VkRenderingInfo pass={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO,.renderArea=area,.layerCount=1,
        .colorAttachmentCount=1,.pColorAttachments=&target};
    vkCmdBeginRendering(cmd,&pass);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    VkDeviceSize offset=0;
    vkCmdBindVertexBuffers(cmd,0,1,&buffer,&offset);
    vkCmdSetScissor(cmd,0,1,&area);
    vkCmdDraw(cmd,3,1,0,0);
    VkRect2D rect={{0,0},{W/2,H}};
    vkCmdSetScissor(cmd,0,1,&rect);
    vkCmdDraw(cmd,3,2,0,0);
    rect.offset.x=W/2;
    vkCmdSetScissor(cmd,0,1,&rect);
    vkCmdDraw(cmd,3,1,0,0);
    vkCmdEndRendering(cmd);
    barrier.oldLayout=barrier.newLayout;
    barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcAccessMask=barrier.dstAccessMask;
    barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0,0,NULL,0,NULL,1,&barrier);
    VkBufferImageCopy region={.bufferOffset=READ,.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
        .imageExtent=imageInfo.extent};
    vkCmdCopyImageToBuffer(cmd,image,barrier.newLayout,buffer,1,&region);
    VkQueue queue;
    vkGetDeviceQueue(device,0,0,&queue);
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    if (vkEndCommandBuffer(cmd) || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE) || vkQueueWaitIdle(queue))
        ExitProcess(60);
    for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x++) {
        uint32_t want=x<W/2?0x0000ffff:0xffffff00; /* magenta XOR cyan, then cyan */
        if (mapped[READ/4+y*W+x]!=want) ExitProcess(x<W/2?61:62);
    }
    vkDestroyCommandPool(device,pool,NULL);
    vkDestroyPipeline(device,pipeline,NULL);
    for (unsigned i=0;i<2;i++) vkDestroyShaderModule(device,stages[i].module,NULL);
    vkDestroyPipelineLayout(device,layout,NULL);
    vkUnmapMemory(device,host);
    vkDestroyBuffer(device,buffer,NULL);
    vkDestroyImageView(device,view,NULL);
    vkDestroyImage(device,image,NULL);
    vkFreeMemory(device,host,NULL);
    vkFreeMemory(device,pixels,NULL);
}
