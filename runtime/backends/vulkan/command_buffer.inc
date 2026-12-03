/* Publish texture layouts only when their command is submitted. */
#define VKD(name) ({ static PFN_##name cached; PFN_##name fn=__atomic_load_n(&cached,__ATOMIC_ACQUIRE); if (!fn) { fn=(PFN_##name)vulkan.get_device_proc(vulkan.device,#name); __atomic_store_n(&cached,fn,__ATOMIC_RELEASE); } fn; })
struct MetalCommandTexture { struct MetalTexture *texture; VkImageLayout initial,layout,saved_layout; VkAccessFlags initial_access; VkPipelineStageFlags initial_stages,read_stages,saved_read_stages; unsigned layout_used,layout_changed; struct MetalCommandTexture *next,*hash_next,*batch_locked_next; };
static VkPipelineStageFlags metal_image_stages(VkImageLayout layout) {
    switch(layout) {
        case VK_IMAGE_LAYOUT_UNDEFINED:return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        /* Depth/stencil resolve accesses also execute in color output. */
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:return VK_PIPELINE_STAGE_TRANSFER_BIT;
        default:return VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    }
}
static VkAccessFlags metal_image_access(VkImageLayout layout) {
    switch(layout) {
        case VK_IMAGE_LAYOUT_UNDEFINED:return 0;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:return VK_ACCESS_SHADER_READ_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:return VK_ACCESS_TRANSFER_READ_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:return VK_ACCESS_TRANSFER_WRITE_BIT;
        default:return VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    }
}
struct MetalCommandHandler { Word block; struct MetalCommandHandler *next; };
struct MetalBlitEncoder { struct MetalResource object; struct MetalCommand *command; unsigned ended,debug_depth; struct MetalLifetime lifetime; };
static _Thread_local struct MetalCommand *metal_completing_command;
static void metal_render_cleanup(struct MetalCommand *);
static void metal_render_release_encoders(struct MetalCommand *);
static void metal_compute_cleanup(struct MetalCommand *);
static void metal_compute_release_encoders(struct MetalCommand *);
static void metal_snapshot_cleanup(struct MetalCommand *);
static VkSemaphore metal_drawable_signal(struct MetalCommand *);
static VkResult metal_drawable_present(struct MetalCommand *);
static void metal_command_record_presentation(struct MetalCommand *);
static void metal_first_frame_complete(struct MetalCommand *);
static void metal_drawable_complete(struct MetalCommand *);
static void metal_command_destroy(Word value) {
    struct MetalCommand *command=(void *)value;
    struct MetalQueue *queue=(void *)command->object.content[0];
    pthread_mutex_lock(&queue->mutex);
    unsigned reserved=command->queued;
    metal_queue_unlink_locked(queue,command);
    pthread_mutex_unlock(&queue->mutex);
    if(command->pool_owner) {
        struct MetalCommandPool *pool=command->pool_owner;
        pthread_mutex_lock(&pool->mutex);VkResult result=VKD(vkResetCommandPool)(vulkan.device,pool->native,0);pthread_mutex_unlock(&pool->mutex);
        metal_render_cleanup(command);metal_compute_cleanup(command);
        while(command->textures){struct MetalCommandTexture *next=command->textures->next;free(command->textures);command->textures=next;}
        metal_command_release_resources(command);metal_snapshot_cleanup(command);command->pool_owner=NULL;
        if(result==VK_SUCCESS)metal_pool_return(queue,pool);
        else metal_pool_destroy(queue,pool);
    }
    metal_render_release_encoders(command);metal_compute_release_encoders(command);
    struct MetalCommandHandler *handlers[]={command->scheduled,command->completed};
    for(unsigned i=0;i<COUNT(handlers);++i)while(handlers[i]) {
        struct MetalCommandHandler *next=handlers[i]->next;_Block_release((void *)handlers[i]->block);free(handlers[i]);handlers[i]=next;
    }
    metal_drawable_complete(command);
    if (reserved) metal_queue_drain(queue);
    metal_object_release((Word)queue);
    pthread_cond_destroy(&command->condition);pthread_mutex_destroy(&command->mutex);
    metal_memory_sub(4,sizeof(*command));free(command);
}

static struct MetalCommandTexture *metal_command_texture(struct MetalCommand *command,struct MetalTexture *texture) {
    size_t bucket=metal_command_resource_hash((Word)texture,COUNT(command->texture_buckets));
    for(struct MetalCommandTexture *use=command->texture_buckets[bucket];use;use=use->hash_next)
        if(use->texture==texture)return use;
    /* Keep journals in address order for submission locks. */
    struct MetalCommandTexture **slot=&command->textures;
    while (*slot && (Word)(*slot)->texture<(Word)texture) slot=&(*slot)->next;
    struct MetalCommandTexture *use=calloc(1,sizeof(*use));
    if (!use) stop("Allocation failed","Metal texture layout journal");
    use->texture=texture;
    metal_command_use(command,(Word)texture);
     
    use->initial=use->layout=VK_IMAGE_LAYOUT_GENERAL;
    use->initial_access=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    use->next=*slot; *slot=use;
    use->hash_next=command->texture_buckets[bucket];command->texture_buckets[bucket]=use;
    return use;
}
static void metal_command_add_handler(struct MetalCommand *command,const char *selector,Word block) {
    if (!block) stop("Nil Metal command handler",selector);
    struct MetalCommandHandler *handler=calloc(1,sizeof(*handler));
    if (!handler) stop("Allocation failed",selector);
    handler->block=(Word)_Block_copy((void *)block);
    pthread_mutex_lock(&command->mutex);
    if (command->object.content[1]>=2) { pthread_mutex_unlock(&command->mutex); _Block_release((void *)handler->block); free(handler); stop("Command handler added after commit",selector); }
    struct MetalCommandHandler **tail=!strcmp(selector,"addScheduledHandler:") ? &command->scheduled : &command->completed;
    while (*tail) tail=&(*tail)->next;
    *tail=handler; pthread_mutex_unlock(&command->mutex);
}
static int metal_command_handlers(struct MetalCommand *command,struct MetalCommandHandler *handlers) {
    int failed=0;
    while (handlers) {
        struct MetalCommandHandler *next=handlers->next;
        may_unwind=1; snprintf(stage,sizeof(stage),"Original Metal command completion handler");
        Word parent_pool=active_pool; pool_push();
        int error=setjmp(boundary);
        if (!error) ((void (*)(Word,Word))read_word(handlers->block+16))(handlers->block,(Word)command);
        else { LOG("Metal command callback stopped: %s",status); failed=1; }
        while (active_pool!=parent_pool) pool_pop(active_pool);
        may_unwind=0;
        _Block_release((void *)handlers->block); free(handlers); handlers=next;
    }
    return failed;
}
#include "command_probe.inc"
static void metal_command_complete(void *context) {
    struct MetalCommand *command=context;
    struct MetalQueue *queue=(void *)command->object.content[0];
    metal_completing_command=command;
    unsigned failed=0,retire_safe=1;
    if (metal_command_status(&command->object)==3) {
        failed|=metal_command_handlers(command,command->scheduled); command->scheduled=NULL;
        VkResult result;
        if (command->completion_value) {
            VkSemaphoreWaitInfo wait={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                .semaphoreCount=1,.pSemaphores=&vulkan.completion_timeline,.pValues=&command->completion_value};
            result=STARTUP_STALL_CALL("GPU timeline completion",command,vulkan.wait_semaphores(vulkan.device,&wait,UINT64_MAX));
#if I2A_DEVELOPMENT
            if (command->completion_probe) result=metal_batch_probe_complete(command,result);
#endif
        } else result=STARTUP_STALL_CALL("GPU fence completion",command,VKD(vkWaitForFences)(vulkan.device,1,&command->fence,VK_TRUE,UINT64_MAX));
        if (result==VK_SUCCESS) {metal_gpu_time_complete(command);metal_diagnostic_command_complete(command);}
        if (result!=VK_SUCCESS) {
            metal_diagnostic_present_complete(command,0,0);
            retire_safe=result==VK_ERROR_DEVICE_LOST;
            char detail[128]; snprintf(detail,sizeof(detail),"Vulkan command fence failed: %d",result);
            metal_error(&command->error,"MTLCommandBufferErrorDomain",1,detail);
        }
        /* Clear borrowed upload fences before resetting the pool or running callbacks. */
        if (retire_safe && command->joined_upload) {
            metal_upload_complete_joined(command->joined_upload,command->fence);
            command->joined_upload=NULL;
        }
        __atomic_store_n(&command->object.content[1],result==VK_SUCCESS ? 4 : 5,__ATOMIC_RELEASE);
    } else {
        struct MetalCommandHandler *handler=command->scheduled;
        while (handler) { struct MetalCommandHandler *next=handler->next; _Block_release((void *)handler->block); free(handler); handler=next; }
        command->scheduled=NULL;
    }
    pthread_mutex_lock(&command->mutex); command->gpu_done=retire_safe; pthread_mutex_unlock(&command->mutex);
    if (metal_command_status(&command->object)==4) metal_first_frame_complete(command);
    failed|=metal_command_handlers(command,command->completed); command->completed=NULL;
    if (retire_safe) {
        struct MetalCommandPool *pool=command->pool_owner;
        pthread_mutex_lock(&pool->mutex);
        command->command=VK_NULL_HANDLE;
        command->prologue=VK_NULL_HANDLE;
        VkResult reset;
        const char *reset_operation;
        if (metal_command_status(&command->object)==4) {
            /* Begin resets command buffers from RESET_COMMAND_BUFFER pools; reset the fence explicitly. */
            reset_operation="vkResetFences";
            reset=command->fence ? VKD(vkResetFences)(vulkan.device,1,&pool->fence) : VK_SUCCESS;
        } else {
            /* An unsuccessful submit can leave a buffer in the recording state. */
            reset_operation="vkResetCommandPool";
            reset=VKD(vkResetCommandPool)(vulkan.device,pool->native,0);
        }
        pthread_mutex_unlock(&pool->mutex);
        metal_render_cleanup(command);metal_compute_cleanup(command);
        struct MetalCommandTexture *use=command->textures;
        while (use) { struct MetalCommandTexture *next=use->next; free(use); use=next; }
        command->textures=NULL;
        memset(command->texture_buckets,0,sizeof(command->texture_buckets));
        metal_command_release_resources(command);
        metal_snapshot_cleanup(command);
        /* Clear all previous ownership before publishing the pool for reuse. */
        command->pool_owner=NULL;
        if(reset==VK_SUCCESS)metal_pool_return(queue,pool);
        else {
            metal_pool_destroy(queue,pool);
            char detail[96];snprintf(detail,sizeof(detail),"%s result=%d",reset_operation,reset);
            record_failure("Vulkan command pool retirement failed",detail);
        }
        command->fence=VK_NULL_HANDLE;
    } else LOG("Vulkan ownership remains pinned: command fence did not establish safe retirement");
#if I2A_DEVELOPMENT
    static unsigned logged;
    if (__atomic_fetch_add(&logged,1,__ATOMIC_RELAXED)<24)
        LOG("Vulkan Metal command completed: operations=%u status=%lu",command->recorded_operations,metal_command_status(&command->object));
#endif
    pthread_mutex_lock(&command->mutex);
    command->callback_failed=failed; command->handlers_done=1; pthread_cond_broadcast(&command->condition);
    pthread_mutex_unlock(&command->mutex); metal_completing_command=NULL;
    if (retire_safe) metal_drawable_complete(command);
    if(retire_safe)metal_object_release((Word)command);
}
static int metal_command_texture_barrier(const struct MetalCommandTexture *use) {
    /* A transition out of SHADER_READ_ONLY orders later reads; repeated reads need no barrier. */
    return use->layout_used && !(use->texture->layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
        use->initial==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && use->initial_access==VK_ACCESS_SHADER_READ_BIT &&
        !(use->initial_stages&~use->texture->read_stages));
}
/* Caller owns the command and every layout-used texture in its journal. */
static VkResult metal_command_prepare_locked(struct MetalCommand *command) {
    unsigned needs_prologue=0;
    for (struct MetalCommandTexture *use=command->textures;use;use=use->next) needs_prologue|=metal_command_texture_barrier(use);
    uint64_t diagnostic_phase=render_diagnostic_clock();
    pthread_mutex_lock(&command->pool_owner->mutex);
#if I2A_DEVELOPMENT
    metal_batch_probe_record(command);
#endif
    metal_diagnostic_command_end(command);
    metal_gpu_time_end(command);
    VkResult result=VKD(vkEndCommandBuffer)(command->command);
    render_diagnostic_cost(RENDER_CPU_COMMIT_END,diagnostic_phase);
    if (result==VK_SUCCESS && needs_prologue) {
        diagnostic_phase=render_diagnostic_clock();
        VkCommandBufferAllocateInfo allocate={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=command->pool_owner->native,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
        command->prologue=command->pool_owner->prologue;
        if (!command->prologue) result=VKD(vkAllocateCommandBuffers)(vulkan.device,&allocate,&command->prologue);
        if (result==VK_SUCCESS) command->pool_owner->prologue=command->prologue;
        VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (result==VK_SUCCESS) result=VKD(vkBeginCommandBuffer)(command->prologue,&begin);
        if (result==VK_SUCCESS) {
             
            VkImageMemoryBarrier barriers[64];
            uint32_t count=0;
            VkPipelineStageFlags sources=0,destinations=0;
            for (struct MetalCommandTexture *use=command->textures;use;use=use->next) {
                if(!metal_command_texture_barrier(use))continue;
                struct MetalTexture *texture=use->texture;
                unsigned additional_reader=texture->layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && use->initial==texture->layout;
                barriers[count++]=(VkImageMemoryBarrier){.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .srcAccessMask=additional_reader ? VK_ACCESS_MEMORY_WRITE_BIT : metal_image_access(texture->layout),
                    .dstAccessMask=use->initial_access,.oldLayout=texture->layout,.newLayout=use->initial,
                    .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=texture->image,
                    .subresourceRange={texture->format.aspects,0,(uint32_t)texture->mips,0,(uint32_t)texture->layers}};
                sources|=additional_reader ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : metal_image_stages(texture->layout);destinations|=use->initial_stages ? use->initial_stages : metal_image_stages(use->initial);
                if (count==COUNT(barriers)) {
                    VKD(vkCmdPipelineBarrier)(command->prologue,sources,destinations,0,0,NULL,0,NULL,count,barriers);
                    count=0;sources=destinations=0;
                }
            }
            if(count)VKD(vkCmdPipelineBarrier)(command->prologue,sources,destinations,0,0,NULL,0,NULL,count,barriers);
            result=VKD(vkEndCommandBuffer)(command->prologue);
        }
        render_diagnostic_cost(RENDER_CPU_COMMIT_PROLOGUE,diagnostic_phase);
    }
    pthread_mutex_unlock(&command->pool_owner->mutex);
    return result;
}
static void metal_command_publish_layout(struct MetalCommandTexture *use) {
    VkPipelineStageFlags readers=use->read_stages;
    if (!use->layout_changed && use->texture->layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && use->layout==use->texture->layout)
        readers|=use->texture->read_stages;
    use->texture->read_stages=readers;use->texture->layout=use->layout;
}
static void metal_command_report_present(VkResult presented) {
    if (presented!=VK_SUCCESS && presented!=VK_SUBOPTIMAL_KHR && presented!=VK_ERROR_OUT_OF_DATE_KHR && presented!=VK_ERROR_SURFACE_LOST_KHR) {
        char detail[96];snprintf(detail,sizeof(detail),"vkQueuePresentKHR result=%d",presented);record_failure("Vulkan queue presentation failed",detail);
    }
}
static void metal_command_finish_submit_locked(struct MetalCommand *command,VkResult result) {
    if (result!=VK_SUCCESS) {
        char detail[160]; snprintf(detail,sizeof(detail),"Vulkan command submission failed: %d",result);
        metal_error(&command->error,"MTLCommandBufferErrorDomain",1,detail);
    }
    __atomic_store_n(&command->object.content[1],result==VK_SUCCESS ? 3 : 5,__ATOMIC_RELEASE);
    pthread_cond_broadcast(&command->condition);pthread_mutex_unlock(&command->mutex);
    metal_completion_enqueue(metal_completion_queue,command,metal_command_complete);
}
static void metal_command_submit(struct MetalCommand *command) {
    uint64_t diagnostic_commit=render_diagnostic_clock();
    pthread_mutex_lock(&command->mutex);
    metal_command_record_presentation(command);
    for (struct MetalCommandTexture *use=command->textures;use;use=use->next) if (use->layout_used) pthread_mutex_lock(&use->texture->mutex);
    render_diagnostic_cost(RENDER_CPU_COMMIT_SETUP,diagnostic_commit);
    VkResult result=metal_command_prepare_locked(command);
    uint64_t diagnostic_phase;
    VkFenceCreateInfo fence={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (result==VK_SUCCESS) {
        diagnostic_phase=render_diagnostic_clock();
        command->fence=command->pool_owner->fence;
        if (!command->fence) { result=VKD(vkCreateFence)(vulkan.device,&fence,NULL,&command->fence); if (result==VK_SUCCESS) command->pool_owner->fence=command->fence; }
        render_diagnostic_cost(RENDER_CPU_COMMIT_FENCE,diagnostic_phase);
    }
    VkResult presented=VK_SUCCESS,upload_result=VK_SUCCESS;
    if (result==VK_SUCCESS) {
        diagnostic_phase=render_diagnostic_clock();
        pthread_mutex_lock(&metal_uploads.mutex);
        struct MetalUploadBatch *upload=metal_upload_seal_locked(&upload_result);
        if (!upload) pthread_mutex_unlock(&metal_uploads.mutex);
        render_diagnostic_cost(RENDER_CPU_COMMIT_UPLOAD,diagnostic_phase);
        if (upload_result!=VK_SUCCESS) result=upload_result;
        else {
            /* Upload and guest work share submission order; guest completion fences remain independent. */
            VkCommandBuffer commands[3];
            unsigned count=0;
            if (upload) commands[count++]=upload->command;
            if (command->prologue) commands[count++]=command->prologue;
            commands[count++]=command->command;
            VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=count,.pCommandBuffers=commands};
            VkSemaphore signal=metal_drawable_signal(command);
            if (signal) { submit.signalSemaphoreCount=1; submit.pSignalSemaphores=&signal; }
            uint64_t diagnostic_lock=render_diagnostic_clock();
            pthread_mutex_lock(&vulkan_mutex);
            render_diagnostic_cost(8,diagnostic_lock);
#if I2A_DEVELOPMENT
            uint64_t diagnostic_submit=render_diagnostic_clock();
#endif
            result=VKD(vkQueueSubmit)(vulkan.queue,1,&submit,command->fence);
#if I2A_DEVELOPMENT
            if (diagnostic_submit) {
                uint64_t end=render_diagnostic_clock();
                if (end>=diagnostic_submit) {
                    command->diagnostic_submit_ns=end-diagnostic_submit;
                    render_cpu_work[4]+=command->diagnostic_submit_ns;
                    ++render_cpu_calls[4];
                }
            }
#endif
            if (upload && result==VK_SUCCESS) {
                metal_upload_submitted_locked(upload,command->fence);
                command->joined_upload=upload;
                pthread_mutex_unlock(&metal_uploads.mutex);
            }
            if (result==VK_SUCCESS) metal_diagnostic_submitted(command);
            if (result==VK_SUCCESS && command->drawable) {
                presented=metal_drawable_present(command);
                if (presented!=VK_SUCCESS && presented!=VK_SUBOPTIMAL_KHR) LOG("Vulkan presentation failed: %d",presented);
            }
            pthread_mutex_unlock(&vulkan_mutex);
            if (upload && result!=VK_SUCCESS) {
                /* Allocation errors accept no work; flush independent uploads but never retry device loss. */
                if (result==VK_ERROR_OUT_OF_HOST_MEMORY || result==VK_ERROR_OUT_OF_DEVICE_MEMORY)
                    upload_result=metal_upload_submit_locked(upload);
                else { upload_result=result; metal_upload_retire(upload); }
                pthread_mutex_unlock(&metal_uploads.mutex);
            }
        }
    } else upload_result=metal_upload_flush();
    if (upload_result!=VK_SUCCESS) {
        char detail[80];snprintf(detail,sizeof(detail),"Vulkan upload flush result=%d",upload_result);
        record_failure("Vulkan upload batch submission failed",detail);
    }
    metal_command_report_present(presented);
    for (struct MetalCommandTexture *use=command->textures;use;use=use->next) if(use->layout_used) {
        if (result==VK_SUCCESS) metal_command_publish_layout(use);
        pthread_mutex_unlock(&use->texture->mutex);
    }
    metal_command_finish_submit_locked(command,result);
    render_diagnostic_cost(13,diagnostic_commit);
}
#include "command_batch.inc"
static void metal_queue_drain_mode(struct MetalQueue *queue,int allow_batch) {
    pthread_mutex_lock(&queue->mutex);
    if (queue->draining || !queue->pending_head || metal_command_status(&queue->pending_head->object)<2) {
        pthread_mutex_unlock(&queue->mutex); return;
    }
    queue->draining=1; metal_object_retain((Word)queue);
    struct MetalQueue *previous=metal_draining_queue;metal_draining_queue=queue;
    for (;;) {
        struct MetalCommand *command=queue->pending_head;
        if (!command || metal_command_status(&command->object)<2) break;
        struct MetalCommand *group[METAL_SUBMIT_BATCH_LIMIT]={command};
        unsigned count=1;
        metal_queue_unlink_locked(queue,command);
        if (allow_batch && command->retained_references) while (count<COUNT(group) && !group[count-1]->drawable) {
            struct MetalCommand *next=queue->pending_head;
            if (!next || metal_command_status(&next->object)<2 || !next->retained_references) break;
            metal_queue_unlink_locked(queue,next);group[count++]=next;
        }
        pthread_mutex_unlock(&queue->mutex);
        if (count==1) metal_command_submit(command);
        else metal_command_submit_batch(group,count);
        pthread_mutex_lock(&queue->mutex);
    }
    metal_draining_queue=previous;
    queue->draining=0;pthread_cond_broadcast(&queue->drained);pthread_mutex_unlock(&queue->mutex);
    metal_object_release((Word)queue);
}
static void metal_queue_drain(struct MetalQueue *queue) { metal_queue_drain_mode(queue,0); }
static void metal_command_commit(struct MetalCommand *command,const char *selector) {
    struct MetalQueue *queue=(void *)command->object.content[0];
    if (!vulkan.available || !queue->execution_enabled) stop("Metal submission backend unavailable or queue disabled",selector);
    pthread_mutex_lock(&command->mutex);
    if (command->object.content[1]>=2 || command->active_encoder) {
        pthread_mutex_unlock(&command->mutex); stop("Command already committed or encoder still active",selector);
    }
    if (!command->object.content[1]) metal_enqueue_locked(command);
    metal_object_retain((Word)command);
    __atomic_store_n(&command->object.content[1],2,__ATOMIC_RELEASE);
    pthread_mutex_unlock(&command->mutex);
    /* Commit reservations in order; release the queue lock before taking command locks. */
    if (!metal_submission_defer(command,queue)) metal_queue_drain(queue);
}
static void metal_command_wait(struct MetalCommand *command,const char *selector) {
    if (metal_completing_command==command) return;
    metal_submission_boundary();
    uint64_t diagnostic_start=render_diagnostic_clock();
    pthread_mutex_lock(&command->mutex);
    if (command->object.content[1]<2) { pthread_mutex_unlock(&command->mutex); stop("Waiting on an uncommitted Metal command",selector); }
    int completed=!strcmp(selector,"waitUntilCompleted");
    while (completed ? !command->handlers_done : metal_command_status(&command->object)<3) pthread_cond_wait(&command->condition,&command->mutex);
    int failed=command->callback_failed;
    pthread_mutex_unlock(&command->mutex);
    render_diagnostic_cost(2,diagnostic_start);
    if (completed && failed) stop("Original Metal completion callback failed",selector);
}
static Word metal_command_error(struct MetalCommand *command) { return command->error; }
static void metal_blit_destroy(Word value) {free((void *)value);}
static Word metal_blit_encoder(struct MetalCommand *command,const char *selector) {
    struct MetalBlitEncoder *encoder=calloc(1,sizeof(*encoder));
    if (!encoder) return 0;
    encoder->object=(struct MetalResource){.isa=external_class("_OBJC_CLASS_$_I2AMetalBlitCommandEncoder"),.device=metal_command_device(&command->object)};
    encoder->command=(void *)metal_object_retain((Word)command);
    pthread_mutex_lock(&command->mutex);
    if (command->object.content[1]>=2 || command->active_encoder) {pthread_mutex_unlock(&command->mutex);metal_object_release((Word)command);free(encoder);stop("Command cannot create a blit encoder",selector);}
    command->active_encoder=(Word)encoder;pthread_mutex_unlock(&command->mutex);
    metal_lifetime_init((Word)encoder,__builtin_offsetof(struct MetalBlitEncoder,lifetime),metal_blit_destroy);
    return metal_retain_autorelease((Word)encoder);
}
static void metal_blit_check(struct MetalBlitEncoder *encoder,const char *selector) {
    if (encoder->ended || encoder->command->active_encoder!=(Word)encoder || metal_command_status(&encoder->command->object)>=2)
        stop("Metal blit encoder is not recording",selector);
}
static void metal_blit_end(struct MetalBlitEncoder *encoder,const char *selector) {
    metal_blit_check(encoder,selector);
    encoder->ended=1; encoder->command->active_encoder=0;
    metal_object_release((Word)encoder->command);metal_object_release((Word)encoder);
}
static void metal_blit_mipmaps(struct MetalBlitEncoder *encoder,const char *selector,struct MetalTexture *texture) {
    metal_blit_check(encoder,selector);
    if (!texture || texture->object.isa!=external_class("_OBJC_CLASS_$_I2AMetalTexture") || texture->samples!=1 || texture->format.aspects!=VK_IMAGE_ASPECT_COLOR_BIT)
        stop("Invalid mipmap-generation texture",selector);
    if (texture->mips==1) return;
    VkFormatProperties properties;
    PFN_vkGetPhysicalDeviceFormatProperties query=(PFN_vkGetPhysicalDeviceFormatProperties)vulkan.get_instance_proc(vulkan.instance,"vkGetPhysicalDeviceFormatProperties");
    query(vulkan.physical,texture->format.format,&properties);
    VkFormatFeatureFlags required=VK_FORMAT_FEATURE_BLIT_SRC_BIT|VK_FORMAT_FEATURE_BLIT_DST_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((properties.optimalTilingFeatures&required)!=required) stop("Vulkan linear mipmap generation unsupported for this format",selector);
    struct MetalCommandTexture *use=metal_command_texture(encoder->command,texture);
    use->layout_used=1;
    VkCommandBuffer command=encoder->command->command;
    pthread_mutex_lock(&encoder->command->pool_owner->mutex);
    VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.srcAccessMask=use->layout==VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.oldLayout=use->layout,.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=texture->image,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,(uint32_t)texture->mips,0,(uint32_t)texture->layers}};
    VKD(vkCmdPipelineBarrier)(command,use->layout==VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    uint32_t width=(uint32_t)texture->width,height=(uint32_t)texture->height,depth=(uint32_t)texture->depth;
    for (unsigned level=0;level<texture->mips;++level) {
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.subresourceRange.baseMipLevel=level; barrier.subresourceRange.levelCount=1;
        VKD(vkCmdPipelineBarrier)(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
        if (level+1==texture->mips) break;
        uint32_t next_width=width>1 ? width/2 : 1,next_height=height>1 ? height/2 : 1,next_depth=depth>1 ? depth/2 : 1;
        VkImageBlit blit={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,0,(uint32_t)texture->layers},
            .srcOffsets={{0,0,0},{(int32_t)width,(int32_t)height,(int32_t)depth}},
            .dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level+1,0,(uint32_t)texture->layers},
            .dstOffsets={{0,0,0},{(int32_t)next_width,(int32_t)next_height,(int32_t)next_depth}}};
        VKD(vkCmdBlitImage)(command,texture->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,texture->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_LINEAR);
        width=next_width; height=next_height; depth=next_depth;
    }
    VkImageLayout final_layout=(texture->native_usage&VK_IMAGE_USAGE_SAMPLED_BIT) ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; barrier.newLayout=final_layout;
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT;
    barrier.subresourceRange.baseMipLevel=0; barrier.subresourceRange.levelCount=(uint32_t)texture->mips;
    VKD(vkCmdPipelineBarrier)(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,NULL,0,NULL,1,&barrier);
    pthread_mutex_unlock(&encoder->command->pool_owner->mutex);
    use->layout=final_layout;use->layout_changed=1;
    use->read_stages=final_layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? metal_image_stages(final_layout) : 0;
    ++encoder->command->recorded_operations;
#if I2A_DEVELOPMENT
    if (render_diagnostics_requested) {
        static unsigned traces;
        if (__atomic_fetch_add(&traces,1,__ATOMIC_RELAXED)<16)
            LOG("Vulkan mipmap generation recorded: %lux%lu levels=%lu layers=%lu",texture->width,texture->height,texture->mips,texture->layers);
    }
#endif
}
#include "blit_copy.inc"
static void metal_blit_debug_push(struct MetalBlitEncoder *encoder,const char *selector,Word text) { metal_blit_check(encoder,selector); if (!text) stop("Nil debug group",selector); ++encoder->debug_depth; }
static void metal_blit_debug_pop(struct MetalBlitEncoder *encoder,const char *selector) { metal_blit_check(encoder,selector); if (!encoder->debug_depth) stop("Unbalanced debug group",selector); --encoder->debug_depth; }
static Method metal_commands_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver || class_receiver) return NULL;
    if (!strcmp(receiver,"_OBJC_CLASS_$_I2AMetalCommandBuffer")) {
        if (!strcmp(selector,"commit")) return (Method)metal_command_commit;
        if (!strcmp(selector,"waitUntilCompleted") || !strcmp(selector,"waitUntilScheduled")) return (Method)metal_command_wait;
        if (!strcmp(selector,"addCompletedHandler:") || !strcmp(selector,"addScheduledHandler:")) return (Method)metal_command_add_handler;
        if (!strcmp(selector,"error")) return (Method)metal_command_error;
        if (!strcmp(selector,"blitCommandEncoder")) return (Method)metal_blit_encoder;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_I2AMetalBlitCommandEncoder")) {
        if (!strcmp(selector,"device")) return (Method)metal_resource_device;
        if (!strcmp(selector,"label")) return (Method)metal_resource_label;
        if (!strcmp(selector,"setLabel:")) return (Method)metal_resource_set_label;
        if (!strcmp(selector,"endEncoding")) return (Method)metal_blit_end;
        if (!strcmp(selector,"generateMipmapsForTexture:")) return (Method)metal_blit_mipmaps;
        if (!strcmp(selector,"copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:")) return (Method)metal_blit_copy_texture;
        if (!strcmp(selector,"pushDebugGroup:")) return (Method)metal_blit_debug_push;
        if (!strcmp(selector,"popDebugGroup")) return (Method)metal_blit_debug_pop;
        if (!strcmp(selector,"insertDebugSignpost:")) return (Method)noop;
    }
    return NULL;
}
#undef VKD
