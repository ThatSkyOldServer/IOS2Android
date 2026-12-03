/* Defer commits only within a drawable-bound display callback; observations drain the batch. */
enum { METAL_SUBMIT_BATCH_LIMIT=8 };
static _Thread_local struct MetalQueue *metal_draining_queue;
static void metal_queue_drain_mode(struct MetalQueue *,int);

static struct MetalCommandTexture *metal_batch_lock_textures(struct MetalCommand **commands,unsigned count) {
    struct MetalCommandTexture *at[METAL_SUBMIT_BATCH_LIMIT],*locked=NULL;
    for (unsigned i=0;i<count;++i) at[i]=commands[i]->textures;
    /* Merge journals in address order to preserve texture lock ordering. */
    for (;;) {
        struct MetalCommandTexture *first=NULL;
        for (unsigned i=0;i<count;++i) {
            while (at[i] && !at[i]->layout_used) at[i]=at[i]->next;
            if (at[i] && (!first || (Word)at[i]->texture<(Word)first->texture)) first=at[i];
        }
        if (!first) return locked;
        pthread_mutex_lock(&first->texture->mutex);
        first->batch_locked_next=locked;locked=first;
        for (unsigned i=0;i<count;++i) if (at[i] && at[i]->texture==first->texture) at[i]=at[i]->next;
    }
}

static void metal_command_submit_batch(struct MetalCommand **commands,unsigned count) {
    uint64_t began=render_diagnostic_clock();
    VkFence probe_fence=VK_NULL_HANDLE;
#if I2A_DEVELOPMENT
    struct MetalBatchProbe *probe=metal_batch_probe_create(count);
    if (probe) probe_fence=probe->fence;
    int probe_submitted=0;
#endif
    for (unsigned i=0;i<count;++i) {
        pthread_mutex_lock(&commands[i]->mutex);
        metal_command_record_presentation(commands[i]);
    }
    struct MetalCommandTexture *locked=metal_batch_lock_textures(commands,count);
    render_diagnostic_cost(RENDER_CPU_COMMIT_SETUP,began);
    uint64_t upload_start=render_diagnostic_clock();
    /* Submit uploads first using their own fence for staging retirement. */
    VkResult upload=metal_upload_flush();
    render_diagnostic_cost(RENDER_CPU_COMMIT_UPLOAD,upload_start);
    if (upload!=VK_SUCCESS) {
        char detail[80];snprintf(detail,sizeof(detail),"Vulkan upload flush result=%d",upload);
        record_failure("Vulkan upload batch submission failed",detail);
    }
    VkResult results[METAL_SUBMIT_BATCH_LIMIT];
    VkCommandBuffer buffers[METAL_SUBMIT_BATCH_LIMIT][2];
    VkSemaphore signals[METAL_SUBMIT_BATCH_LIMIT][2];
    uint64_t signal_values[METAL_SUBMIT_BATCH_LIMIT][2];
    VkTimelineSemaphoreSubmitInfo timelines[METAL_SUBMIT_BATCH_LIMIT];
    VkSubmitInfo submits[METAL_SUBMIT_BATCH_LIMIT];
    unsigned slots[METAL_SUBMIT_BATCH_LIMIT],ready=0;
    for (unsigned i=0;i<count;++i) {
        struct MetalCommand *command=commands[i];
#if I2A_DEVELOPMENT
        command->completion_probe=probe;
        command->completion_probe_slot=i;
#endif
        results[i]=upload==VK_SUCCESS ? metal_command_prepare_locked(command) : upload;
        if (results[i]!=VK_SUCCESS) {
#if I2A_DEVELOPMENT
            command->completion_probe=NULL;
#endif
            continue;
        }
        /* Hold journal locks until submission succeeds or layout snapshots are restored. */
        for (struct MetalCommandTexture *use=command->textures;use;use=use->next) if (use->layout_used) {
            use->saved_layout=use->texture->layout;use->saved_read_stages=use->texture->read_stages;
            metal_command_publish_layout(use);
        }
        unsigned j=ready++;
        slots[j]=i;buffers[j][0]=command->prologue;buffers[j][1]=command->command;
        signals[j][0]=vulkan.completion_timeline;signals[j][1]=metal_drawable_signal(command);
        signal_values[j][1]=0; /* value ignored for the binary present semaphore */
        unsigned signal_count=signals[j][1] ? 2 : 1;
        timelines[j]=(VkTimelineSemaphoreSubmitInfo){.sType=VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
            .signalSemaphoreValueCount=signal_count,.pSignalSemaphoreValues=signal_values[j]};
        submits[j]=(VkSubmitInfo){.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.pNext=&timelines[j],
            .commandBufferCount=command->prologue ? 2 : 1,.pCommandBuffers=buffers[j]+(command->prologue ? 0 : 1),
            .signalSemaphoreCount=signal_count,.pSignalSemaphores=signals[j]};
    }
    VkResult presented=VK_SUCCESS;
    if (ready) {
        uint64_t lock_start=render_diagnostic_clock();
        pthread_mutex_lock(&vulkan_mutex);
        render_diagnostic_cost(8,lock_start);
        for (unsigned j=0;j<ready;++j) signal_values[j][0]=++vulkan.completion_value;
        uint64_t submit_start=render_diagnostic_clock();
        VkResult result=VKD(vkQueueSubmit)(vulkan.queue,ready,submits,probe_fence);
        if (submit_start) {
            uint64_t end=render_diagnostic_clock();
            if (end>=submit_start) {
                uint64_t elapsed=end-submit_start;
                render_cpu_work[4]+=elapsed;++render_cpu_calls[4];
#if I2A_DEVELOPMENT
                /* Charge the native call once, not to every logical command. */
                commands[slots[0]]->diagnostic_submit_ns=elapsed;
#endif
            }
        }
        if (result==VK_SUCCESS) {
#if I2A_DEVELOPMENT
            if (probe) { probe->remaining=ready;probe_submitted=1; }
#endif
            for (unsigned j=0;j<ready;++j) {
                struct MetalCommand *command=commands[slots[j]];
                command->completion_value=signal_values[j][0];
                metal_diagnostic_submitted(command);
            }
            struct MetalCommand *last=commands[slots[ready-1]];
            if (last->drawable) presented=metal_drawable_present(last);
#if I2A_DEVELOPMENT
            static unsigned logged;
            if (__atomic_fetch_add(&logged,1,__ATOMIC_RELAXED)<8)
                LOG("Vulkan frame batch submitted: commands=%u first=%llu last=%llu present=%u",ready,
                    (unsigned long long)signal_values[0][0],(unsigned long long)signal_values[ready-1][0],(unsigned)(last->drawable!=NULL));
#endif
        } else {
            while (ready) {
                unsigned i=slots[--ready];results[i]=result;
                for (struct MetalCommandTexture *use=commands[i]->textures;use;use=use->next) if (use->layout_used) {
                    use->texture->layout=use->saved_layout;use->texture->read_stages=use->saved_read_stages;
                }
            }
            char detail[80];snprintf(detail,sizeof(detail),"vkQueueSubmit frame batch result=%d",result);
            record_failure("Vulkan frame batch submission failed",detail);
        }
        pthread_mutex_unlock(&vulkan_mutex);
    }
    while (locked) {
        struct MetalCommandTexture *next=locked->batch_locked_next;
        pthread_mutex_unlock(&locked->texture->mutex);locked=next;
    }
#if I2A_DEVELOPMENT
    if (probe && !probe_submitted) {
        for (unsigned i=0;i<count;++i) commands[i]->completion_probe=NULL;
        metal_batch_probe_destroy(probe);
    }
#endif
    metal_command_report_present(presented);
    for (unsigned i=0;i<count;++i) metal_command_finish_submit_locked(commands[i],results[i]);
    render_diagnostic_cost(13,began);
}

static struct {
    pthread_mutex_t mutex;
    struct MetalCommand *present;
    pid_t owner;
    unsigned armed,deferred;
} metal_submit_scope={.mutex=PTHREAD_MUTEX_INITIALIZER};

static void metal_submission_close(int owner_only) {
    if (metal_draining_queue || !__atomic_load_n(&metal_submit_scope.armed,__ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&metal_submit_scope.mutex);
    struct MetalCommand *present=metal_submit_scope.present;
    if (!present || (owner_only && metal_submit_scope.owner!=gettid())) {
        pthread_mutex_unlock(&metal_submit_scope.mutex);return;
    }
    /* Keep the drain anchor until all earlier commands reach the Vulkan queue. */
    struct MetalQueue *queue=(void *)present->object.content[0];
    metal_queue_drain_mode(queue,1);
    pthread_mutex_lock(&queue->mutex);
    while (queue->draining) pthread_cond_wait(&queue->drained,&queue->mutex);
    pthread_mutex_unlock(&queue->mutex);
    metal_submit_scope.present=NULL;metal_submit_scope.deferred=0;
    __atomic_store_n(&metal_submit_scope.armed,0,__ATOMIC_RELEASE);
    pthread_mutex_unlock(&metal_submit_scope.mutex);
    metal_object_release((Word)present);
}
static void metal_submission_boundary(void) { metal_submission_close(0); }
static void metal_display_turn_end(void) { metal_submission_close(1); }

static void metal_submission_arm(struct MetalCommand *command) {
    if (!metal_display_turn || !vulkan.completion_timeline || !command->retained_references || metal_draining_queue) return;
    metal_submission_boundary();
    pthread_mutex_lock(&metal_submit_scope.mutex);
    if (!metal_submit_scope.present) {
        metal_submit_scope.present=(void *)metal_object_retain((Word)command);
        metal_submit_scope.owner=gettid();
        __atomic_store_n(&metal_submit_scope.armed,1,__ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&metal_submit_scope.mutex);
}

static int metal_submission_defer(struct MetalCommand *command,struct MetalQueue *queue) {
    if (metal_draining_queue || !__atomic_load_n(&metal_submit_scope.armed,__ATOMIC_ACQUIRE)) return 0;
    pthread_mutex_lock(&metal_submit_scope.mutex);
    struct MetalCommand *present=metal_submit_scope.present;
    int deferred=present && command!=present && command->retained_references &&
        present->object.content[0]==(Word)queue && metal_submit_scope.owner==gettid() &&
        metal_submit_scope.deferred<2*METAL_SUBMIT_BATCH_LIMIT-1;
    if (deferred) ++metal_submit_scope.deferred;
    pthread_mutex_unlock(&metal_submit_scope.mutex);
    if (!deferred) metal_submission_boundary();
    return deferred;
}
