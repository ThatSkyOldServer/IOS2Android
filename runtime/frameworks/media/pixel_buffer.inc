/* Pixel buffers retain their Metal image; synchronize only on explicit CPU access. */
struct MediaTextureConversion;
static void media_conversion_cache_destroy(struct MediaTextureConversion *);
struct MediaPixelBuffer {
    Word isa; size_t width,height,stride; uint32_t format; unsigned locks,write_locks;
    unsigned char *bytes; struct MetalTexture *texture; pthread_mutex_t mutex,conversion_mutex; unsigned dirty;
    Word attachments; struct MediaTextureConversion *conversions; struct MetalLifetime lifetime;
};
struct MediaPixelPool { Word isa; size_t width,height; uint32_t format; struct MetalLifetime lifetime; };
struct MediaTextureCache { Word isa,device; struct MetalLifetime lifetime; };
struct MediaTexture { Word isa; struct MediaPixelBuffer *pixel; struct MetalLifetime lifetime; };
static void media_pixel_destroy(Word value) {
    struct MediaPixelBuffer *pixel=(void *)value;
    media_conversion_cache_destroy(pixel->conversions);
    metal_object_release((Word)pixel->texture);if(pixel->attachments)map_destroy((void *)pixel->attachments);
    pthread_mutex_destroy(&pixel->mutex);pthread_mutex_destroy(&pixel->conversion_mutex);free(pixel->bytes);free(pixel);
}
static void media_simple_destroy(Word value) { free((void *)value); }
static struct MediaPixelBuffer *media_pixel_create(size_t width,size_t height,uint32_t format) {
    if (!width || !height || width>SIZE_MAX/4 || height>SIZE_MAX/(width*4) ||
        (format!=0x42475241U && format!=0x52474241U)) return NULL;
    struct MediaPixelBuffer *pixel=calloc(1,sizeof(*pixel));if(!pixel)return NULL;
    pixel->bytes=calloc(height,width*4);if(!pixel->bytes){free(pixel);return NULL;}
    pixel->isa=external_class("_OBJC_CLASS_$_I2APixelBuffer");pixel->width=width;pixel->height=height;pixel->stride=width*4;pixel->format=format;
    pthread_mutex_init(&pixel->mutex,NULL);pthread_mutex_init(&pixel->conversion_mutex,NULL);metal_lifetime_init((Word)pixel,offsetof(struct MediaPixelBuffer,lifetime),media_pixel_destroy);return pixel;
}
static Word media_dict_value(Word dictionary,const char *key) { return dictionary ? map_get((void *)dictionary,"Media attributes",copy_string(key)) : 0; }
static int64_t media_dict_integer(Word dictionary,const char *key,int64_t fallback) {
    Word value=media_dict_value(dictionary,key);return value ? (int64_t)numeric_integer((void *)value) : fallback;
}
static struct MediaPixelPool *media_pool_create(Word attributes) {
    int64_t width=media_dict_integer(attributes,"Width",0),height=media_dict_integer(attributes,"Height",0),format=media_dict_integer(attributes,"PixelFormatType",0);
    if(width<=0 || height<=0 || width>INT32_MAX || height>INT32_MAX || (format!=0x42475241 && format!=0x52474241))return NULL;
    struct MediaPixelPool *pool=calloc(1,sizeof(*pool));if(!pool)return NULL;
    pool->isa=external_class("_OBJC_CLASS_$_I2APixelBufferPool");pool->width=width;pool->height=height;pool->format=format;
    metal_lifetime_init((Word)pool,offsetof(struct MediaPixelPool,lifetime),media_simple_destroy);return pool;
}
static int32_t media_pool_pixel(Word allocator,struct MediaPixelPool *pool,struct MediaPixelBuffer **out) {
    if(!out)return -6661;*out=NULL;if(allocator || !pool || pool->isa!=external_class("_OBJC_CLASS_$_I2APixelBufferPool"))return -6661;
    *out=media_pixel_create(pool->width,pool->height,pool->format);return *out ? 0 : -6662;
}
static int32_t media_pixel_lock(struct MediaPixelBuffer *pixel,uint64_t flags) {
    if(!pixel || pixel->isa!=external_class("_OBJC_CLASS_$_I2APixelBuffer") || flags&~1ULL)return -6661;
    pthread_mutex_lock(&pixel->mutex);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && !pixel->locks && pixel->texture)metal_texture_get_bytes_2d(pixel->texture,"CVPixelBufferLockBaseAddress",pixel->bytes,pixel->stride,(struct MetalRegion){0,0,0,pixel->width,pixel->height,1},0);
    if(!failed){++pixel->locks;if(!(flags&1))++pixel->write_locks;}
    active_guest_call_boundary=call.previous;pthread_mutex_unlock(&pixel->mutex);if(failed)propagate_guest_failure();return 0;
}
static int32_t media_pixel_unlock(struct MediaPixelBuffer *pixel,uint64_t flags) {
    if(!pixel || flags&~1ULL)return -6661;
    pthread_mutex_lock(&pixel->mutex);
    if(!pixel->locks || (!(flags&1) && !pixel->write_locks)){pthread_mutex_unlock(&pixel->mutex);return -6661;}
    --pixel->locks;if(!(flags&1)){--pixel->write_locks;pixel->dirty=1;}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && !pixel->locks && pixel->texture && pixel->dirty){metal_texture_replace_2d(pixel->texture,"CVPixelBufferUnlockBaseAddress",(struct MetalRegion){0,0,0,pixel->width,pixel->height,1},0,pixel->bytes,pixel->stride);pixel->dirty=0;}
    active_guest_call_boundary=call.previous;pthread_mutex_unlock(&pixel->mutex);if(failed)propagate_guest_failure();return 0;
}
static void *media_pixel_bytes(struct MediaPixelBuffer *pixel) { return pixel ? pixel->bytes : NULL; }
static size_t media_pixel_width(struct MediaPixelBuffer *pixel) { return pixel ? pixel->width : 0; }
static size_t media_pixel_height(struct MediaPixelBuffer *pixel) { return pixel ? pixel->height : 0; }
static size_t media_pixel_stride(struct MediaPixelBuffer *pixel) { return pixel ? pixel->stride : 0; }
static void media_buffer_attachment(struct MediaPixelBuffer *pixel,Word key,Word value,uint32_t mode) {
    if(!pixel || !key || !value || mode>1)return;
    pthread_mutex_lock(&pixel->mutex);
    if(!pixel->attachments)pixel->attachments=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary"));
    map_set((void *)pixel->attachments,"CVBufferSetAttachment",value,key);pthread_mutex_unlock(&pixel->mutex);
}
static int32_t media_texture_cache_create(Word allocator,Word attributes,Word device,Word texture_attributes,struct MediaTextureCache **out) {
    if(!out)return -6661;*out=NULL;if(allocator || device!=(Word)&metal_device)return -6661;
    struct MediaTextureCache *cache=calloc(1,sizeof(*cache));if(!cache)return -6662;
    cache->isa=external_class("_OBJC_CLASS_$_I2AMediaTextureCache");cache->device=device;metal_lifetime_init((Word)cache,offsetof(struct MediaTextureCache,lifetime),media_simple_destroy);*out=cache;return 0;
}
static void media_texture_destroy(Word value) { struct MediaTexture *texture=(void *)value;metal_object_release((Word)texture->pixel);free(texture); }
static int32_t media_texture_from_pixel(Word allocator,struct MediaTextureCache *cache,struct MediaPixelBuffer *pixel,Word attributes,Word format,size_t width,size_t height,size_t plane,struct MediaTexture **out) {
    if(!out)return -6661;*out=NULL;
    if(allocator || !cache || !pixel || width!=pixel->width || height!=pixel->height || plane ||
       format!=(pixel->format==0x42475241U ? 80U : 70U))return -6661;
    pthread_mutex_lock(&pixel->mutex);
    if(!pixel->texture){
        struct MetalDescriptor *descriptor=(void *)metal_descriptor_create(MD_TEXTURE);
        metal_property_assign(descriptor,"textureType",2);metal_property_assign(descriptor,"pixelFormat",format);
        metal_property_assign(descriptor,"width",width);metal_property_assign(descriptor,"height",height);
        metal_property_assign(descriptor,"depth",1);metal_property_assign(descriptor,"mipmapLevelCount",1);metal_property_assign(descriptor,"sampleCount",1);metal_property_assign(descriptor,"arrayLength",1);metal_property_assign(descriptor,"usage",5);
        pixel->texture=(void *)metal_texture_new(cache->device,"CVMetalTextureCacheCreateTextureFromImage",descriptor);metal_object_release((Word)descriptor);
    }
    pthread_mutex_unlock(&pixel->mutex);if(!pixel->texture)return -6683;
    struct MediaTexture *texture=calloc(1,sizeof(*texture));if(!texture)return -6662;
    texture->isa=external_class("_OBJC_CLASS_$_I2AMediaTexture");texture->pixel=(void *)metal_object_retain((Word)pixel);metal_lifetime_init((Word)texture,offsetof(struct MediaTexture,lifetime),media_texture_destroy);*out=texture;return 0;
}
static Word media_texture_get(struct MediaTexture *texture) { return texture ? (Word)texture->pixel->texture : 0; }
#include "texture_conversion.inc"
static int media_cf_reference(Word object,int retain) {
    if(!object)return 0;const char *name=host_symbol(read_word(object));
    if(!name || (strcmp(name,"_OBJC_CLASS_$_I2APixelBuffer") && strcmp(name,"_OBJC_CLASS_$_I2APixelBufferPool") && strcmp(name,"_OBJC_CLASS_$_I2AMediaTextureCache") && strcmp(name,"_OBJC_CLASS_$_I2AMediaTexture")))return 0;
    if(retain)metal_object_retain(object);else metal_object_release(object);return 1;
}
static Word media_pixel_export(const char *name) {
    if(!strcmp(name,"_CVPixelBufferPoolCreatePixelBuffer"))return (Word)media_pool_pixel;
    if(!strcmp(name,"_CVPixelBufferLockBaseAddress"))return (Word)media_pixel_lock;
    if(!strcmp(name,"_CVPixelBufferUnlockBaseAddress"))return (Word)media_pixel_unlock;
    if(!strcmp(name,"_CVPixelBufferGetBaseAddress"))return (Word)media_pixel_bytes;
    if(!strcmp(name,"_CVPixelBufferGetWidth"))return (Word)media_pixel_width;
    if(!strcmp(name,"_CVPixelBufferGetHeight"))return (Word)media_pixel_height;
    if(!strcmp(name,"_CVPixelBufferGetBytesPerRow"))return (Word)media_pixel_stride;
    if(!strcmp(name,"_CVPixelBufferRelease"))return (Word)metal_object_release;
    if(!strcmp(name,"_CVPixelBufferRetain"))return (Word)metal_object_retain;
    if(!strcmp(name,"_CVBufferSetAttachment"))return (Word)media_buffer_attachment;
    if(!strcmp(name,"_CVMetalTextureCacheCreate"))return (Word)media_texture_cache_create;
    if(!strcmp(name,"_CVMetalTextureCacheCreateTextureFromImage"))return (Word)media_texture_from_pixel;
    if(!strcmp(name,"_CVMetalTextureGetTexture"))return (Word)media_texture_get;
    return 0;
}
