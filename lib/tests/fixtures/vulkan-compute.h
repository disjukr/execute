/* SPDX-License-Identifier: MIT
 * Exercise translation, four descriptor sets, dynamic push data, workgroup
 * atomics and GPU-to-guest synchronization through the same Vulkan DLL. */
static void check_compute(HMODULE library,VkDevice device,VkPhysicalDevice adapter)
{
    PROC(vkGetPhysicalDeviceMemoryProperties);
    PROC(vkCreateBuffer);
    PROC(vkGetBufferMemoryRequirements);
    PROC(vkAllocateMemory);
    PROC(vkBindBufferMemory);
    PROC(vkGetBufferDeviceAddress);
    PROC(vkMapMemory);
    PROC(vkUnmapMemory);
    PROC(vkCreateDescriptorSetLayout);
    PROC(vkCreatePipelineLayout);
    PROC(vkCreateDescriptorPool);
    PROC(vkAllocateDescriptorSets);
    PROC(vkUpdateDescriptorSets);
    PROC(vkCreateShaderModule);
    PROC(vkCreateComputePipelines);
    PROC(vkCreateCommandPool);
    PROC(vkAllocateCommandBuffers);
    PROC(vkBeginCommandBuffer);
    PROC(vkCmdBindPipeline);
    PROC(vkCmdBindDescriptorSets);
    PROC(vkCmdPushConstants);
    PROC(vkCmdDispatch);
    PROC(vkCmdFillBuffer);
    PROC(vkCmdUpdateBuffer);
    PROC(vkCmdExecuteCommands);
    PROC(vkResetCommandBuffer);
    PROC(vkCreateFence);
    PROC(vkWaitForFences);
    PROC(vkDestroyFence);
    PROC(vkEndCommandBuffer);
    PROC(vkGetDeviceQueue);
    PROC(vkQueueSubmit);
    PROC(vkQueueWaitIdle);
    PROC(vkDestroyCommandPool);
    PROC(vkDestroyPipeline);
    PROC(vkDestroyShaderModule);
    PROC(vkDestroyDescriptorPool);
    PROC(vkDestroyPipelineLayout);
    PROC(vkDestroyDescriptorSetLayout);
    PROC(vkDestroyBuffer);
    PROC(vkFreeMemory);

    VkBufferCreateInfo info={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size=8*sizeof(uint32_t),.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT|
            VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkBuffer buffer;
    if (vkCreateBuffer(device,&info,NULL,&buffer)) ExitProcess(30);
    VkPhysicalDeviceMemoryProperties props;
    VkMemoryRequirements req;
    vkGetPhysicalDeviceMemoryProperties(adapter,&props);
    vkGetBufferMemoryRequirements(device,buffer,&req);
    VkMemoryAllocateFlagsInfo addressFlags={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.pNext=&addressFlags,.allocationSize=req.size};
    unsigned flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    while (alloc.memoryTypeIndex<props.memoryTypeCount &&
          (!(req.memoryTypeBits&(1u<<alloc.memoryTypeIndex)) ||
           (props.memoryTypes[alloc.memoryTypeIndex].propertyFlags&flags)!=flags)) ++alloc.memoryTypeIndex;
    VkDeviceMemory memory;
    uint32_t *mapped;
    if (alloc.memoryTypeIndex==props.memoryTypeCount || vkAllocateMemory(device,&alloc,NULL,&memory) ||
        vkBindBufferMemory(device,buffer,memory,0) || vkMapMemory(device,memory,0,req.size,0,(void **)&mapped))
        ExitProcess(31);

    VkDescriptorSetLayoutBinding binding={0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo set={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkDescriptorSetLayout layouts[4];
    if (vkCreateDescriptorSetLayout(device,&set,NULL,&layouts[0])) ExitProcess(32);
    layouts[1]=layouts[2]=layouts[0];
    set.bindingCount=1;
    set.pBindings=&binding;
    if (vkCreateDescriptorSetLayout(device,&set,NULL,&layouts[3])) ExitProcess(33);
    VkPushConstantRange range={VK_SHADER_STAGE_COMPUTE_BIT,16,4};
    VkPipelineLayoutCreateInfo plan={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount=4,.pSetLayouts=layouts,.pushConstantRangeCount=1,.pPushConstantRanges=&range};
    VkPipelineLayout layout;
    if (vkCreatePipelineLayout(device,&plan,NULL,&layout)) ExitProcess(34);
    VkDescriptorPoolSize poolSize={VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
    VkDescriptorPoolCreateInfo poolInfo={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets=1,.poolSizeCount=1,.pPoolSizes=&poolSize};
    VkDescriptorPool pool;
    if (vkCreateDescriptorPool(device,&poolInfo,NULL,&pool)) ExitProcess(35);
    VkDescriptorSetAllocateInfo allocateSet={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool=pool,.descriptorSetCount=1,.pSetLayouts=&layouts[3]};
    VkDescriptorSet descriptor;
    if (vkAllocateDescriptorSets(device,&allocateSet,&descriptor)) ExitProcess(36);
    VkDescriptorBufferInfo storage={buffer,0,info.size};
    VkWriteDescriptorSet write={.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=descriptor,
        .descriptorCount=1,.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,.pBufferInfo=&storage};
    vkUpdateDescriptorSets(device,1,&write,0,NULL);

    static const uint32_t code[]={
#include "spirv-sum.inc"
    };
    VkShaderModuleCreateInfo shader={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .pCode=code,.codeSize=sizeof(code)};
    VkComputePipelineCreateInfo pipelineInfo={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .layout=layout,.stage={.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage=VK_SHADER_STAGE_COMPUTE_BIT,.pName="main"}};
    VkPipeline pipeline;
    if (vkCreateShaderModule(device,&shader,NULL,&pipelineInfo.stage.module) ||
        vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pipelineInfo,NULL,&pipeline)) ExitProcess(37);

    VkCommandPoolCreateInfo cmdInfo={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
    VkCommandPool commands;
    VkQueue queue;
    vkGetDeviceQueue(device,0,0,&queue);
    if (vkCreateCommandPool(device,&cmdInfo,NULL,&commands)) ExitProcess(38);
    for (uint32_t value=3;value<6;value+=2) {
        VkCommandBufferAllocateInfo allocate={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool=commands,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
        VkCommandBuffer command;
        VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        if (vkAllocateCommandBuffers(device,&allocate,&command) || vkBeginCommandBuffer(command,&begin))
            ExitProcess(39);
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
        vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,3,1,&descriptor,0,NULL);
        vkCmdPushConstants(command,layout,VK_SHADER_STAGE_COMPUTE_BIT,16,4,&value);
        vkCmdDispatch(command,1,1,1);
        VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&command};
        if (vkEndCommandBuffer(command) || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE) ||
            vkQueueWaitIdle(queue)) ExitProcess(40);
        for (int i=0;i<8;i++) if (mapped[i]!=28+8*value) ExitProcess(41);
    }
    vkDestroyPipeline(device,pipeline,NULL);
    vkDestroyShaderModule(device,pipelineInfo.stage.module,NULL);
    vkDestroyDescriptorPool(device,pool,NULL);
    vkDestroyPipelineLayout(device,layout,NULL);
    vkDestroyDescriptorSetLayout(device,layouts[3],NULL);
    vkDestroyDescriptorSetLayout(device,layouts[0],NULL);

    /* One wait must update both mapped buffers without overwriting the
     * gaps between disjoint writes. Neither buffer is addressable yet. */
    VkBuffer second;
    VkDeviceMemory secondMemory;
    uint32_t *other;
    if (vkCreateBuffer(device,&info,NULL,&second) || vkAllocateMemory(device,&alloc,NULL,&secondMemory) ||
        vkBindBufferMemory(device,second,secondMemory,0) ||
        vkMapMemory(device,secondMemory,0,req.size,0,(void **)&other)) ExitProcess(50);
    for (unsigned i=0;i<8;i++) {
        mapped[i]=i+10;
        other[i]=i+20;
    }
    {
        VkCommandBufferAllocateInfo allocate={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool=commands,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
        VkCommandBuffer command;
        VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        if (vkAllocateCommandBuffers(device,&allocate,&command) || vkBeginCommandBuffer(command,&begin))
            ExitProcess(51);
        vkCmdFillBuffer(command,buffer,4,8,101);
        vkCmdFillBuffer(command,second,8,12,202);
        vkCmdFillBuffer(command,buffer,24,4,303);
        VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&command};
        if (vkEndCommandBuffer(command) || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE) ||
            vkQueueWaitIdle(queue)) ExitProcess(52);
        for (unsigned i=0;i<8;i++) {
            if (mapped[i]!=(i==1||i==2 ? 101 : i==6 ? 303 : i+10)) ExitProcess(53);
            if (other[i]!=(i>=2&&i<=4 ? 202 : i+20)) ExitProcess(54);
        }
    }
    // Updates snapshot the caller's bytes. A reset discards the old bytes,
    // and a secondary buffer contributes its bytes at the point of execution.
    {
        VkCommandBuffer primary[2],secondary;
        VkCommandBufferAllocateInfo allocate={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool=commands,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=2};
        VkCommandBufferInheritanceInfo inherit={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
        VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        uint32_t values[]={0xfe010000,0x0800ff00,0x00332211,0x10000907};
        if (vkAllocateCommandBuffers(device,&allocate,primary) || vkBeginCommandBuffer(primary[0],&begin))
            ExitProcess(55);
        vkCmdUpdateBuffer(primary[0],buffer,0,8,values+2);
        if (vkEndCommandBuffer(primary[0]) || vkResetCommandBuffer(primary[0],0)) ExitProcess(56);
        allocate.level=VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        allocate.commandBufferCount=1;
        begin.pInheritanceInfo=&inherit;
        if (vkAllocateCommandBuffers(device,&allocate,&secondary) || vkBeginCommandBuffer(secondary,&begin))
            ExitProcess(57);
        vkCmdUpdateBuffer(secondary,second,20,8,values+1);
        begin.pInheritanceInfo=NULL;
        if (vkEndCommandBuffer(secondary) || vkBeginCommandBuffer(primary[0],&begin)) ExitProcess(58);
        vkCmdUpdateBuffer(primary[0],buffer,0,4,values);
        vkCmdExecuteCommands(primary[0],1,&secondary);
        if (vkEndCommandBuffer(primary[0]) || vkBeginCommandBuffer(primary[1],&begin)) ExitProcess(59);
        vkCmdUpdateBuffer(primary[1],buffer,28,4,values+3);
        for (unsigned i=0;i<4;i++) values[i]=0;
        VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=2,.pCommandBuffers=primary};
        VkFenceCreateInfo create={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence fence;
        if (vkEndCommandBuffer(primary[1]) || vkCreateFence(device,&create,NULL,&fence) ||
            vkQueueSubmit(queue,1,&submit,fence) || vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_MAX))
            ExitProcess(60);
        if (mapped[0]!=0xfe010000 || other[5]!=0x0800ff00 || other[6]!=0x00332211 ||
            mapped[7]!=0x10000907 || mapped[1]!=101 || other[4]!=202) ExitProcess(61);
        vkDestroyFence(device,fence,NULL);
    }
    vkUnmapMemory(device,secondMemory);
    vkDestroyBuffer(device,second,NULL);
    vkFreeMemory(device,secondMemory,NULL);

    VkBufferDeviceAddressInfo query={.sType=VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,.buffer=buffer};
    VkDeviceAddress base=vkGetBufferDeviceAddress(device,&query), addresses[]={base,base+16};
    if (!base || base!=vkGetBufferDeviceAddress(device,&query)) ExitProcess(43);
    for (uint32_t i=0;i<8;i++) mapped[i]=100+5*i;
    static const uint32_t addressCode[]={
#include "spirv-address.inc"
    };
    shader.pCode=addressCode;
    shader.codeSize=sizeof(addressCode);
    plan.setLayoutCount=0;
    range.offset=0;
    range.size=sizeof(addresses);
    if (vkCreatePipelineLayout(device,&plan,NULL,&pipelineInfo.layout) ||
        vkCreateShaderModule(device,&shader,NULL,&pipelineInfo.stage.module) ||
        vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pipelineInfo,NULL,&pipeline)) ExitProcess(44);
    VkCommandBufferAllocateInfo allocate={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=commands,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer command;
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkAllocateCommandBuffers(device,&allocate,&command) || vkBeginCommandBuffer(command,&begin))
        ExitProcess(45);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
    vkCmdPushConstants(command,pipelineInfo.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(addresses),addresses);
    vkCmdDispatch(command,1,1,1);
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&command};
    if (vkEndCommandBuffer(command) || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE) ||
        vkQueueWaitIdle(queue)) ExitProcess(46);
    for (uint32_t i=0;i<4;i++) if (mapped[i]!=100+i*5 || mapped[i+4]!=100+i*6) ExitProcess(47);
    vkDestroyCommandPool(device,commands,NULL);
    vkDestroyPipeline(device,pipeline,NULL);
    vkDestroyShaderModule(device,pipelineInfo.stage.module,NULL);
    vkDestroyPipelineLayout(device,pipelineInfo.layout,NULL);
    vkUnmapMemory(device,memory);
    vkDestroyBuffer(device,buffer,NULL);
    vkFreeMemory(device,memory,NULL);
}
