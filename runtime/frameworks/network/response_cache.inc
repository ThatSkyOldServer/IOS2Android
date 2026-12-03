/* NSURLCache owns snapshots; HTTP policy is enforced by the transport. */
struct CachedResponse { Word isa,response,data,info,policy; };
struct ResponseCacheEntry { Word key,value;char *url;uint64_t hash;size_t memory,disk;double stored;struct ResponseCacheEntry *previous,*next; };
struct ResponseCache { Word object;size_t memory_capacity,disk_capacity,memory_used,disk_used;char *directory;pthread_mutex_t mutex;struct ResponseCacheEntry *first,*last,*retired; };
static Word shared_response_cache;
static unsigned shared_cache_initialized;
static pthread_mutex_t shared_cache_mutex=PTHREAD_MUTEX_INITIALIZER;
static void cache_unlock_unwind(void *pointer) { pthread_mutex_unlock(&((struct ResponseCache *)pointer)->mutex); }
#define CACHE_LOCK(c) pthread_mutex_lock(&(c)->mutex); \
    GUEST_CALL_BOUNDARY(cache_boundary)={.previous=active_guest_call_boundary,.unwind_cleanup=cache_unlock_unwind,.unwind_state=c}; \
    active_guest_call_boundary=&cache_boundary; \
    if(setjmp(cache_boundary.environment)){active_guest_call_boundary=cache_boundary.previous;pthread_mutex_unlock(&(c)->mutex);propagate_guest_failure();}
#define CACHE_UNLOCK(c) active_guest_call_boundary=cache_boundary.previous;pthread_mutex_unlock(&(c)->mutex)
static void cached_response_destroy(Word object) {
    struct CachedResponse *r=(void *)object;dictionary_reference(r->response,"release");metal_object_release(r->data);metal_object_release(r->info);free(r);
}
static Word cached_response_init(Word object,const char *selector,Word response,Word data,Word info,Word policy) {
    if(!response || !data || policy>2 || read_word(object)!=external_class("_OBJC_CLASS_$_NSCachedURLResponse"))stop("Invalid cached response",selector);
    Word cls=read_word(response);
    if(cls!=external_class("_OBJC_CLASS_$_NSHTTPURLResponse") && cls!=external_class("_OBJC_CLASS_$_NSURLResponse"))stop("Native response cache layout unavailable",selector);
    struct CachedResponse *r=(void *)object;
    if(!metal_object_lifetime(object))allocation_lifetime_init(object,cached_response_destroy,0);
    Word held=dictionary_reference(response,"copy"),bytes=owned_data_copy(data,selector),metadata=info ? map_copy((void *)info,"copy") : 0;
    dictionary_reference(r->response,"release");metal_object_release(r->data);metal_object_release(r->info);
    r->response=held;r->data=bytes;r->info=metadata;r->policy=policy;return object;
}
static Word cached_response_init_plain(Word object,const char *selector,Word response,Word data) { return cached_response_init(object,selector,response,data,0,0); }
static Word cached_response_property(struct CachedResponse *r,const char *selector) { return !strcmp(selector,"response") ? r->response : !strcmp(selector,"data") ? r->data : !strcmp(selector,"userInfo") ? r->info : r->policy; }
static int cache_header_order(const void *a,const void *b) {
    return strcasecmp(string_bytes(((const struct MapEntry *)a)->key,"Cache header"),string_bytes(((const struct MapEntry *)b)->key,"Cache header"));
}
static Word cache_request_key(Word object) {
    struct Request *r=(void *)object;if(!r || !request_host_class(r->isa) || !r->url || r->body_stream)return 0;
    struct GuestMap *key=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary")),*headers=(void *)map_copy((void *)r->headers,"mutableCopy");
    for(size_t i=0;i<headers->count;++i){Word old=headers->entries[i].key;headers->entries[i].key=lowercase_string(old,"lowercaseString");dictionary_reference(old,"release");}
    Word encoding=copy_string("accept-encoding");if(!map_get(headers,"Cache key",encoding))map_set(headers,"Cache key",copy_string("identity"),encoding);
    if(headers->count>1)qsort(headers->entries,headers->count,sizeof(*headers->entries),cache_header_order);
    map_set(key,"Cache request",url_absolute((void *)r->url,"Cache request"),copy_string("url"));map_set(key,"Cache request",r->method,copy_string("method"));
    map_set(key,"Cache request",(Word)headers,copy_string("headers"));if(r->body)map_set(key,"Cache request",r->body,copy_string("body"));
    Word result=owned_data_adopt(property_list_encode(0,"Cache request",(Word)key,200,0,NULL));map_destroy(headers);map_destroy(key);return result;
}
static uint64_t cache_key_hash(Word object) { struct DataView data=data_view(object,"Cache key");uint64_t hash=14695981039346656037ULL;for(size_t i=0;i<data.length;++i)hash=(hash^data.bytes[i])*1099511628211ULL;return hash; }
static int cache_key_equal(Word a,Word b) { if(!a || !b)return 0;struct DataView x=data_view(a,"Cache key"),y=data_view(b,"Cache key");return x.length==y.length && (!x.length || !memcmp(x.bytes,y.bytes,x.length)); }
static char *cache_filename(struct ResponseCache *c,uint64_t hash) { char *name=NULL;if(asprintf(&name,"%s/%016llx.cache",c->directory,(unsigned long long)hash)<0)stop("Allocation failed","URLCache path");return name; }
static void cache_delete_file(struct ResponseCache *c,uint64_t hash) { char *name=cache_filename(c,hash);unlink(name);free(name); }
static struct ResponseCache *response_cache(Word object) {
    if(!object || read_word(object)!=external_class("_OBJC_CLASS_$_NSURLCache"))stop("Native URL cache layout unavailable","NSURLCache");
    struct ResponseCache *c=(void *)((struct HostObject *)object)->content[0];if(!c)stop("Uninitialized URL cache","NSURLCache");return c;
}
static void cache_release_retired(struct ResponseCache *c) {
    pthread_mutex_lock(&c->mutex);struct ResponseCacheEntry *list=c->retired;c->retired=NULL;pthread_mutex_unlock(&c->mutex);
    while(list){struct ResponseCacheEntry *next=list->next;metal_object_release(list->key);metal_object_release(list->value);free(list->url);free(list);list=next;}
}
static void cache_unlink_entry(struct ResponseCache *c,struct ResponseCacheEntry *e,int remove_file) {
    if(e->previous)e->previous->next=e->next;else c->first=e->next;if(e->next)e->next->previous=e->previous;else c->last=e->previous;
    c->memory_used-=e->memory;c->disk_used-=e->disk;if(remove_file && e->disk)cache_delete_file(c,e->hash);
    e->next=c->retired;c->retired=e;
}
static void cache_touch(struct ResponseCache *c,struct ResponseCacheEntry *e) {
    if(c->first==e)return;if(e->previous)e->previous->next=e->next;if(e->next)e->next->previous=e->previous;else c->last=e->previous;
    e->previous=NULL;e->next=c->first;if(c->first)c->first->previous=e;else c->last=e;c->first=e;
}
static void cache_trim(struct ResponseCache *c) {
    while(c->last && (c->memory_used>c->memory_capacity || c->disk_used>c->disk_capacity))cache_unlink_entry(c,c->last,1);
}
static void response_cache_destroy(Word object) {
    struct ResponseCache *c=response_cache(object);
    while(c->last)cache_unlink_entry(c,c->last,0);cache_release_retired(c);pthread_mutex_destroy(&c->mutex);free(c->directory);free(c);free((void *)object);
}
static Word cache_encode_response(struct CachedResponse *r) {
    struct HttpResponse *response=(void *)r->response;struct GuestMap *map=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set(map,"URLCache",url_absolute((void *)response->url,"URLCache"),copy_string("url"));map_set(map,"URLCache",r->data,copy_string("data"));
    map_set(map,"URLCache",number_integer(response->status),copy_string("status"));map_set(map,"URLCache",number_integer(response->length),copy_string("length"));
    if(response->headers)map_set(map,"URLCache",response->headers,copy_string("headers"));if(response->mime)map_set(map,"URLCache",response->mime,copy_string("mime"));if(response->encoding)map_set(map,"URLCache",response->encoding,copy_string("encoding"));if(r->info)map_set(map,"URLCache",r->info,copy_string("info"));
    Word result=owned_data_adopt(property_list_encode(0,"URLCache response",(Word)map,200,0,NULL));map_destroy(map);return result;
}
static Word cache_decode_response(Word encoded) {
    struct GuestMap *map=(void *)property_list_decode(0,"URLCache response",(void *)encoded,0,NULL,NULL);if(!map)return 0;
    if(!host_dictionary_layout((Word)map)){dictionary_reference((Word)map,"release");return 0;}
    Word url=map_get(map,"URLCache",copy_string("url")),data=map_get(map,"URLCache",copy_string("data"));
    if(!url || !data || !class_inherits(read_word(url),external_class("_OBJC_CLASS_$_NSString")) || !host_data_layout(read_word(data))){map_destroy(map);return 0;}
    owned_data_adopt(data); /* The decoded dictionary owns this fresh byte allocation. */
    struct HttpResponse *response=(void *)http_response_allocate(external_class("_OBJC_CLASS_$_NSHTTPURLResponse"));
    response->url=url_from_string(external_class("_OBJC_CLASS_$_NSURL"),"URLCache",url);
    response->headers=map_copy((void *)map_get(map,"URLCache",copy_string("headers")),"copy");
    response->mime=dictionary_reference(map_get(map,"URLCache",copy_string("mime")),"retain");response->encoding=dictionary_reference(map_get(map,"URLCache",copy_string("encoding")),"retain");
    Word status=map_get(map,"URLCache",copy_string("status")),length=map_get(map,"URLCache",copy_string("length"));
    response->status=status ? numeric_integer((void *)status) : 200;response->length=length ? numeric_integer((void *)length) : -1;
    Word result=cached_response_init(host_allocate(external_class("_OBJC_CLASS_$_NSCachedURLResponse")),"URLCache",(Word)response,data,map_get(map,"URLCache",copy_string("info")),0);
    metal_object_release((Word)response);map_destroy(map);return result;
}
static Word response_cache_init(Word object,const char *selector,size_t memory,size_t disk,Word path) {
    if(read_word(object)!=external_class("_OBJC_CLASS_$_NSURLCache") || ((struct HostObject *)object)->content[0])stop("Invalid URL cache initialization",selector);
    struct ResponseCache *c=calloc(1,sizeof(*c));if(!c)stop("Allocation failed",selector);c->object=object;c->memory_capacity=memory;c->disk_capacity=disk;pthread_mutex_init(&c->mutex,NULL);
    Word logical=path ? path : append_path(directory_path(13),selector,copy_string("URLCache"));if(*string_bytes(logical,selector)!='/')logical=append_path(directory_path(13),selector,logical);
    c->directory=native_path(string_bytes(logical,selector));if(!c->directory || !writable_sandbox_path(c->directory))stop("Invalid cache directory",selector);
    ((struct HostObject *)object)->content[0]=(Word)c;allocation_lifetime_init(object,response_cache_destroy,0);
    if(disk){if(!manager_create_path((Word)&file_manager,selector,copy_string(c->directory),1,0,NULL))stop("Cannot create cache directory",selector);
        DIR *folder=opendir(c->directory);if(folder){struct dirent *item;while((item=readdir(folder))){
            if(strlen(item->d_name)!=22 || strcmp(item->d_name+16,".cache"))continue;char *end;uint64_t hash=strtoull(item->d_name,&end,16);if(end!=item->d_name+16)continue;
            char *file=cache_filename(c,hash);struct stat st;int valid=!stat(file,&st) && S_ISREG(st.st_mode) && st.st_size>0;free(file);if(!valid)continue;
            struct ResponseCacheEntry *e=calloc(1,sizeof(*e));if(!e)stop("Allocation failed",selector);e->hash=hash;e->disk=st.st_size;e->previous=c->last;if(c->last)c->last->next=e;else c->first=e;c->last=e;c->disk_used+=e->disk;
        }closedir(folder);}cache_trim(c);cache_release_retired(c);}
    return object;
}
static Word response_cache_shared(Word cls,const char *selector) {
    pthread_mutex_lock(&shared_cache_mutex);Word object=metal_object_retain(shared_response_cache);unsigned initialized=shared_cache_initialized;pthread_mutex_unlock(&shared_cache_mutex);
    if(initialized)return metal_object_autorelease(object);
    Word created=response_cache_init(host_allocate(cls),selector,4*1024*1024,20*1024*1024,0);
    pthread_mutex_lock(&shared_cache_mutex);if(!shared_cache_initialized){shared_response_cache=created;created=0;shared_cache_initialized=1;}object=metal_object_retain(shared_response_cache);pthread_mutex_unlock(&shared_cache_mutex);
    metal_object_release(created);return metal_object_autorelease(object);
}
static void response_cache_set_shared(Word cls,const char *selector,Word cache) {
    (void)cls;if(cache)response_cache(cache);metal_object_retain(cache);pthread_mutex_lock(&shared_cache_mutex);Word old=shared_response_cache;shared_response_cache=cache;shared_cache_initialized=1;pthread_mutex_unlock(&shared_cache_mutex);metal_object_release(old);
}
static Word response_cache_get_owned(Word object,const char *selector,Word request,double *stored) {
    Word key=cache_request_key(request);if(!key || !object){metal_object_release(key);return 0;}
    uint64_t hash=cache_key_hash(key);struct ResponseCache *c=response_cache(object);Word result=0;
    CACHE_LOCK(c);
    for(struct ResponseCacheEntry *e=c->first;e;e=e->next)if(e->hash==hash){
        Word record=0;
        if(!e->value && e->disk){char *name=cache_filename(c,hash);Word bytes=owned_data_adopt(data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,copy_string(name)));free(name);
            record=bytes ? property_list_decode(0,selector,(void *)bytes,0,NULL,NULL) : 0;metal_object_release(bytes);
            if(record && !host_dictionary_layout(record)){dictionary_reference(record,"release");record=0;}
            if(record){Word a=map_get((void *)record,selector,copy_string("key")),b=map_get((void *)record,selector,copy_string("value"));
                if(!a || !b || !host_data_layout(read_word(a)) || !host_data_layout(read_word(b))){map_destroy((void *)record);record=0;}
                else{owned_data_adopt(a);owned_data_adopt(b);}}
            if(record && !e->key)e->key=owned_data_copy(map_get((void *)record,selector,copy_string("key")),selector);
            Word stamp=record ? map_get((void *)record,selector,copy_string("stored")) : 0;e->stored=stamp ? numeric_double((void *)stamp) : 0;}
        if(cache_key_equal(e->key,key)){
            result=e->value ? metal_object_retain(e->value) : record ? cache_decode_response(map_get((void *)record,selector,copy_string("value"))) : 0;
            if(result){cache_touch(c,e);if(stored)*stored=e->stored;}
        }
        map_destroy((void *)record);if(result)break;
    }
    CACHE_UNLOCK(c);metal_object_release(key);cache_release_retired(c);return result;
}
static Word response_cache_get(Word object,const char *selector,Word request) { return metal_object_autorelease(response_cache_get_owned(object,selector,request,NULL)); }
static void response_cache_store_at(Word object,const char *selector,Word value,Word request,double stored) {
    if(!value || !object)return;if(read_word(value)!=external_class("_OBJC_CLASS_$_NSCachedURLResponse"))stop("Native cached-response layout unavailable",selector);
    Word key=cache_request_key(request);if(!key)return;
    struct CachedResponse *r=(void *)value;struct ResponseCache *c=response_cache(object);uint64_t hash=cache_key_hash(key);size_t amount=data_length(r->data);
    if(amount>SIZE_MAX-sizeof(*r)){metal_object_release(key);return;}amount+=sizeof(*r);
    Word encoded=r->policy==0 ? cache_encode_response(r) : 0;
    CACHE_LOCK(c);
    for(struct ResponseCacheEntry *e=c->first,*next;e;e=next){next=e->next;if(e->hash==hash)cache_unlink_entry(c,e,1);}
    if(r->policy!=2){
        struct ResponseCacheEntry *e=calloc(1,sizeof(*e));if(!e)stop("Allocation failed",selector);e->key=key;key=0;e->hash=hash;e->stored=stored;
        e->url=strdup(string_bytes(url_absolute((void *)((struct Request *)request)->url,selector),selector));
        if(amount<=c->memory_capacity && amount<=SIZE_MAX-c->memory_used){e->value=metal_object_retain(value);e->memory=amount;c->memory_used+=amount;}
        if(encoded && c->disk_capacity){struct GuestMap *record=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
            map_set(record,selector,e->key,copy_string("key"));map_set(record,selector,encoded,copy_string("value"));map_set(record,selector,real_number_factory(external_class("_OBJC_CLASS_$_NSNumber"),"numberWithDouble:",stored),copy_string("stored"));
            Word bytes=owned_data_adopt(property_list_encode(0,selector,(Word)record,200,0,NULL));map_destroy(record);char *name=cache_filename(c,hash);
            if(bytes && data_length(bytes)<=c->disk_capacity && data_write_file((void *)bytes,selector,copy_string(name),1,NULL)){e->disk=data_length(bytes);c->disk_used+=e->disk;}free(name);metal_object_release(bytes);
        }
        e->next=c->first;if(c->first)c->first->previous=e;else c->last=e;c->first=e;if(!e->memory && !e->disk)cache_unlink_entry(c,e,1);cache_trim(c);
    }
    CACHE_UNLOCK(c);metal_object_release(key);metal_object_release(encoded);cache_release_retired(c);
}
static void response_cache_store(Word object,const char *selector,Word value,Word request) { response_cache_store_at(object,selector,value,request,(double)time(NULL)*1000); }
static void response_cache_remove(Word object,const char *selector,Word request) {
    struct ResponseCache *c=response_cache(object);Word key=request ? cache_request_key(request) : 0;uint64_t hash=key ? cache_key_hash(key) : 0;
    CACHE_LOCK(c);for(struct ResponseCacheEntry *e=c->first,*next;e;e=next){next=e->next;if(!request || (key && e->hash==hash && (!e->key || cache_key_equal(e->key,key))))cache_unlink_entry(c,e,1);}CACHE_UNLOCK(c);metal_object_release(key);cache_release_retired(c);
}
static void response_cache_clear(Word object,const char *selector) { response_cache_remove(object,selector,0); }
/* Read legacy request keys once when first invalidating their URLs. */
static char *cache_disk_url(struct ResponseCache *cache,uint64_t hash) {
    char *path=cache_filename(cache,hash),*url=NULL;
    plist_t record=NULL,key=NULL;
    if(plist_read_from_file(path,&record,NULL)==PLIST_ERR_SUCCESS){
        uint64_t length=0;
        const char *bytes=plist_get_data_ptr(plist_dict_get_item(record,"key"),&length);
        if(bytes && length<=UINT32_MAX && plist_from_memory(bytes,(uint32_t)length,&key,NULL)==PLIST_ERR_SUCCESS){
            const char *value=plist_get_string_ptr(plist_dict_get_item(key,"url"),NULL);
            if(value)url=strdup(value);
        }
    }
    plist_free(key);plist_free(record);free(path);
    return url;
}
static void response_cache_remove_url(Word object,Word url) {
    if(!url)return;
    const char *address=string_bytes(url_absolute((void *)url,"HTTP invalidation"),"HTTP invalidation");
    size_t length=strcspn(address,"#");
    struct ResponseCache *cache=response_cache(object);
    CACHE_LOCK(cache);
    for(struct ResponseCacheEntry *entry=cache->first,*next;entry;entry=next){
        next=entry->next;
        if(!entry->url && entry->disk)entry->url=cache_disk_url(cache,entry->hash);
        if(entry->url && strcspn(entry->url,"#")==length && !strncmp(entry->url,address,length))
            cache_unlink_entry(cache,entry,1);
    }
    CACHE_UNLOCK(cache);
    cache_release_retired(cache);
}
static Word response_cache_capacity(Word object,const char *selector) { struct ResponseCache *c=response_cache(object);pthread_mutex_lock(&c->mutex);Word value=!strcmp(selector,"memoryCapacity") ? c->memory_capacity : !strcmp(selector,"diskCapacity") ? c->disk_capacity : !strcmp(selector,"currentMemoryUsage") ? c->memory_used : c->disk_used;pthread_mutex_unlock(&c->mutex);return value; }
static void response_cache_set_capacity(Word object,const char *selector,size_t size) { struct ResponseCache *c=response_cache(object);CACHE_LOCK(c);if(!strcmp(selector,"setMemoryCapacity:"))c->memory_capacity=size;else c->disk_capacity=size;cache_trim(c);CACHE_UNLOCK(c);cache_release_retired(c); }
#undef CACHE_LOCK
#undef CACHE_UNLOCK
static Method response_cache_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver)return NULL;
    if(!strcmp(receiver,"_OBJC_CLASS_$_NSCachedURLResponse") && !class_receiver){if(!strcmp(selector,"initWithResponse:data:userInfo:storagePolicy:"))return (Method)cached_response_init;if(!strcmp(selector,"initWithResponse:data:"))return (Method)cached_response_init_plain;
        if(!strcmp(selector,"response") || !strcmp(selector,"data") || !strcmp(selector,"userInfo") || !strcmp(selector,"storagePolicy"))return (Method)cached_response_property;if(!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:"))return (Method)metal_object_retain;}
    if(!strcmp(receiver,"_OBJC_CLASS_$_NSURLCache")){
        if(class_receiver){if(!strcmp(selector,"sharedURLCache"))return (Method)response_cache_shared;if(!strcmp(selector,"setSharedURLCache:"))return (Method)response_cache_set_shared;}
        else{if(!strcmp(selector,"initWithMemoryCapacity:diskCapacity:diskPath:"))return (Method)response_cache_init;if(!strcmp(selector,"cachedResponseForRequest:"))return (Method)response_cache_get;if(!strcmp(selector,"storeCachedResponse:forRequest:"))return (Method)response_cache_store;
            if(!strcmp(selector,"removeCachedResponseForRequest:"))return (Method)response_cache_remove;if(!strcmp(selector,"removeAllCachedResponses"))return (Method)response_cache_clear;
            if(!strcmp(selector,"memoryCapacity") || !strcmp(selector,"diskCapacity") || !strcmp(selector,"currentMemoryUsage") || !strcmp(selector,"currentDiskUsage"))return (Method)response_cache_capacity;
            if(!strcmp(selector,"setMemoryCapacity:") || !strcmp(selector,"setDiskCapacity:"))return (Method)response_cache_set_capacity;}
    }return NULL;
}
