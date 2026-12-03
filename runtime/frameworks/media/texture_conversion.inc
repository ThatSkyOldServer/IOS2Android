/* Convert linear Metal textures to SDR with a render pass. */
#define VKD(name) ((PFN_##name)vulkan.get_device_proc(vulkan.device,#name))
struct MediaTextureConversion {
    struct MetalCommandCleanup cleanup;
    struct MetalPresentationRenderer renderer;
    struct MediaPixelBuffer *owner;
    struct MediaTextureConversion *next;
};
static void media_conversion_cache_destroy(struct MediaTextureConversion *conversion) {
    while(conversion){struct MediaTextureConversion *next=conversion->next;
        metal_presentation_renderer_destroy(&conversion->renderer);free(conversion);conversion=next;}
}
static void media_conversion_recycle(struct MetalCommandCleanup *item) {
    struct MediaTextureConversion *conversion=(void *)item;
    struct MediaPixelBuffer *pixel=conversion->owner;
    /* Reuse conversion state only after command completion or cancellation. */
    pthread_mutex_lock(&pixel->conversion_mutex);
    conversion->next=pixel->conversions;pixel->conversions=conversion;
    pthread_mutex_unlock(&pixel->conversion_mutex);
}
static Word __attribute__((unused)) media_encode_srgb_pixel_buffer(Word command_object,Word source_object,Word pixel_object) {
    struct MetalCommand *command=(void *)command_object;
    struct MetalTexture *source=(void *)source_object;
    struct MediaPixelBuffer *pixel=(void *)pixel_object;
    if(!vulkan.available || !command || !source || !pixel ||
       command->object.isa!=external_class("_OBJC_CLASS_$_I2AMetalCommandBuffer") ||
       source->object.isa!=external_class("_OBJC_CLASS_$_I2AMetalTexture") ||
       pixel->isa!=external_class("_OBJC_CLASS_$_I2APixelBuffer"))return 0;
    struct MetalTexture *destination=pixel->texture;
    if(!destination || source==destination || source->type!=2 || source->samples!=1 || source->layers!=1 ||
       source->format.aspects!=VK_IMAGE_ASPECT_COLOR_BIT || !(source->native_usage&VK_IMAGE_USAGE_SAMPLED_BIT) ||
       (destination->format.metal!=70 && destination->format.metal!=80) || pixel->locks)return 0;
    if(metal_command_status(&command->object)>=2 || command->active_encoder)return 0;
    pthread_mutex_lock(&pixel->conversion_mutex);
    struct MediaTextureConversion *conversion=pixel->conversions;
    if(conversion)pixel->conversions=conversion->next;
    pthread_mutex_unlock(&pixel->conversion_mutex);
    const char *operation=NULL;VkExtent2D extent={(uint32_t)pixel->width,(uint32_t)pixel->height};
    if(!conversion){
        conversion=calloc(1,sizeof(*conversion));if(!conversion)return 0;
        VkResult result=metal_presentation_renderer_create(&conversion->renderer,destination->format.format,
            &destination->image,1,extent,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,&operation);
        if(result!=VK_SUCCESS){free(conversion);return 0;}
        conversion->owner=pixel;conversion->cleanup.destroy=media_conversion_recycle;
    }
    /* A previous source view can have been destroyed and its handle reused. */
    conversion->renderer.sources[0]=VK_NULL_HANDLE;
    metal_command_hold(command,(Word)pixel);
    /* Register cleanup before unwinding is possible; retain resources until command retirement. */
    conversion->cleanup.next=command->cleanups;command->cleanups=&conversion->cleanup;
    metal_command_hold(command,(Word)source);metal_command_hold(command,(Word)destination);
    struct MetalCommandTexture *uses[]={metal_command_texture(command,source),metal_command_texture(command,destination)};
    VkImageLayout layouts[]={VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAccessFlags accesses[]={VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
    VkPipelineStageFlags stages[]={VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    pthread_mutex_lock(&command->pool_owner->mutex);
    for(unsigned i=0;i<2;++i) {
        struct MetalCommandTexture *use=uses[i];struct MetalTexture *texture=use->texture;
        if(!use->layout_used) {
            use->layout_used=1;use->initial=use->layout=layouts[i];use->initial_access=accesses[i];use->initial_stages=stages[i];
        } else {
            VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .srcAccessMask=metal_image_access(use->layout),.dstAccessMask=accesses[i],.oldLayout=use->layout,.newLayout=layouts[i],
                .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=texture->image,
                .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,(uint32_t)texture->mips,0,(uint32_t)texture->layers}};
            VKD(vkCmdPipelineBarrier)(command->command,metal_image_stages(use->layout),stages[i],0,0,NULL,0,NULL,1,&barrier);
            use->layout_changed|=use->layout!=layouts[i];use->layout=layouts[i];
        }
        use->read_stages=i ? 0 : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }
    metal_presentation_renderer_record(&conversion->renderer,command,source,0,extent,destination->format.format,VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR);
    pthread_mutex_unlock(&command->pool_owner->mutex);++command->recorded_operations;
    return (Word)destination;
}
#undef VKD
