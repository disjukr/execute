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
    PROC(vkCreateDescriptorSetLayout);
    PROC(vkCreateDescriptorPool);
    PROC(vkAllocateDescriptorSets);
    PROC(vkUpdateDescriptorSets);
    PROC(vkDestroyDescriptorPool);
    PROC(vkDestroyDescriptorSetLayout);
    PROC(vkCreateGraphicsPipelines);
    PROC(vkCreateComputePipelines);
    PROC(vkCreateSampler);
    PROC(vkDestroySampler);
    PROC(vkCmdDispatch);
    PROC(vkCreateCommandPool);
    PROC(vkAllocateCommandBuffers);
    PROC(vkBeginCommandBuffer);
    PROC(vkCmdBeginRendering);
    PROC(vkCmdBindPipeline);
    PROC(vkCmdBindVertexBuffers);
    PROC(vkCmdBindIndexBuffer);
    PROC(vkCmdBindDescriptorSets);
    PROC(vkCmdSetViewport);
    PROC(vkCmdSetScissor);
    PROC(vkCmdDraw);
    PROC(vkCmdDrawIndexedIndirect);
    PROC(vkCmdDrawIndirect);
    PROC(vkCmdUpdateBuffer);
    PROC(vkCmdEndRendering);
    PROC(vkCmdPipelineBarrier);
    PROC(vkCmdCopyImageToBuffer);
    PROC(vkCmdClearColorImage);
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
        .usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT};
    VkImage image;
    VkMemoryRequirements req;
    if (vkCreateImage(device,&imageInfo,NULL,&image)) ExitProcess(52);
    vkGetImageMemoryRequirements(device,image,&req);
    VkDeviceMemory pixels=allocation(library,device,adapter,req,0);
    VkImageViewCreateInfo viewInfo={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=imageInfo.format,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VkImageView view;
    if (vkBindImageMemory(device,image,pixels,0) || vkCreateImageView(device,&viewInfo,NULL,&view)) ExitProcess(53);

    VkImageCreateInfo volumeInfo=imageInfo;
    volumeInfo.imageType=VK_IMAGE_TYPE_3D;
    volumeInfo.format=VK_FORMAT_R32_UINT;
    volumeInfo.extent=(VkExtent3D){3,2,2};
    volumeInfo.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage volume;
    if (vkCreateImage(device,&volumeInfo,NULL,&volume)) ExitProcess(76);
    vkGetImageMemoryRequirements(device,volume,&req);
    VkDeviceMemory voxels=allocation(library,device,adapter,req,0);
    VkImageViewCreateInfo volumeView=viewInfo;
    volumeView.image=volume;
    volumeView.viewType=VK_IMAGE_VIEW_TYPE_3D;
    volumeView.format=volumeInfo.format;
    VkDescriptorImageInfo storage={.imageLayout=VK_IMAGE_LAYOUT_GENERAL};
    if (vkBindImageMemory(device,volume,voxels,0) || vkCreateImageView(device,&volumeView,NULL,&storage.imageView))
        ExitProcess(77);

    VkBufferCreateInfo bufferInfo={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=READ+W*H*4+12*4,
        .usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT};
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
    /* firstIndex=1 skips the unused 16-bit prefix. */
    mapped[16]=0x0000ffff;
    mapped[17]=0x00020001;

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

    /* The second pipeline must run vertex atomics once per vertex, even
     * though the geometry stage and two viewports amplify its output. */
    VkBuffer counter;
    bufferInfo.size=48;
    bufferInfo.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (vkCreateBuffer(device,&bufferInfo,NULL,&counter)) ExitProcess(63);
    vkGetBufferMemoryRequirements(device,counter,&req);
    VkDeviceMemory counts=allocation(library,device,adapter,req,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    uint32_t *total;
    if (vkBindBufferMemory(device,counter,counts,0) || vkMapMemory(device,counts,0,req.size,0,(void **)&total))
        ExitProcess(64);
    *total=7;
    total[1]=0;
    VkDescriptorSetLayoutBinding slots[]={
        {0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_COMPUTE_BIT|VK_SHADER_STAGE_FRAGMENT_BIT},
        {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},
        {2,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayoutCreateInfo descriptorInfo={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount=3,.pBindings=slots};
    VkDescriptorSetLayout setLayout;
    VkDescriptorPoolSize poolSizes[]={{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1},
                                      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1},
                                      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1}};
    VkDescriptorPoolCreateInfo descPool={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets=1,.poolSizeCount=3,.pPoolSizes=poolSizes};
    VkDescriptorPool descriptors;
    if (vkCreateDescriptorSetLayout(device,&descriptorInfo,NULL,&setLayout) ||
        vkCreateDescriptorPool(device,&descPool,NULL,&descriptors)) ExitProcess(65);
    VkDescriptorSetAllocateInfo allocationInfo={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool=descriptors,.descriptorSetCount=1,.pSetLayouts=&setLayout};
    VkDescriptorSet set;
    if (vkAllocateDescriptorSets(device,&allocationInfo,&set)) ExitProcess(66);
    VkSamplerCreateInfo samplerInfo={.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter=VK_FILTER_LINEAR,.minFilter=VK_FILTER_LINEAR,
        .addressModeU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,.addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .borderColor=VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE};
    VkDescriptorImageInfo sampled={.imageView=view,.imageLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    if (vkCreateSampler(device,&samplerInfo,NULL,&sampled.sampler)) ExitProcess(72);
    VkDescriptorBufferInfo countData={counter,0,48};
    VkWriteDescriptorSet updates[]={
        {.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.descriptorCount=1,
         .descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,.pBufferInfo=&countData},
        {.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.dstBinding=1,.descriptorCount=1,
         .descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,.pImageInfo=&sampled},
        {.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.dstBinding=2,.descriptorCount=1,
         .descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,.pImageInfo=&storage}};
    vkUpdateDescriptorSets(device,3,updates,0,NULL);
    /* Use six sets so the sampled image in set 5 and storage buffer in
     * set 0 must survive a layout wider than WebGPU's four groups. */
    VkDescriptorSetLayout setLayouts[]={setLayout,setLayout,setLayout,setLayout,setLayout,setLayout};
    plan.setLayoutCount=ARRAYSIZE(setLayouts);
    plan.pSetLayouts=setLayouts;
    if (vkCreatePipelineLayout(device,&plan,NULL,&info.layout)) ExitProcess(67);
    VkComputePipelineCreateInfo sampleInfo={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .layout=info.layout,.stage={.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage=VK_SHADER_STAGE_COMPUTE_BIT,.pName="main",.module=shader_module(library,device,sampleEdge,sizeof(sampleEdge))}};
    VkPipeline sample;
    if (vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&sampleInfo,NULL,&sample)) ExitProcess(73);
    VkComputePipelineCreateInfo volumePipeline=sampleInfo;
    volumePipeline.stage.module=shader_module(library,device,atomicVolume,sizeof(atomicVolume));
    VkPipeline modify;
    if (vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&volumePipeline,NULL,&modify)) ExitProcess(78);

    VkPipelineShaderStageCreateInfo countStages[]={stages[0],stages[1]};
    countStages[1].module=shader_module(library,device,countingFragment,sizeof(countingFragment));
    VkPipelineRenderingCreateInfo noAttachments={.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkPipelineColorBlendStateCreateInfo noBlend={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    info.pStages=countStages;
    info.pNext=&noAttachments;
    info.pColorBlendState=&noBlend;
    VkPipeline coverage;
    if (vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,NULL,&coverage)) ExitProcess(79);
    info.pNext=&rendering;
    info.pColorBlendState=&cb;
    VkPipelineShaderStageCreateInfo expanded[]={
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_GEOMETRY_BIT,.pName="main",
         .module=shader_module(library,device,splitGeometry,sizeof(splitGeometry))},
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.pName="main",
         .module=shader_module(library,device,flatFragment,sizeof(flatFragment))},
        {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.pName="main",
         .module=shader_module(library,device,countingVertex,sizeof(countingVertex))},
    };
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT last={
        .sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT,
        .provokingVertexMode=VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT};
    rs.pNext=&last;
    VkDynamicState varying[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    dynamic.dynamicStateCount=2;
    dynamic.pDynamicStates=varying;
    vp.viewportCount=vp.scissorCount=2;
    vp.pViewports=NULL;
    info.stageCount=3;
    info.pStages=expanded;
    cb.logicOpEnable=VK_FALSE;
    VkPipeline geometry;
    if (vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,NULL,&geometry)) ExitProcess(68);

    VkCommandPoolCreateInfo poolInfo={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandPool pool;
    if (vkCreateCommandPool(device,&poolInfo,NULL,&pool)) ExitProcess(58);
    VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer cmd;
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkAllocateCommandBuffers(device,&alloc,&cmd) || vkBeginCommandBuffer(cmd,&begin)) ExitProcess(59);
    /* The draw records do not exist until the transfer commands execute.
     * Include a zero-instance record and padding between indexed draws. */
    static const uint32_t draws[]={3,1,0,0, 3,0,1,0,0,0xffffffff, 3,1,1,0,0};
    vkCmdUpdateBuffer(cmd,buffer,96,sizeof(draws),draws);
    VkMemoryBarrier args={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,0,1,&args,0,NULL,0,NULL);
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
    vkCmdDrawIndirect(cmd,buffer,96,1,0);
    VkRect2D rect={{0,0},{W/2,H}};
    vkCmdSetScissor(cmd,0,1,&rect);
    vkCmdDraw(cmd,3,2,0,0);
    rect.offset.x=W/2;
    vkCmdSetScissor(cmd,0,1,&rect);
    vkCmdDraw(cmd,3,1,0,0);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,geometry);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,info.layout,0,1,&set,0,NULL);
    VkViewport views[]={{0,0,W/2,H,0,1},{W/2,H,W/2,-H,0,1}};
    VkRect2D clips[]={{{0,H/2},{W/2,H/2}},{{W/2,H/2},{W/2,H/2}}};
    vkCmdSetViewport(cmd,0,1,&views[0]);
    vkCmdSetViewport(cmd,1,1,&views[1]);
    vkCmdSetScissor(cmd,0,2,clips);
    vkCmdBindIndexBuffer(cmd,buffer,64,VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexedIndirect(cmd,buffer,112,2,24);
    vkCmdEndRendering(cmd);
    VkRenderingInfo emptyPass={.sType=VK_STRUCTURE_TYPE_RENDERING_INFO,.renderArea=area,.layerCount=1};
    vkCmdBeginRendering(cmd,&emptyPass);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,coverage);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,info.layout,0,1,&set,0,NULL);
    VkRect2D scissor={{2,1},{W-3,H-1}};
    vkCmdSetScissor(cmd,0,1,&scissor);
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
    barrier.oldLayout=barrier.newLayout;
    barrier.newLayout=sampled.imageLayout;
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0,0,NULL,0,NULL,1,&barrier);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,sample);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,info.layout,0,1,&set,0,NULL);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,info.layout,5,1,&set,0,NULL);
    vkCmdDispatch(cmd,1,1,1);
    /* The third dimension and the unaligned row width must survive both
     * the atomic writes and a tightly packed copy back to host memory. */
    barrier.image=volume;
    barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcAccessMask=0;
    barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0,0,NULL,0,NULL,1,&barrier);
    VkClearColorValue initial={.uint32={7}};
    vkCmdClearColorImage(cmd,volume,barrier.newLayout,&initial,1,&barrier.subresourceRange);
    barrier.oldLayout=barrier.newLayout;
    barrier.newLayout=storage.imageLayout;
    barrier.srcAccessMask=barrier.dstAccessMask;
    barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0,0,NULL,0,NULL,1,&barrier);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,modify);
    vkCmdDispatch(cmd,1,1,1);
    barrier.oldLayout=barrier.newLayout;
    barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0,0,NULL,0,NULL,1,&barrier);
    region.bufferOffset=READ+W*H*4;
    region.imageExtent=volumeInfo.extent;
    vkCmdCopyImageToBuffer(cmd,volume,barrier.newLayout,buffer,1,&region);
    VkQueue queue;
    vkGetDeviceQueue(device,0,0,&queue);
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    if (vkEndCommandBuffer(cmd) || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE) || vkQueueWaitIdle(queue))
        ExitProcess(60);
    if (*total!=10) ExitProcess(69);
    if (total[1]!=(W-3)*(H-1)) ExitProcess(80);
    for (unsigned i=0;i<12;i++) if (mapped[READ/4+W*H+i]!=(i==10?15:7)) ExitProcess(81);
    /* Half green and half opaque white at u=0, all white at u=-0.25. */
    for (unsigned i=0;i<4;i++) {
        if (total[4+i]!=(i&1?0x3f800000:0x3f000000)) ExitProcess(74);
        if (total[8+i]!=0x3f800000) ExitProcess(75);
    }
    for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x++) {
        uint32_t want=x<W/2?0x0000ffff:0xffffff00; /* magenta XOR cyan, then cyan */
        if (y>=H/2) {
            want=x<W/2?0xff00ff00:0xffff0000; /* last vertex of each strip */
            if (mapped[READ/4+y*W+x]!=want) ExitProcess(x<W/2?70:71);
        }
        if (mapped[READ/4+y*W+x]!=want) ExitProcess(x<W/2?61:62);
    }
    vkDestroyCommandPool(device,pool,NULL);
    vkDestroyPipeline(device,pipeline,NULL);
    vkDestroyPipeline(device,geometry,NULL);
    vkDestroyPipeline(device,sample,NULL);
    vkDestroyPipeline(device,modify,NULL);
    vkDestroyPipeline(device,coverage,NULL);
    vkDestroyShaderModule(device,volumePipeline.stage.module,NULL);
    vkDestroyShaderModule(device,countStages[1].module,NULL);
    vkDestroyShaderModule(device,sampleInfo.stage.module,NULL);
    vkDestroySampler(device,sampled.sampler,NULL);
    for (unsigned i=0;i<3;i++) vkDestroyShaderModule(device,expanded[i].module,NULL);
    vkDestroyDescriptorPool(device,descriptors,NULL);
    vkDestroyPipelineLayout(device,info.layout,NULL);
    vkDestroyDescriptorSetLayout(device,setLayout,NULL);
    vkUnmapMemory(device,counts);
    vkDestroyBuffer(device,counter,NULL);
    vkFreeMemory(device,counts,NULL);
    for (unsigned i=0;i<2;i++) vkDestroyShaderModule(device,stages[i].module,NULL);
    vkDestroyPipelineLayout(device,layout,NULL);
    vkUnmapMemory(device,host);
    vkDestroyBuffer(device,buffer,NULL);
    vkDestroyImageView(device,view,NULL);
    vkDestroyImage(device,image,NULL);
    vkDestroyImageView(device,storage.imageView,NULL);
    vkDestroyImage(device,volume,NULL);
    vkFreeMemory(device,voxels,NULL);
    vkFreeMemory(device,host,NULL);
    vkFreeMemory(device,pixels,NULL);
}
