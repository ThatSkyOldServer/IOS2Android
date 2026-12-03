struct MediaAsset { Word isa,url,options; struct MetalLifetime lifetime; };
struct MediaImageGenerator { Word isa,asset,aperture; unsigned transform; struct MetalLifetime lifetime; };
static void media_asset_destroy(Word value) {
    struct MediaAsset *asset=(void *)value;metal_object_release(asset->url);metal_object_release(asset->options);free(asset);
}
static void media_generator_destroy(Word value) {
    struct MediaImageGenerator *generator=(void *)value;metal_object_release(generator->asset);metal_object_release(generator->aperture);free(generator);
}
static Word media_image_allocate(Word cls,int generator) {
    size_t size=generator ? sizeof(struct MediaImageGenerator) : sizeof(struct MediaAsset);
    Word object=(Word)calloc(1,size);if(!object)stop("Allocation failed","AVAsset image");*(Word *)object=cls;
    metal_lifetime_init(object,generator ? offsetof(struct MediaImageGenerator,lifetime) : offsetof(struct MediaAsset,lifetime),generator ? media_generator_destroy : media_asset_destroy);return object;
}
static Word media_asset_init(struct MediaAsset *asset,const char *selector,Word url,Word options) {
    if(!url || !url_is_file((void *)url)){metal_object_release((Word)asset);return 0;}
    store_strong(&asset->url,url);if(options)asset->options=map_copy((void *)options,"copy");return (Word)asset;
}
static Word media_generator_init(struct MediaImageGenerator *generator,const char *selector,Word asset) {
    if(!asset || read_word(asset)!=external_class("_OBJC_CLASS_$_AVURLAsset")){metal_object_release((Word)generator);return 0;}
    store_strong(&generator->asset,asset);return (Word)generator;
}
static void media_generator_transform(struct MediaImageGenerator *generator,const char *selector,unsigned char transform) { generator->transform=transform!=0; }
static void media_generator_aperture(struct MediaImageGenerator *generator,const char *selector,Word mode) { store_strong(&generator->aperture,mode); }
static Word media_generator_copy(struct MediaImageGenerator *generator,const char *selector,struct MediaTime time,struct MediaTime *actual,Word *error) {
    if(error)*error=0;if(actual)*actual=(struct MediaTime){0};
    double seconds=media_time_double(time);
    if(!generator->asset || !isfinite(seconds) || seconds<0 || (long double)seconds*1000000.0L>INT64_MAX ||
       (generator->aperture && strcmp(string_bytes(generator->aperture,selector),"encodedPixels")))goto failed;
    struct MediaAsset *asset=(void *)generator->asset;JNIEnv *env=attached_environment(selector);(*env)->PushLocalFrame(env,16);
    jclass cls=host_class_local(env);jmethodID method=(*env)->GetMethodID(env,cls,"videoThumbnail","(Ljava/lang/String;JZ)[Ljava/lang/Object;");
    jstring path=(*env)->NewStringUTF(env,string_bytes(url_path((void *)asset->url),selector));
    jobjectArray result=host_call_object(env,method,path,(jlong)llround(seconds*1000000),(jboolean)generator->transform);
    Word image=0;
    if(!(*env)->ExceptionCheck(env) && result){
        jbyteArray bytes=(*env)->GetObjectArrayElement(env,result,0);jlongArray stamp=(*env)->GetObjectArrayElement(env,result,1);
        if(bytes && stamp){jsize size=(*env)->GetArrayLength(env,bytes);jbyte *content=(*env)->GetByteArrayElements(env,bytes,NULL);
            if(content){Word data=data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"dataWithBytes:length:",content,size);(*env)->ReleaseByteArrayElements(env,bytes,content,JNI_ABORT);image=image_from_data(external_class("_OBJC_CLASS_$_UIImage"),selector,(void *)data);}
            if(actual && image){jlong value;(*env)->GetLongArrayRegion(env,stamp,0,1,&value);*actual=media_time_make(value,1000000);}
        }
    }
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);image=0;}
    (*env)->PopLocalFrame(env,NULL);if(image)return image;
failed:
    if(error)*error=unsupported_service_error("AVFoundationErrorDomain",-11832,"Could not decode the requested video frame");return 0;
}
static Method media_image_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver || class_receiver)return NULL;
    if(!strcmp(receiver,"_OBJC_CLASS_$_AVURLAsset") && !strcmp(selector,"initWithURL:options:"))return (Method)media_asset_init;
    if(!strcmp(receiver,"_OBJC_CLASS_$_AVAssetImageGenerator")){
        if(!strcmp(selector,"initWithAsset:"))return (Method)media_generator_init;
        if(!strcmp(selector,"setAppliesPreferredTrackTransform:"))return (Method)media_generator_transform;
        if(!strcmp(selector,"setApertureMode:"))return (Method)media_generator_aperture;
        if(!strcmp(selector,"copyCGImageAtTime:actualTime:error:"))return (Method)media_generator_copy;
    }
    return NULL;
}
