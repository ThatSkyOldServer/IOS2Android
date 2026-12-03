struct MetalCopyPoint { size_t x,y,z; };
static void metal_blit_region_check(struct MetalTexture *texture,Word slice,Word level,struct MetalCopyPoint origin,struct MetalCopyPoint extent,const char *selector) {
    if(!texture || texture->object.isa!=external_class("_OBJC_CLASS_$_I2AMetalTexture") || level>=texture->mips || slice>=texture->layers)
        stop("Invalid blit texture subresource",selector);
    size_t width=texture->width>>level,height=texture->height>>level,depth=texture->depth>>level;
    if(!width)width=1;if(!height)height=1;if(!depth)depth=1;
    if(origin.x>width || extent.x>width-origin.x || origin.y>height || extent.y>height-origin.y || origin.z>depth || extent.z>depth-origin.z)
        stop("Blit texture region out of bounds",selector);
    if(origin.x%texture->format.width || origin.y%texture->format.height ||
       (extent.x%texture->format.width && origin.x+extent.x!=width) || (extent.y%texture->format.height && origin.y+extent.y!=height))
        stop("Misaligned compressed blit region",selector);
}
static void metal_blit_copy_texture(struct MetalBlitEncoder *encoder,const char *selector,
        struct MetalTexture *source,Word source_slice,Word source_level,struct MetalCopyPoint source_origin,struct MetalCopyPoint size,
        struct MetalTexture *destination,Word destination_slice,Word destination_level,struct MetalCopyPoint destination_origin) {
    metal_blit_check(encoder,selector);
    metal_blit_region_check(source,source_slice,source_level,source_origin,size,selector);
    metal_blit_region_check(destination,destination_slice,destination_level,destination_origin,size,selector);
    if(source->samples!=destination->samples || source->format.bytes!=destination->format.bytes || source->format.width!=destination->format.width ||
       source->format.height!=destination->format.height || source->format.aspects!=destination->format.aspects || source->decode_pvrtc || destination->decode_pvrtc ||
       (source->format.aspects!=VK_IMAGE_ASPECT_COLOR_BIT && source->format.format!=destination->format.format))
    {
        char detail[256];snprintf(detail,sizeof(detail),"source Metal=%u Vk=%d bytes=%u samples=%lu; destination Metal=%u Vk=%d bytes=%u samples=%lu",
            source->format.metal,source->format.format,source->format.bytes,source->samples,destination->format.metal,destination->format.format,destination->format.bytes,destination->samples);
        stop("Incompatible blit texture formats",detail);
    }
    if(!size.x || !size.y || !size.z)return;
    if(source==destination && source_slice==destination_slice && source_level==destination_level &&
       source_origin.x<destination_origin.x+size.x && destination_origin.x<source_origin.x+size.x &&
       source_origin.y<destination_origin.y+size.y && destination_origin.y<source_origin.y+size.y &&
       source_origin.z<destination_origin.z+size.z && destination_origin.z<source_origin.z+size.z)
        stop("Overlapping blit texture regions",selector);
    struct MetalCommandTexture *read=metal_command_texture(encoder->command,source),*write=metal_command_texture(encoder->command,destination);
    VkImageLayout source_layout=source==destination ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkImageLayout destination_layout=source==destination ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    struct MetalCommandTexture *uses[]={read,write};VkImageLayout layouts[]={source_layout,destination_layout};
    VkImageMemoryBarrier barriers[2];unsigned count=source==destination ? 1 : 2;VkPipelineStageFlags stages=0;
    for(unsigned i=0;i<count;++i){struct MetalCommandTexture *use=uses[i];struct MetalTexture *texture=use->texture;
        use->layout_used=1;stages|=metal_image_stages(use->layout);
        barriers[i]=(VkImageMemoryBarrier){.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.srcAccessMask=metal_image_access(use->layout),
            .dstAccessMask=source==destination ? VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT : i ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout=use->layout,.newLayout=layouts[i],.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=texture->image,
            .subresourceRange={texture->format.aspects,0,(uint32_t)texture->mips,0,(uint32_t)texture->layers}};
    }
    VkImageCopy regions[2];unsigned region_count=0;
    for(unsigned bit=1;bit<=VK_IMAGE_ASPECT_STENCIL_BIT;bit<<=1)if(source->format.aspects&bit){
        regions[region_count++]=(VkImageCopy){.srcSubresource={bit,(uint32_t)source_level,(uint32_t)source_slice,1},
            .srcOffset={(int32_t)source_origin.x,(int32_t)source_origin.y,(int32_t)source_origin.z},
            .dstSubresource={bit,(uint32_t)destination_level,(uint32_t)destination_slice,1},
            .dstOffset={(int32_t)destination_origin.x,(int32_t)destination_origin.y,(int32_t)destination_origin.z},
            .extent={(uint32_t)size.x,(uint32_t)size.y,(uint32_t)size.z}};
    }
    pthread_mutex_lock(&encoder->command->pool_owner->mutex);
    VKD(vkCmdPipelineBarrier)(encoder->command->command,stages,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,count,barriers);
    VKD(vkCmdCopyImage)(encoder->command->command,source->image,source_layout,destination->image,destination_layout,region_count,regions);
    pthread_mutex_unlock(&encoder->command->pool_owner->mutex);
    for(unsigned i=0;i<count;++i){uses[i]->layout=layouts[i];uses[i]->layout_changed=1;uses[i]->read_stages=0;}
    ++encoder->command->recorded_operations;
}
