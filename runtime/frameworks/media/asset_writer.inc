struct MediaWriter {
    Word isa,url,file_type,error,input; jobject backend; unsigned status,session,finishing;
    struct MediaTime start,fragment_interval; struct MetalLifetime lifetime;
};
struct MediaWriterInput {
    Word isa,media_type,settings,writer; unsigned realtime,finished; struct MetalLifetime lifetime;
};
struct MediaWriterAdaptor { Word isa,input,pool; struct MetalLifetime lifetime; };
static void media_writer_destroy(Word value) {
    struct MediaWriter *writer=(void *)value;
    if(writer->backend){JNIEnv *env=attached_environment("AVAssetWriter release");jclass cls=(*env)->GetObjectClass(env,writer->backend);jmethodID cancel=(*env)->GetMethodID(env,cls,"cancel","()V");(*env)->CallVoidMethod(env,writer->backend,cancel);(*env)->DeleteLocalRef(env,cls);(*env)->DeleteGlobalRef(env,writer->backend);}
    metal_object_release(writer->input);metal_object_release(writer->url);metal_object_release(writer->file_type);metal_object_release(writer->error);free(writer);
}
static Word media_writer_allocate(Word cls) {
    struct MediaWriter *writer=calloc(1,sizeof(*writer));if(!writer)stop("Allocation failed","AVAssetWriter");
    writer->isa=cls;metal_lifetime_init((Word)writer,offsetof(struct MediaWriter,lifetime),media_writer_destroy);return (Word)writer;
}
static void media_writer_fail(struct MediaWriter *writer,const char *message) {
    writer->status=3;store_strong(&writer->error,unsupported_service_error("AVFoundationErrorDomain",-11800,message));
}
static Word media_writer_init(struct MediaWriter *writer,const char *selector,Word url,Word file_type,Word *error) {
    if(error)*error=0;
    if(!url || !url_is_file((void *)url) || !file_type){if(error)*error=unsupported_service_error("AVFoundationErrorDomain",-11838,"A file URL and supported movie container are required");metal_object_release((Word)writer);return 0;}
    const char *type=string_bytes(file_type,selector);
    if(strcmp(type,"com.apple.quicktime-movie") && strcmp(type,"public.mpeg-4")){if(error)*error=unsupported_service_error("AVFoundationErrorDomain",-11838,"Unsupported movie container");metal_object_release((Word)writer);return 0;}
    store_strong(&writer->url,url);store_strong(&writer->file_type,file_type);return (Word)writer;
}
static void media_input_destroy(Word value) { struct MediaWriterInput *input=(void *)value;destroy_weak(&input->writer);metal_object_release(input->media_type);if(input->settings)map_destroy((void *)input->settings);free(input); }
static Word media_input_create(Word cls,const char *selector,Word media_type,Word settings) {
    if(!media_type)return 0;
    struct MediaWriterInput *input=calloc(1,sizeof(*input));if(!input)stop("Allocation failed",selector);
    input->isa=cls;input->media_type=metal_object_retain(media_type);input->settings=settings ? map_copy((void *)settings,"copy") : 0;
    metal_lifetime_init((Word)input,offsetof(struct MediaWriterInput,lifetime),media_input_destroy);return metal_object_autorelease((Word)input);
}
static unsigned char media_writer_can_add(struct MediaWriter *writer,const char *selector,struct MediaWriterInput *input) {
    return writer && writer->status==0 && !writer->input && input && !input->writer && !strcmp(string_bytes(input->media_type,selector),"vide");
}
static void media_writer_add(struct MediaWriter *writer,const char *selector,struct MediaWriterInput *input) {
    if(!media_writer_can_add(writer,selector,input)){media_writer_fail(writer,"Unsupported media input or writer configuration");return;}
    store_strong(&writer->input,(Word)input);store_weak(&input->writer,(Word)writer);
}
static void media_writer_backend_status(struct MediaWriter *writer,JNIEnv *env,jclass cls) {
    writer->status=(*env)->CallIntMethod(env,writer->backend,(*env)->GetMethodID(env,cls,"status","()I"));
    if(writer->status==3){jstring message=(*env)->CallObjectMethod(env,writer->backend,(*env)->GetMethodID(env,cls,"error","()Ljava/lang/String;"));
        const char *text=message ? (*env)->GetStringUTFChars(env,message,NULL) : NULL;media_writer_fail(writer,text ? text : "Video encoder failed");if(text)(*env)->ReleaseStringUTFChars(env,message,text);if(message)(*env)->DeleteLocalRef(env,message);}
}
static unsigned char media_writer_start(struct MediaWriter *writer,const char *selector) {
    if(writer->status!=0 || !writer->input)return 0;
    struct MediaWriterInput *input=(void *)writer->input;
    Word codec=media_dict_value(input->settings,"AVVideoCodecKey");
    if(!codec || strcmp(string_bytes(codec,selector),"avc1")){media_writer_fail(writer,"Only H.264 video encoding is available");return 0;}
    int64_t width=media_dict_integer(input->settings,"AVVideoWidthKey",0),height=media_dict_integer(input->settings,"AVVideoHeightKey",0);
    Word compression=media_dict_value(input->settings,"AVVideoCompressionPropertiesKey");
    int64_t bitrate=media_dict_integer(compression,"AVVideoAverageBitRateKey",4000000);
    int64_t frame_rate=media_dict_integer(compression,"AVVideoExpectedSourceFrameRateKey",30);
    if(width<=0 || width>16384 || height<=0 || height>16384 || bitrate<=0 || bitrate>INT32_MAX || frame_rate<=0 || frame_rate>INT32_MAX){media_writer_fail(writer,"Invalid video dimensions, bitrate or frame rate");return 0;}
    JNIEnv *env=attached_environment(selector);(*env)->PushLocalFrame(env,16);jclass host=host_class_local(env);
    jmethodID create=(*env)->GetMethodID(env,host,"createVideoWriter","(Ljava/lang/String;IIIIZ)Ljava/lang/Object;");
    jstring path=(*env)->NewStringUTF(env,string_bytes(url_path((void *)writer->url),selector));
    jobject backend=host_call_object(env,create,path,(jint)width,(jint)height,(jint)bitrate,(jint)frame_rate,(jboolean)!strcmp(string_bytes(writer->file_type,selector),"com.apple.quicktime-movie"));
    if((*env)->ExceptionCheck(env) || !backend){(*env)->ExceptionClear(env);(*env)->PopLocalFrame(env,NULL);media_writer_fail(writer,"Could not create video encoder");return 0;}
    writer->backend=(*env)->NewGlobalRef(env,backend);jclass cls=(*env)->GetObjectClass(env,backend);
    unsigned char result=(*env)->CallBooleanMethod(env,backend,(*env)->GetMethodID(env,cls,"start","()Z"));
    media_writer_backend_status(writer,env,cls);(*env)->PopLocalFrame(env,NULL);return result;
}
static void media_writer_session(struct MediaWriter *writer,const char *selector,struct MediaTime time) {
    if(writer->status!=1 || media_time_rank(time)!=1){media_writer_fail(writer,"Invalid recording session start time");return;}
    writer->start=time;writer->session=1;
}
static void media_writer_fragment(struct MediaWriter *writer,const char *selector,struct MediaTime time) { writer->fragment_interval=time; }
static Word media_writer_property(struct MediaWriter *writer,const char *selector) {
    if(!strcmp(selector,"status"))return writer->status;
    if(!strcmp(selector,"error"))return writer->error;
    if(!strcmp(selector,"outputURL"))return writer->url;
    return writer->file_type;
}
static unsigned char media_input_ready(struct MediaWriterInput *input) {
    Word held=load_weak_retained(&input->writer);struct MediaWriter *writer=(void *)held;
    if(!writer || writer->status!=1 || input->finished || writer->finishing || !writer->backend){metal_object_release(held);return 0;}
    JNIEnv *env=attached_environment("AVAssetWriter readiness");jclass cls=(*env)->GetObjectClass(env,writer->backend);
    unsigned char ready=(*env)->CallBooleanMethod(env,writer->backend,(*env)->GetMethodID(env,cls,"ready","()Z"));media_writer_backend_status(writer,env,cls);(*env)->DeleteLocalRef(env,cls);metal_object_release(held);return ready;
}
static void media_input_realtime(struct MediaWriterInput *input,const char *selector,unsigned char value) { input->realtime=value!=0; }
static void media_input_finished(struct MediaWriterInput *input) { input->finished=1; }
static Word media_input_property(struct MediaWriterInput *input,const char *selector) { return !strcmp(selector,"mediaType") ? input->media_type : !strcmp(selector,"outputSettings") ? input->settings : input->realtime; }
static void media_adaptor_destroy(Word value) { struct MediaWriterAdaptor *adaptor=(void *)value;metal_object_release(adaptor->input);metal_object_release(adaptor->pool);free(adaptor); }
static Word media_adaptor_create(Word cls,const char *selector,Word input,Word attributes) {
    if(!input)return 0;struct MediaPixelPool *pool=media_pool_create(attributes);if(!pool)return 0;
    struct MediaWriterAdaptor *adaptor=calloc(1,sizeof(*adaptor));if(!adaptor){metal_object_release((Word)pool);stop("Allocation failed",selector);}
    adaptor->isa=cls;adaptor->input=metal_object_retain(input);adaptor->pool=(Word)pool;metal_lifetime_init((Word)adaptor,offsetof(struct MediaWriterAdaptor,lifetime),media_adaptor_destroy);return metal_object_autorelease((Word)adaptor);
}
static Word media_adaptor_pool(struct MediaWriterAdaptor *adaptor) { struct MediaWriterInput *input=(void *)adaptor->input;struct MediaWriter *writer=(void *)input->writer;return writer && writer->status==1 ? adaptor->pool : 0; }
static unsigned char media_adaptor_append(struct MediaWriterAdaptor *adaptor,const char *selector,struct MediaPixelBuffer *pixel,struct MediaTime time) {
    struct MediaWriterInput *input=(void *)adaptor->input;Word held=load_weak_retained(&input->writer);struct MediaWriter *writer=(void *)held;
    if(!writer || !writer->session || !pixel || !media_input_ready(input)){metal_object_release(held);return 0;}
    struct MediaTime relative=media_time_subtract(time,writer->start);double seconds=media_time_double(relative);
    if(!isfinite(seconds) || seconds<0 || (long double)seconds*1000000.0L>INT64_MAX){metal_object_release(held);return 0;}
    JNIEnv *env=attached_environment(selector);(*env)->PushLocalFrame(env,8);jclass cls=(*env)->GetObjectClass(env,writer->backend);
    jobject bytes=(*env)->NewDirectByteBuffer(env,pixel->bytes,pixel->height*pixel->stride);
    jmethodID append=(*env)->GetMethodID(env,cls,"append","(Ljava/nio/ByteBuffer;IIIZJ)Z");
    unsigned char result=(*env)->CallBooleanMethod(env,writer->backend,append,bytes,(jint)pixel->width,(jint)pixel->height,(jint)pixel->stride,(jboolean)(pixel->format==0x42475241U),(jlong)llround(seconds*1000000));
    media_writer_backend_status(writer,env,cls);(*env)->PopLocalFrame(env,NULL);metal_object_release(held);return result;
}
static unsigned char media_writer_finish(struct MediaWriter *writer) {
    if(writer->status!=1 || !writer->backend)return 0;
    writer->finishing=1;JNIEnv *env=attached_environment("AVAssetWriter finish");jclass cls=(*env)->GetObjectClass(env,writer->backend);
    unsigned char result=(*env)->CallBooleanMethod(env,writer->backend,(*env)->GetMethodID(env,cls,"finish","()Z"));media_writer_backend_status(writer,env,cls);(*env)->DeleteLocalRef(env,cls);return result;
}
static void media_writer_cancel(struct MediaWriter *writer) {
    if(writer->status==2 || writer->status==4)return;
    if(writer->backend){JNIEnv *env=attached_environment("AVAssetWriter cancel");jclass cls=(*env)->GetObjectClass(env,writer->backend);(*env)->CallVoidMethod(env,writer->backend,(*env)->GetMethodID(env,cls,"cancel","()V"));(*env)->DeleteLocalRef(env,cls);}writer->status=4;
}
struct MediaFinish { Word writer,block; };
static void media_finish_deliver(void *context) {
    struct MediaFinish *work=context;Word pool=pool_push();GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){media_writer_finish((void *)work->writer);struct Block_layout *block=(void *)work->block;if(block)((void (*)(void *))block->invoke)(block);}
    active_guest_call_boundary=call.previous;metal_object_release(work->writer);if(work->block)_Block_release((void *)work->block);free(work);pool_pop(pool);if(failed)propagate_guest_failure();
}
static void media_writer_finish_async(struct MediaWriter *writer,const char *selector,Word block) {
    void *(*global)(long,unsigned long)=dispatch_export("dispatch_get_global_queue");void (*enqueue)(void *,void *,void (*)(void *))=dispatch_export("dispatch_async_f");
    struct MediaFinish *work=calloc(1,sizeof(*work));if(!work)stop("Allocation failed",selector);work->writer=metal_object_retain((Word)writer);work->block=block ? (Word)_Block_copy((void *)block) : 0;enqueue(global(0,0),work,media_finish_deliver);
}
static Method media_writer_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver)return NULL;
    if(!strcmp(receiver,"_OBJC_CLASS_$_AVAssetWriter") && !class_receiver){
        if(!strcmp(selector,"initWithURL:fileType:error:"))return (Method)media_writer_init;
        if(!strcmp(selector,"canAddInput:"))return (Method)media_writer_can_add;
        if(!strcmp(selector,"addInput:"))return (Method)media_writer_add;
        if(!strcmp(selector,"startWriting"))return (Method)media_writer_start;
        if(!strcmp(selector,"startSessionAtSourceTime:"))return (Method)media_writer_session;
        if(!strcmp(selector,"setMovieFragmentInterval:"))return (Method)media_writer_fragment;
        if(!strcmp(selector,"finishWriting"))return (Method)media_writer_finish;
        if(!strcmp(selector,"finishWritingWithCompletionHandler:"))return (Method)media_writer_finish_async;
        if(!strcmp(selector,"cancelWriting"))return (Method)media_writer_cancel;
        if(!strcmp(selector,"status") || !strcmp(selector,"error") || !strcmp(selector,"outputURL") || !strcmp(selector,"outputFileType"))return (Method)media_writer_property;
    }
    if(!strcmp(receiver,"_OBJC_CLASS_$_AVAssetWriterInput")){
        if(class_receiver && !strcmp(selector,"assetWriterInputWithMediaType:outputSettings:"))return (Method)media_input_create;
        if(!class_receiver){if(!strcmp(selector,"isReadyForMoreMediaData"))return (Method)media_input_ready;if(!strcmp(selector,"setExpectsMediaDataInRealTime:"))return (Method)media_input_realtime;if(!strcmp(selector,"markAsFinished"))return (Method)media_input_finished;
            if(!strcmp(selector,"mediaType") || !strcmp(selector,"outputSettings") || !strcmp(selector,"expectsMediaDataInRealTime"))return (Method)media_input_property;}
    }
    if(!strcmp(receiver,"_OBJC_CLASS_$_AVAssetWriterInputPixelBufferAdaptor")){
        if(class_receiver && !strcmp(selector,"assetWriterInputPixelBufferAdaptorWithAssetWriterInput:sourcePixelBufferAttributes:"))return (Method)media_adaptor_create;
        if(!class_receiver && !strcmp(selector,"pixelBufferPool"))return (Method)media_adaptor_pool;
        if(!class_receiver && !strcmp(selector,"appendPixelBuffer:withPresentationTime:"))return (Method)media_adaptor_append;
    }
    return NULL;
}
