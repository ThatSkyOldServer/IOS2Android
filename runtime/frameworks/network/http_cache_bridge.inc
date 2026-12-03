/* Run cache operations between serialized delegate decisions on the transport worker. */
static Word connection_response_cache(struct ConnectionState *state) {
    if(!state->cache_configured){state->cache=dictionary_reference(response_cache_shared(external_class("_OBJC_CLASS_$_NSURLCache"),"HTTP cache"),"retain");state->cache_configured=1;}
    return state->cache;
}
JNIEXPORT jobjectArray JNICALL HOST_JNI(HttpTransport_cachedResponse)(JNIEnv *env,jclass cls,jlong token,jobjectArray fields) {
    struct ConnectionState *state=(void *)token;
    if(!connection_response_cache(state))return NULL;
    Word old=state->cache_request;state->cache_request=request_copy((void *)state->request,"copy");metal_object_release(old);
    Word headers=http_headers(env,fields);request_set_headers((void *)state->cache_request,"HTTP cache key",headers);metal_object_release(headers);
    old=state->cache_candidate;state->cache_candidate=0;metal_object_release(old);state->cache_stored=0;
    state->cache_candidate=response_cache_get_owned(state->cache,"HTTP cache",state->cache_request,&state->cache_stored);
    if(!state->cache_candidate)return NULL;
    struct CachedResponse *cached=(void *)state->cache_candidate;struct HttpResponse *response=(void *)cached->response;
    struct GuestMap *map=(void *)response->headers;
    jclass strings=(*env)->FindClass(env,"java/lang/String");jobjectArray result=(*env)->NewObjectArray(env,(jsize)(6+(map ? map->count*2 : 0)),strings,NULL);(*env)->DeleteLocalRef(env,strings);
    char status[32],length[32],stored[48];snprintf(status,sizeof(status),"%ld",response->status);snprintf(length,sizeof(length),"%ld",response->length);snprintf(stored,sizeof(stored),"%.0f",state->cache_stored);
    Word values[]={url_absolute((void *)response->url,"HTTP cache"),copy_string(status),copy_string(length),response->mime,response->encoding,copy_string(stored)};
    for(size_t i=0;i<6+(map ? map->count*2 : 0);++i){Word value=i<6 ? values[i] : i%2 ? map->entries[(i-6)/2].value : map->entries[(i-6)/2].key;jstring string=http_java_string(env,value);(*env)->SetObjectArrayElement(env,result,(jsize)i,string);if(string)(*env)->DeleteLocalRef(env,string);}
    return result;
}
JNIEXPORT jbyteArray JNICALL HOST_JNI(HttpTransport_cachedBody)(JNIEnv *env,jclass cls,jlong token) {
    struct ConnectionState *state=(void *)token;if(!state->cache_candidate)return NULL;
    struct DataView bytes=data_view(((struct CachedResponse *)state->cache_candidate)->data,"Cached body");if(bytes.length>INT32_MAX)return NULL;
    jbyteArray result=(*env)->NewByteArray(env,(jsize)bytes.length);if(result && bytes.length)(*env)->SetByteArrayRegion(env,result,0,(jsize)bytes.length,(const jbyte *)bytes.bytes);return result;
}
JNIEXPORT jlong JNICALL HOST_JNI(HttpTransport_cacheLimit)(JNIEnv *env,jclass cls,jlong token) {
    struct ConnectionState *state=(void *)token;if(!state->cache)return 0;struct ResponseCache *c=response_cache(state->cache);
    pthread_mutex_lock(&c->mutex);size_t limit=c->memory_capacity>c->disk_capacity ? c->memory_capacity : c->disk_capacity;pthread_mutex_unlock(&c->mutex);
    return (jlong)(limit>32*1024*1024 ? 32*1024*1024 : limit);
}
static int session_http_cache(Word,Word,double);
JNIEXPORT jint JNICALL HOST_JNI(HttpTransport_storeResponse)(JNIEnv *env,jclass cls,jlong token,jbyteArray bytes,jlong stored) {
    struct ConnectionState *state=(void *)token;if(!state->cache || !state->cache_request || !state->response || !bytes)return 1;
    jsize size=(*env)->GetArrayLength(env,bytes);jbyte *buffer=(*env)->GetByteArrayElements(env,bytes,NULL);if(!buffer)return 1;
    Word data=owned_data_bytes(external_class("_OBJC_CLASS_$_NSData"),"HTTP cached bytes",buffer,(size_t)size);(*env)->ReleaseByteArrayElements(env,bytes,buffer,JNI_ABORT);
    Word cached=cached_response_init(host_allocate(external_class("_OBJC_CLASS_$_NSCachedURLResponse")),"HTTP cache",state->response,data,0,0);
    int decision=1;
    if(state->session_task)decision=session_http_cache(state->session_task,cached,(double)stored);
    else{
        Method filter=find_implementation(state->delegate,"connection:willCacheResponse:");Word accepted=filter ? filter(state->delegate,"connection:willCacheResponse:",state->object,cached,0,0) : cached;
        if(accepted)response_cache_store_at(state->cache,"HTTP cache",accepted,state->cache_request,(double)stored);
        else response_cache_remove(state->cache,"HTTP cache veto",state->cache_request);
    }
    metal_object_release(cached);metal_object_release(data);return decision;
}
JNIEXPORT void JNICALL HOST_JNI(HttpTransport_removeCachedResponse)(JNIEnv *env,jclass cls,jlong token) {
    struct ConnectionState *state=(void *)token;if(state->cache && state->cache_request)response_cache_remove(state->cache,"HTTP cache invalidation",state->cache_request);
}
JNIEXPORT void JNICALL HOST_JNI(HttpTransport_invalidateCache)(JNIEnv *env,jclass cls,jlong token) {
    struct ConnectionState *state=(void *)token;
    Word cache=connection_response_cache(state);
    if(cache && state->request)response_cache_remove_url(cache,((struct Request *)state->request)->url);
}
