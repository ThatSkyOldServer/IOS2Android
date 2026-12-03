 
#define VKD(name) ({ static PFN_##name cached; PFN_##name fn=__atomic_load_n(&cached,__ATOMIC_ACQUIRE); if (!fn) { fn=(PFN_##name)vulkan.get_device_proc(vulkan.device,#name); __atomic_store_n(&cached,fn,__ATOMIC_RELEASE); } fn; })
#include "presentation_render.inc"
struct MetalPresentation;
struct MetalDrawable { Word isa; struct MetalPresentation *destination; struct MetalTexture *texture; uint32_t index; unsigned presented,scheduled,retired; Word identifier,layer; VkResult result; struct MetalLifetime lifetime; };
static void metal_drawable_retire(struct MetalDrawable *);
static void metal_target_release(struct MetalPresentation *);
static void metal_drawable_destroy(Word value) {
    struct MetalDrawable *drawable=(void *)value;
    metal_drawable_retire(drawable);
    metal_target_release(drawable->destination);
    metal_object_release((Word)drawable->texture);metal_object_release(drawable->layer); free(drawable);
}
struct MetalPresentation {
    pthread_mutex_t mutex;
    Word scene;
    unsigned references;
    VkSurfaceKHR surface;
    ANativeWindow *window;
    unsigned generation;
    int width,height;
    struct MetalPresentation *next;
    VkSwapchainKHR swapchain;
    VkFence acquire_fence;
    VkFormat format;
    VkFormat source_format;
    Word source_pixel_format;
    VkExtent2D extent;
    VkSurfaceTransformFlagBitsKHR transform,current_transform;
    VkSurfaceTransformFlagsKHR supported_transforms;
    VkImageUsageFlags supported_usage;
    struct MetalPresentationRenderer renderer;
    uint32_t count;
    VkImage *images;
    VkSemaphore *finished;
    unsigned *presented;
    struct MetalTexture **backings;

    unsigned outstanding,dirty,first_frame_delivered;
    VkResult last_failure;
    const char *last_operation;
};
static Word drawable_identifier;
static struct MetalPresentation *presentation_targets;
static pthread_mutex_t presentation_targets_mutex=PTHREAD_MUTEX_INITIALIZER;
static void metal_target_release(struct MetalPresentation *target);
static struct MetalPresentation *metal_target_acquire(Word scene) {
    pthread_mutex_lock(&presentation_targets_mutex);
    struct MetalPresentation *target=presentation_targets;
    while(target && target->scene!=scene)target=target->next;
    if(!target){
        /* Do not recreate a registry owner after the Activity lost its Surface. */
        pthread_mutex_lock(&graphics.mutex);
        struct SceneSurface *surface=scene_surfaces;
        while(surface && surface->host!=scene)surface=surface->next;
        if(surface)target=calloc(1,sizeof(*target));
        pthread_mutex_unlock(&graphics.mutex);
        if(target){pthread_mutex_init(&target->mutex,NULL);target->scene=scene;target->references=1;target->next=presentation_targets;presentation_targets=target;}
    }
    if(target)++target->references;
    pthread_mutex_unlock(&presentation_targets_mutex);
    return target;
}

static void metal_drawable_retire(struct MetalDrawable *drawable) {
    struct MetalPresentation *target=drawable->destination;
    if (__atomic_load_n(&drawable->retired,__ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&target->mutex);
    if (!__atomic_load_n(&drawable->retired,__ATOMIC_RELAXED)) {
        /* Abandoned acquisitions require swapchain replacement before slot reuse. */
        if (!drawable->presented || (drawable->result!=VK_SUCCESS && drawable->result!=VK_SUBOPTIMAL_KHR))
            __atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);
        if (target->outstanding) --target->outstanding;
        __atomic_store_n(&drawable->retired,1,__ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&target->mutex);
}

/* Retain the surface and swapchain resources until the last drawable retires. */
static void metal_target_clear(struct MetalPresentation *target) {
    metal_presentation_renderer_destroy(&target->renderer);
    if (target->swapchain) VKD(vkDestroySwapchainKHR)(vulkan.device,target->swapchain,NULL);
    if (target->acquire_fence) VKD(vkDestroyFence)(vulkan.device,target->acquire_fence,NULL);
    for (unsigned i=0;i<target->count;++i) {
        struct MetalTexture *backing=target->backings[i];
        target->backings[i]=NULL; metal_object_release((Word)backing);
        if (target->finished[i]) VKD(vkDestroySemaphore)(vulkan.device,target->finished[i],NULL);
        target->finished[i]=VK_NULL_HANDLE; target->presented[i]=0; target->images[i]=VK_NULL_HANDLE;
    }
    free(target->images);target->images=NULL;
    free(target->finished);target->finished=NULL;
    free(target->presented);target->presented=NULL;
    free(target->backings);target->backings=NULL;
    target->swapchain=VK_NULL_HANDLE; target->acquire_fence=VK_NULL_HANDLE; target->count=0;
    PFN_vkDestroySurfaceKHR destroy=(PFN_vkDestroySurfaceKHR)vulkan.get_instance_proc(vulkan.instance,"vkDestroySurfaceKHR");
    if (target->surface) destroy(vulkan.instance,target->surface,NULL);
    target->surface=VK_NULL_HANDLE;
    if (target->window) ANativeWindow_release(target->window);
    target->window=NULL;
}
static void metal_target_release(struct MetalPresentation *target) {
    pthread_mutex_lock(&presentation_targets_mutex);
    int destroy=!--target->references;
    pthread_mutex_unlock(&presentation_targets_mutex);
    if(!destroy)return;
    pthread_mutex_lock(&vulkan_mutex);
    if(target->surface){VKD(vkQueueWaitIdle)(vulkan.queue);metal_target_clear(target);}
    pthread_mutex_unlock(&vulkan_mutex);
    pthread_mutex_destroy(&target->mutex);
    free(target);
}
static void metal_target_detach(Word scene) {
    pthread_mutex_lock(&presentation_targets_mutex);
    struct MetalPresentation **slot=&presentation_targets;
    while(*slot && (*slot)->scene!=scene)slot=&(*slot)->next;
    struct MetalPresentation *target=*slot;
    if(target)*slot=target->next;
    pthread_mutex_unlock(&presentation_targets_mutex);
    if(target)metal_target_release(target);
}
static VkResult metal_surface_refresh(struct MetalPresentation *target) {
    unsigned generation=0;
    ANativeWindow *window=scene_surface_snapshot(target->scene,&generation,&target->width,&target->height);
    if(!window)return VK_NOT_READY;
    if(target->surface && generation==target->generation && !__atomic_load_n(&target->dirty,__ATOMIC_ACQUIRE)){ANativeWindow_release(window);return VK_SUCCESS;}
    if(target->outstanding){ANativeWindow_release(window);return VK_NOT_READY;}
    pthread_mutex_lock(&vulkan_mutex);
    VkResult result=VK_SUCCESS;
    if(target->surface){result=VKD(vkQueueWaitIdle)(vulkan.queue);if(result==VK_SUCCESS)metal_target_clear(target);}
    if(result==VK_SUCCESS){
        PFN_vkCreateAndroidSurfaceKHR create=(PFN_vkCreateAndroidSurfaceKHR)vulkan.get_instance_proc(vulkan.instance,"vkCreateAndroidSurfaceKHR");
        VkAndroidSurfaceCreateInfoKHR info={.sType=VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,.window=window};
        result=create(vulkan.instance,&info,NULL,&target->surface);
        if(result==VK_SUCCESS){target->window=window;window=NULL;target->generation=generation;__atomic_store_n(&target->dirty,0,__ATOMIC_RELEASE);}
    }
    pthread_mutex_unlock(&vulkan_mutex);
    if(window)ANativeWindow_release(window);
    return result;
}
static VkResult metal_swapchain_create(struct MetalPresentation *target,struct MetalLayer *layer,const char **operation) {
    VkSurfaceCapabilitiesKHR capabilities;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR query=(PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)vulkan.get_instance_proc(vulkan.instance,"vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR formats=(PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)vulkan.get_instance_proc(vulkan.instance,"vkGetPhysicalDeviceSurfaceFormatsKHR");
    *operation="vkGetPhysicalDeviceSurfaceCapabilitiesKHR";
    VkResult result=query(vulkan.physical,target->surface,&capabilities); if (result!=VK_SUCCESS) return result;
    target->current_transform=capabilities.currentTransform;
    target->supported_transforms=capabilities.supportedTransforms;
    target->supported_usage=capabilities.supportedUsageFlags;
    VkSurfaceTransformFlagBitsKHR transform=capabilities.supportedTransforms&VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ?
        VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : capabilities.currentTransform;
    if(!(capabilities.supportedTransforms&transform) || ((uint32_t)transform&~255U)) {
        *operation="supported Surface transform";return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    VkFormat source_format=VK_FORMAT_UNDEFINED;
    for(unsigned i=0;i<COUNT(metal_formats);++i)if(metal_formats[i].metal==layer->pixel_format) {source_format=metal_formats[i].format;break;}
    PFN_vkGetPhysicalDeviceFormatProperties format_query=(PFN_vkGetPhysicalDeviceFormatProperties)vulkan.get_instance_proc(vulkan.instance,"vkGetPhysicalDeviceFormatProperties");
    VkFormatProperties source_properties={0};
    target->source_format=source_format;
    if(source_format!=VK_FORMAT_UNDEFINED)format_query(vulkan.physical,source_format,&source_properties);
    *operation="vkGetPhysicalDeviceSurfaceFormatsKHR";
    uint32_t count=0; result=formats(vulkan.physical,target->surface,&count,NULL);
    if(result!=VK_SUCCESS)return result;
    if(!count || count>256)return VK_ERROR_FORMAT_NOT_SUPPORTED;
    VkSurfaceFormatKHR available[256]; result=formats(vulkan.physical,target->surface,&count,available); if (result!=VK_SUCCESS) return result;
    VkSurfaceFormatKHR selected={VK_FORMAT_UNDEFINED,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    const VkFormat preferred[]={VK_FORMAT_B8G8R8A8_SRGB,VK_FORMAT_R8G8B8A8_SRGB,VK_FORMAT_B8G8R8A8_UNORM,VK_FORMAT_R8G8B8A8_UNORM};
    VkImageUsageFlags usage=0;
    for(unsigned method=0;method<2 && !usage;++method)for(unsigned choice=0;choice<COUNT(preferred) && !usage;++choice) {
        if(!method && (choice>=2 || source_format!=preferred[choice] || transform!=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR || !(source_properties.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_SRC_BIT)))continue;
        for(unsigned i=0;i<count;++i)if(available[i].colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
                (available[i].format==preferred[choice] || available[i].format==VK_FORMAT_UNDEFINED)) {
            VkFormatProperties properties;format_query(vulkan.physical,preferred[choice],&properties);
            VkImageUsageFlags required=method ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            VkFormatFeatureFlags feature=method ? VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT : VK_FORMAT_FEATURE_BLIT_DST_BIT;
            if((capabilities.supportedUsageFlags&required) && (properties.optimalTilingFeatures&feature)) {
                selected=(VkSurfaceFormatKHR){preferred[choice],available[i].colorSpace};usage=required;break;
            }
        }
    }
    *operation="supported swapchain format/usage";
    if(!usage)return VK_ERROR_FORMAT_NOT_SUPPORTED;
    VkExtent2D extent=capabilities.currentExtent;
    if (extent.width==UINT32_MAX) {
        extent=(VkExtent2D){(uint32_t)target->width,(uint32_t)target->height};
        if (extent.width<capabilities.minImageExtent.width) extent.width=capabilities.minImageExtent.width;
        if (extent.width>capabilities.maxImageExtent.width) extent.width=capabilities.maxImageExtent.width;
        if (extent.height<capabilities.minImageExtent.height) extent.height=capabilities.minImageExtent.height;
        if (extent.height>capabilities.maxImageExtent.height) extent.height=capabilities.maxImageExtent.height;
    }
    uint32_t image_count=capabilities.minImageCount;
    if(image_count<UINT32_MAX)++image_count;
    if (capabilities.maxImageCount && image_count>capabilities.maxImageCount) image_count=capabilities.maxImageCount;
    VkCompositeAlphaFlagBitsKHR alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(capabilities.supportedCompositeAlpha&alpha)) alpha=(VkCompositeAlphaFlagBitsKHR)(capabilities.supportedCompositeAlpha&(~capabilities.supportedCompositeAlpha+1));
     
    VkSwapchainCreateInfoKHR info={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,.surface=target->surface,.minImageCount=image_count,
        .imageFormat=selected.format,.imageColorSpace=selected.colorSpace,.imageExtent=extent,.imageArrayLayers=1,.imageUsage=usage,
        .imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,.preTransform=transform,.compositeAlpha=alpha,.presentMode=VK_PRESENT_MODE_FIFO_KHR,.clipped=VK_TRUE};
    /* Publish the swapchain only after all synchronization objects are allocated. */
    VkSwapchainKHR swapchain=VK_NULL_HANDLE;
    VkFence acquire_fence=VK_NULL_HANDLE;
    VkImage *images=NULL;
    VkSemaphore *finished=NULL;
    unsigned *presented=NULL;
    struct MetalTexture **backings=NULL;
    struct MetalPresentationRenderer renderer={0};
    unsigned created_semaphores=0;
    *operation="vkCreateSwapchainKHR";
    result=VKD(vkCreateSwapchainKHR)(vulkan.device,&info,NULL,&swapchain);
    if (result!=VK_SUCCESS) return result;
    *operation="vkGetSwapchainImagesKHR";
    /* Use the returned image count when allocating per-image resources. */
    for(unsigned attempt=0;attempt<4;++attempt) {
        count=0;result=VKD(vkGetSwapchainImagesKHR)(vulkan.device,swapchain,&count,NULL);
        if(result!=VK_SUCCESS || !count) { if(result==VK_SUCCESS)result=VK_ERROR_INITIALIZATION_FAILED;goto failed; }
        free(images);images=calloc(count,sizeof(*images));
        if(!images) {result=VK_ERROR_OUT_OF_HOST_MEMORY;goto failed;}
        result=VKD(vkGetSwapchainImagesKHR)(vulkan.device,swapchain,&count,images);
        if(result!=VK_INCOMPLETE)break;
    }
    if(result!=VK_SUCCESS || !count) {if(result==VK_SUCCESS)result=VK_ERROR_INITIALIZATION_FAILED;goto failed;}
    *operation="swapchain image storage";
    finished=calloc(count,sizeof(*finished));presented=calloc(count,sizeof(*presented));backings=calloc(count,sizeof(*backings));
    if(!finished || !presented || !backings) {result=VK_ERROR_OUT_OF_HOST_MEMORY;goto failed;}
    VkFenceCreateInfo fence={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    *operation="vkCreateFence acquisition";
    result=VKD(vkCreateFence)(vulkan.device,&fence,NULL,&acquire_fence); if (result!=VK_SUCCESS) { acquire_fence=VK_NULL_HANDLE; goto failed; }
    VkSemaphoreCreateInfo semaphore={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    *operation="vkCreateSemaphore presentation";
    for (;created_semaphores<count;++created_semaphores) {
        result=VKD(vkCreateSemaphore)(vulkan.device,&semaphore,NULL,&finished[created_semaphores]);
        if (result!=VK_SUCCESS) goto failed;
    }
    if(usage==VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) {
        result=metal_presentation_renderer_create(&renderer,selected.format,images,count,extent,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,operation);
        if(result!=VK_SUCCESS)goto failed;
    }
    target->swapchain=swapchain; target->acquire_fence=acquire_fence;
    target->count=count; target->extent=extent; target->format=selected.format;
    target->source_format=source_format;target->source_pixel_format=layer->pixel_format;
    target->transform=transform;target->renderer=renderer;
    target->images=images;target->finished=finished;
    target->presented=presented;target->backings=backings;
    LOG("Vulkan Android swapchain ready: %ux%u format=%u images=%u surfaceTransform=0x%x preTransform=0x%x supported=0x%x",extent.width,extent.height,selected.format,count,capabilities.currentTransform,transform,capabilities.supportedTransforms);
    return VK_SUCCESS;
failed:
    metal_presentation_renderer_destroy(&renderer);
    for (unsigned i=0;i<created_semaphores;++i) VKD(vkDestroySemaphore)(vulkan.device,finished[i],NULL);
    if (acquire_fence) VKD(vkDestroyFence)(vulkan.device,acquire_fence,NULL);
    VKD(vkDestroySwapchainKHR)(vulkan.device,swapchain,NULL);
    free(images);free(finished);free(presented);free(backings);
    return result;
}
static Word metal_presentation_fail(struct MetalPresentation *target,const char *operation,VkResult result) {
    int report=result!=VK_NOT_READY && result!=VK_TIMEOUT && result!=VK_ERROR_OUT_OF_DATE_KHR && result!=VK_ERROR_SURFACE_LOST_KHR &&
        (target->last_failure!=result || !target->last_operation || strcmp(target->last_operation,operation));
    target->last_failure=result;target->last_operation=operation;
    char detail[384];
    if(report)snprintf(detail,sizeof(detail),"operation=%s result=%d swapchain_ready=%u format=%d source_format=%d supported_usage=0x%x supported_transforms=0x%x current_transform=0x%x",
        operation,result,target->swapchain!=VK_NULL_HANDLE,target->format,target->source_format,
        target->supported_usage,target->supported_transforms,target->current_transform);
    pthread_mutex_unlock(&target->mutex);
    metal_target_release(target);
    if(report)record_failure("Vulkan presentation unavailable",detail);
    return 0;
}
static Word metal_next_drawable(Word object,const char *selector) {
    if (!vulkan.available) return 0;
    metal_submission_boundary();
    struct MetalLayer *layer=metal_layer(object);
    if (!layer->device || layer->size.width<1 || layer->size.height<1 || layer->size.width>UINT32_MAX || layer->size.height>UINT32_MAX) return 0;
    Word scene=__atomic_load_n(&layer->geometry->render_host,__ATOMIC_ACQUIRE);
    if(!scene)scene=launch_host;
    if(!scene)return 0;
    struct MetalPresentation *target=metal_target_acquire(scene);
    if(!target)return 0;
    pthread_mutex_lock(&target->mutex);
    if(target->swapchain && layer->pixel_format!=target->source_pixel_format)__atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);
    const char *operation="refresh Android Surface";
    VkResult result=metal_surface_refresh(target);
    if (result==VK_SUCCESS && !target->swapchain) result=metal_swapchain_create(target,layer,&operation);
    uint32_t index=0;
    uint64_t diagnostic_acquire=render_diagnostic_clock();
    if(result==VK_SUCCESS){operation="vkResetFences acquisition";result=VKD(vkResetFences)(vulkan.device,1,&target->acquire_fence);}
    if(result==VK_SUCCESS){operation="vkAcquireNextImageKHR";result=STARTUP_STALL_CALL("Swapchain acquire",target->swapchain,VKD(vkAcquireNextImageKHR)(vulkan.device,target->swapchain,1000000000ULL,VK_NULL_HANDLE,target->acquire_fence,&index));}
    if (result==VK_SUBOPTIMAL_KHR) result=VK_SUCCESS;
    int acquired=result==VK_SUCCESS;
    /* Acquisition owns the image and guarantees its prior present semaphore was consumed. */
    if(result==VK_SUCCESS){operation="vkWaitForFences acquisition";result=STARTUP_STALL_CALL("Swapchain acquire fence",index,VKD(vkWaitForFences)(vulkan.device,1,&target->acquire_fence,VK_TRUE,UINT64_MAX));}
    render_diagnostic_cost(6,diagnostic_acquire);
    if (result!=VK_SUCCESS) {
        if (acquired || result==VK_ERROR_OUT_OF_DATE_KHR || result==VK_ERROR_SURFACE_LOST_KHR) __atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);
        return metal_presentation_fail(target,operation,result);
    }
    if(index>=target->count) {__atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);return metal_presentation_fail(target,"swapchain image index",VK_ERROR_INITIALIZATION_FAILED);}
    struct MetalTexture *backing=target->backings[index];
    if (backing && (backing->width!=(Word)layer->size.width || backing->height!=(Word)layer->size.height || backing->format.metal!=layer->pixel_format)) {
        /* Drop the cache reference; drawables and commands retain their own references. */
        target->backings[index]=NULL;
        if(target->renderer.sources)target->renderer.sources[index]=VK_NULL_HANDLE;
        metal_object_release((Word)backing);backing=NULL;
    }
    if (!backing) {
        struct MetalDescriptor *description=(void *)metal_descriptor_create(MD_TEXTURE);
        metal_property_assign(description,"pixelFormat",layer->pixel_format);
        metal_property_assign(description,"width",(Word)layer->size.width); metal_property_assign(description,"height",(Word)layer->size.height);
        metal_property_assign(description,"resourceOptions",0x20); metal_property_assign(description,"usage",5);
        backing=(void *)metal_texture_new(layer->device,"Vulkan drawable backing",description); metal_object_release((Word)description);
        target->backings[index]=backing;
    }
    if(!backing) {__atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);return metal_presentation_fail(target,"drawable backing texture",metal_texture_creation_result);}
    struct MetalDrawable *drawable=calloc(1,sizeof(*drawable));
    if(!drawable) {__atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);return metal_presentation_fail(target,"drawable allocation",VK_ERROR_OUT_OF_HOST_MEMORY);}
    *drawable=(struct MetalDrawable){.isa=external_class("_OBJC_CLASS_$_I2AMetalDrawable"),.texture=(void *)metal_object_retain((Word)backing),.index=index,.destination=target,.identifier=__atomic_add_fetch(&drawable_identifier,1,__ATOMIC_RELAXED),.layer=metal_object_retain(object)};
    metal_lifetime_init((Word)drawable,__builtin_offsetof(struct MetalDrawable,lifetime),metal_drawable_destroy);
    ++target->outstanding;
    target->last_failure=VK_SUCCESS;target->last_operation=NULL;
    pthread_mutex_unlock(&target->mutex); return metal_object_autorelease((Word)drawable);
}
static Word metal_drawable_texture(struct MetalDrawable *drawable) { return (Word)drawable->texture; }
static Word metal_drawable_id(struct MetalDrawable *drawable) { return drawable->identifier; }
static Word metal_drawable_layer(struct MetalDrawable *drawable) { return drawable->layer; }
static void metal_command_present(struct MetalCommand *command,const char *selector,struct MetalDrawable *drawable) {
    if (!drawable || drawable->isa!=external_class("_OBJC_CLASS_$_I2AMetalDrawable"))
        stop("Invalid drawable or presentation command state",selector);
    pthread_mutex_lock(&command->mutex);
    int invalid=command->drawable || metal_command_status(&command->object)>=2 ||
        __atomic_exchange_n(&drawable->scheduled,1,__ATOMIC_ACQ_REL);
    if (!invalid) command->drawable=(void *)metal_object_retain((Word)drawable);
    pthread_mutex_unlock(&command->mutex);
    if (invalid) stop("Invalid drawable or presentation command state",selector);
    metal_submission_arm(command);
}
static void metal_command_record_presentation(struct MetalCommand *command) {
    struct MetalDrawable *drawable=command->drawable;
    if (!drawable) return;
    struct MetalPresentation *target=drawable->destination;
    /* Record presentation after all encoders so later writes are included. */
    struct MetalTexture *texture=drawable->texture;
    struct MetalCommandTexture *use=metal_command_texture(command,texture);
    use->layout_used=1;
    int rendered=target->renderer.pipeline!=VK_NULL_HANDLE;
    pthread_mutex_lock(&command->pool_owner->mutex);
    VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.srcAccessMask=metal_image_access(use->layout),
        .dstAccessMask=rendered ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_TRANSFER_READ_BIT,.oldLayout=use->layout,
        .newLayout=rendered ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=texture->image,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    VKD(vkCmdPipelineBarrier)(command->command,metal_image_stages(use->layout),rendered ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    barrier.srcAccessMask=0;barrier.dstAccessMask=rendered ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_TRANSFER_WRITE_BIT;barrier.image=target->images[drawable->index];
    barrier.oldLayout=__atomic_load_n(&target->presented[drawable->index],__ATOMIC_ACQUIRE) ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout=rendered ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    VKD(vkCmdPipelineBarrier)(command->command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,rendered ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    if(rendered)metal_presentation_renderer_record(&target->renderer,command,texture,drawable->index,target->extent,target->format,target->transform);
    else if (texture->format.format==target->format && texture->width==target->extent.width &&
        texture->height==target->extent.height && target->transform==VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        VkImageCopy copy={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
            .extent={target->extent.width,target->extent.height,1}};
        VKD(vkCmdCopyImage)(command->command,texture->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,barrier.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
    }
    else {
        VkImageBlit blit={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.srcOffsets={{0,0,0},{(int32_t)texture->width,(int32_t)texture->height,1}},
            .dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.dstOffsets={{0,0,0},{(int32_t)target->extent.width,(int32_t)target->extent.height,1}}};
        VKD(vkCmdBlitImage)(command->command,texture->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,barrier.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
    }
    if (!rendered) {
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=0;barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VKD(vkCmdPipelineBarrier)(command->command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,NULL,0,NULL,1,&barrier);
    }
    pthread_mutex_unlock(&command->pool_owner->mutex);
    use->layout=rendered ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    ++command->recorded_operations;
}
static VkSemaphore metal_drawable_signal(struct MetalCommand *command) { return command->drawable ? command->drawable->destination->finished[command->drawable->index] : VK_NULL_HANDLE; }
static VkResult metal_drawable_present(struct MetalCommand *command) {
    struct MetalDrawable *drawable=command->drawable; if (!drawable) return VK_SUCCESS;
    struct MetalPresentation *target=drawable->destination;
    VkSemaphore signal=metal_drawable_signal(command);
    VkPresentInfoKHR info={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,.pWaitSemaphores=&signal,
        .swapchainCount=1,.pSwapchains=&target->swapchain,.pImageIndices=&drawable->index};
    uint64_t diagnostic_present=render_diagnostic_clock();
    VkResult result=STARTUP_STALL_CALL("Swapchain present",drawable->index,VKD(vkQueuePresentKHR)(vulkan.queue,&info));
     
    if (result==VK_ERROR_OUT_OF_DATE_KHR || result==VK_ERROR_SURFACE_LOST_KHR) __atomic_store_n(&target->dirty,1,__ATOMIC_RELEASE);
    render_diagnostic_cost(5,diagnostic_present);
    if (result==VK_SUCCESS || result==VK_SUBOPTIMAL_KHR) metal_diagnostic_present();
    drawable->result=result;
    drawable->presented=1; __atomic_store_n(&target->presented[drawable->index],1,__ATOMIC_RELEASE);
#if I2A_DEVELOPMENT
    static unsigned logged;
    if (__atomic_fetch_add(&logged,1,__ATOMIC_RELAXED)<16) LOG("Vulkan drawable queued for presentation: id=%lu result=%d",drawable->identifier,result);
    static uint64_t interval_start; static unsigned frames;
    struct timespec time; clock_gettime(CLOCK_MONOTONIC,&time);
    uint64_t now=(uint64_t)time.tv_sec*1000000000ULL+(uint64_t)time.tv_nsec;
    if (!interval_start) interval_start=now;
    ++frames;
    if (now-interval_start>=2000000000ULL) {
        LOG("Vulkan presentation rate: %.2f fps (%u frames in %.3fs)",frames*1e9/(double)(now-interval_start),frames,(now-interval_start)*1e-9);
        frames=0; interval_start=now;
    }
#endif
    return result;
}
static void metal_first_frame_deliver(void *context) {
    jobject host=scene_activity_for_host((Word)context);
    if(!host)return;
    JNIEnv *env=attached_environment("Guest application first frame"); jclass cls=(*env)->GetObjectClass(env,host);
    jmethodID method=(*env)->GetMethodID(env,cls,"firstFrameRendered","()V");
    (*env)->CallVoidMethod(env,host,method); (*env)->DeleteLocalRef(env,cls);
    LOG("Guest application first frame reached its Vulkan fence and presentation queue");
}
static void metal_first_frame_complete(struct MetalCommand *command) {
    struct MetalDrawable *drawable=command->drawable;
    if(!drawable || !drawable->presented || (drawable->result!=VK_SUCCESS && drawable->result!=VK_SUBOPTIMAL_KHR))return;
    struct MetalPresentation *target=drawable->destination;
    if(!__atomic_exchange_n(&target->first_frame_delivered,1,__ATOMIC_ACQ_REL))
        schedule_main_function(metal_first_frame_deliver,(void *)target->scene);
}
static void metal_drawable_complete(struct MetalCommand *command) {
    if (!command->drawable) return;
    struct MetalDrawable *drawable=command->drawable; command->drawable=NULL;
    metal_drawable_retire(drawable);
    metal_object_release((Word)drawable);
}
static Method metal_present_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver || class_receiver) return NULL;
    if (!strcmp(receiver,"_OBJC_CLASS_$_CAMetalLayer") && !strcmp(selector,"nextDrawable")) return (Method)metal_next_drawable;
    if (!strcmp(receiver,"_OBJC_CLASS_$_I2AMetalCommandBuffer") && !strcmp(selector,"presentDrawable:")) return (Method)metal_command_present;
    if (!strcmp(receiver,"_OBJC_CLASS_$_I2AMetalDrawable")) {
        if (!strcmp(selector,"texture")) return (Method)metal_drawable_texture;
        if (!strcmp(selector,"drawableID")) return (Method)metal_drawable_id;
        if (!strcmp(selector,"layer")) return (Method)metal_drawable_layer;
    }
    return NULL;
}
#undef VKD
