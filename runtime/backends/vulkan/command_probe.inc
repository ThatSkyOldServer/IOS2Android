#if I2A_DEVELOPMENT
/* Each opt-in probe uses a separate sentinel slot, independent of query readback. */
struct MetalBatchProbe { VkFence fence; struct MetalBuffer sentinel; unsigned remaining; };
static void metal_batch_probe_destroy(struct MetalBatchProbe *probe) {
    if (probe->fence) VKD(vkDestroyFence)(vulkan.device,probe->fence,NULL);
    metal_buffer_dispose(&probe->sentinel);free(probe);
}
static struct MetalBatchProbe *metal_batch_probe_create(unsigned count) {
    static unsigned cursor;
    if (!metal_diagnostic_enabled || __atomic_fetch_add(&cursor,1,__ATOMIC_RELAXED)%120) return NULL;
    struct MetalBatchProbe *probe=calloc(1,sizeof(*probe));
    if (!probe) return NULL;
    VkFenceCreateInfo fence={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (metal_buffer_allocate(&probe->sentinel,count*sizeof(uint32_t),VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,0)!=VK_SUCCESS ||
        VKD(vkCreateFence)(vulkan.device,&fence,NULL,&probe->fence)!=VK_SUCCESS) {
        LOG_LIMITED(4,"[DIAG-a4f2] Batch completion probe unavailable");
        metal_batch_probe_destroy(probe);return NULL;
    }
    memset(probe->sentinel.mapped,0,count*sizeof(uint32_t));return probe;
}
static void metal_batch_probe_record(struct MetalCommand *command) {
    struct MetalBatchProbe *probe=command->completion_probe;
    if (!probe) return;
    VkDeviceSize offset=command->completion_probe_slot*sizeof(uint32_t);
    VkMemoryBarrier order={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT};
    VKD(vkCmdPipelineBarrier)(command->command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&order,0,NULL,0,NULL);
    VKD(vkCmdFillBuffer)(command->command,probe->sentinel.buffer,offset,sizeof(uint32_t),UINT32_C(0xa4f2beef));
    VkBufferMemoryBarrier host={.sType=VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask=VK_ACCESS_HOST_READ_BIT,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .buffer=probe->sentinel.buffer,.offset=offset,.size=sizeof(uint32_t)};
    VKD(vkCmdPipelineBarrier)(command->command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,1,&host,0,NULL);
}
static int metal_batch_probe_query(const struct MetalCommand *command) {
    if (!command->diagnostic_timestamps) return 100; /* intentionally not measured */
    VkQueryPool pool=command->gpu_timestamps ? command->pool_owner->gpu_timestamps : command->pool_owner->timestamps;
    uint64_t ticks[2];
    return VKD(vkGetQueryPoolResults)(vulkan.device,pool,0,2,sizeof(ticks),ticks,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT);
}
static VkResult metal_batch_probe_complete(struct MetalCommand *command,VkResult timeline) {
    struct MetalBatchProbe *probe=command->completion_probe;
    if (!probe) return timeline;
    const volatile uint32_t *sentinel=(const uint32_t *)probe->sentinel.mapped+command->completion_probe_slot;
    int gpu_before=timeline==VK_SUCCESS && *sentinel==UINT32_C(0xa4f2beef);
    VkResult fence_status=VKD(vkGetFenceStatus)(vulkan.device,probe->fence);
    int query_before=timeline==VK_SUCCESS ? metal_batch_probe_query(command) : 101;
    VkResult fence_wait=VKD(vkWaitForFences)(vulkan.device,1,&probe->fence,VK_TRUE,1000000000ULL);
    int gpu_after=fence_wait==VK_SUCCESS && *sentinel==UINT32_C(0xa4f2beef);
    int query_after=fence_wait==VK_SUCCESS ? metal_batch_probe_query(command) : 101;
    LOG("[DIAG-a4f2] Batch completion value=%llu slot=%u present=%u timeline=%d fenceAtTimeline=%d fenceWait=%d gpuBefore=%d gpuAfter=%d queryBefore=%d queryAfter=%d",
        (unsigned long long)command->completion_value,command->completion_probe_slot,(unsigned)(command->drawable!=NULL),timeline,
        fence_status,fence_wait,gpu_before,gpu_after,query_before,query_after);
    /* Keep the command pinned if a fence wait fails. */
    if (fence_wait==VK_SUCCESS || fence_wait==VK_ERROR_DEVICE_LOST) {
        command->completion_probe=NULL;
        if (__atomic_sub_fetch(&probe->remaining,1,__ATOMIC_ACQ_REL)==0) metal_batch_probe_destroy(probe);
    }
    return fence_wait;
}
#endif
