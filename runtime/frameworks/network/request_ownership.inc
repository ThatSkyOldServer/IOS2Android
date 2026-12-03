static int request_host_class(Word cls) {
    return cls==external_class("_OBJC_CLASS_$_NSURLRequest") || cls==external_class("_OBJC_CLASS_$_NSMutableURLRequest");
}
static void request_destroy(Word object) {
    struct Request *request=(void *)object;
    Word values[]={request->url,request->method,request->headers,request->body,request->body_stream,request->protocol_properties};
    for(size_t i=0;i<COUNT(values);++i)dictionary_reference(values[i],"release");free(request);
}
static Word request_allocate(Word cls) {
    if(!request_host_class(cls))stop("Native request allocation needs its own initializer","NSURLRequest");
    struct Request *request=calloc(1,sizeof(*request));if(!request)stop("Allocation failed","NSURLRequest");
    request->isa=cls;allocation_lifetime_init((Word)request,request_destroy,0);return (Word)request;
}
static void request_validate_policy(Word policy,const char *selector) {
    if(policy>5)stop("Unsupported request cache policy",selector);
}
static Word request_reference(Word object,const char *selector) { return dictionary_reference(object,selector); }
static Word request_new(Word cls,const char *selector,Word url,Word policy,double timeout) {
    if(!url)return 0;request_validate_policy(policy,selector);
    if(!isfinite(timeout) || timeout<0)stop("Invalid request timeout",selector);
    struct Request *request=(void *)request_allocate(cls);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=request};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){request->url=request_reference(url,"copy");request->policy=policy;request->timeout=timeout;request->cookies=1;
        request->method=copy_string("GET");request->headers=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary"));}
    active_guest_call_boundary=call.previous;if(failed){metal_object_release((Word)request);propagate_guest_failure();}return (Word)request;
}
static Word request_factory(Word cls,const char *selector,Word url,Word policy,double timeout) { return metal_object_autorelease(request_new(cls,selector,url,policy,timeout)); }
static Word request_basic(Word cls,const char *selector,Word url) { return request_new(cls,selector,url,0,60); }
static Word request_basic_factory(Word cls,const char *selector,Word url) { return metal_object_autorelease(request_basic(cls,selector,url)); }
static Word request_init_empty(Word self,const char *selector) {
    struct Request *request=(void *)self;
    if(!request_host_class(request->isa))stop("Native request initializer unavailable",selector);
    request->timeout=60;request->cookies=1;
    if(!request->method)request->method=copy_string("GET");
    if(!request->headers)request->headers=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary"));return self;
}
static Word request_url(struct Request *request) { return request->url; }
static Word request_headers(struct Request *request) { return metal_object_autorelease(map_copy((void *)request->headers,"copy")); }
static Word request_method(struct Request *request) { return request->method; }
static Word request_body(struct Request *request) { return request->body; }
static Word request_body_stream(struct Request *request) { return request->body_stream; }
static void request_set_body_stream(struct Request *request,const char *selector,Word stream) {
    Word held=request_reference(stream,"retain"),body=request->body,previous=request->body_stream;
    request->body_stream=held;request->body=0;request_reference(body,"release");request_reference(previous,"release");
}
static Word request_policy(struct Request *request) { return request->policy; }
static void request_set_policy(struct Request *request,const char *selector,Word policy) { request_validate_policy(policy,selector);request->policy=policy; }
static Word request_network_service_type(struct Request *request) { return request->network_service_type; }
static void request_set_network_service_type(struct Request *request,const char *selector,Word value) { request->network_service_type=value; }
static double request_timeout(struct Request *request) { return request->timeout; }
static unsigned char request_cookies(struct Request *request) { return request->cookies; }
static void request_set_cookies(struct Request *request,const char *selector,unsigned char value) { request->cookies=value!=0; }
static void request_set_method(struct Request *request,const char *selector,Word value) {
    Word next=value ? text_copy(value,"copy") : copy_string("GET"),old=request->method;request->method=next;request_reference(old,"release");
}
static void request_set_body(struct Request *request,const char *selector,Word value) {
    Word next=owned_data_copy(value,selector),old=request->body,stream=request->body_stream;
    request->body=next;request->body_stream=0;request_reference(old,"release");request_reference(stream,"release");
}
static void request_set_url(struct Request *request,const char *selector,Word value) {
    Word next=request_reference(value,"copy"),old=request->url;request->url=next;request_reference(old,"release");
}
static void request_set_timeout(struct Request *request,const char *selector,double value) { if(!isfinite(value) || value<0)stop("Invalid request timeout",selector);request->timeout=value; }
static void request_set_headers(struct Request *request,const char *selector,Word value) {
    Word next=map_copy((void *)value,"mutableCopy"),old=request->headers;request->headers=next;metal_object_release(old);
}
static void request_header(struct Request *request,const char *selector,Word value,Word name) {
    struct GuestMap *headers=(void *)request->headers;const char *wanted=string_bytes(name,selector);
    for(size_t i=0;i<headers->count;++i)if(!strcasecmp(string_bytes(headers->entries[i].key,selector),wanted)){
        name=headers->entries[i].key;
        if(value && !strcmp(selector,"addValue:forHTTPHeaderField:"))value=append_text(append_text(headers->entries[i].value,selector,copy_string(",")),selector,value);break;
    }
    dictionary_subscript(headers,selector,value,name);
}
static Word request_header_value(struct Request *request,const char *selector,Word name) {
    struct GuestMap *headers=(void *)request->headers;
    for(size_t i=0;i<headers->count;++i)if(!strcasecmp(string_bytes(headers->entries[i].key,selector),string_bytes(name,selector)))return headers->entries[i].value;return 0;
}
static Word request_init_url(Word self,const char *selector,Word url,Word policy,double timeout) {
    Word result=request_new(read_word(self),selector,url,policy,timeout);metal_object_release(self);return result;
}
static Word request_init_basic(Word self,const char *selector,Word url) { return request_init_url(self,selector,url,0,60); }
static Word native_request_property(Word object,const char *selector) {
    Method method=lookup(read_word(object),selector);if(!method)stop("Native request primitive unavailable",selector);return method(object,selector,0,0,0,0);
}
static Word request_copy(struct Request *request,const char *selector) {
    if(!request)return 0;
    if(!class_inherits(request->isa,external_class("_OBJC_CLASS_$_NSURLRequest")))stop("Expected NSURLRequest",selector);
    int mutable=!strcmp(selector,"mutableCopy") || !strcmp(selector,"mutableCopyWithZone:");
    struct Request *copy=(void *)request_allocate(external_class(mutable ? "_OBJC_CLASS_$_NSMutableURLRequest" : "_OBJC_CLASS_$_NSURLRequest"));
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=copy};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        if(request_host_class(request->isa)){
            copy->url=request_reference(request->url,"copy");copy->timeout=request->timeout;copy->policy=request->policy;copy->cookies=request->cookies;
            copy->network_service_type=request->network_service_type;
            copy->method=request->method ? text_copy(request->method,"copy") : copy_string("GET");copy->body=owned_data_copy(request->body,selector);
            copy->body_stream=request_reference(request->body_stream,"retain");copy->headers=map_copy((void *)request->headers,"mutableCopy");
            if(request->protocol_properties)copy->protocol_properties=map_copy((void *)request->protocol_properties,"mutableCopy");
        }else{
            Word original=(Word)request;
            copy->url=request_reference(native_request_property(original,"URL"),"copy");
            request_set_method(copy,selector,native_request_property(original,"HTTPMethod"));request_set_headers(copy,selector,native_request_property(original,"allHTTPHeaderFields"));
            copy->body=owned_data_copy(native_request_property(original,"HTTPBody"),selector);copy->body_stream=request_reference(native_request_property(original,"HTTPBodyStream"),"retain");
            copy->policy=native_request_property(original,"cachePolicy");copy->cookies=native_request_property(original,"HTTPShouldHandleCookies")!=0;
            copy->network_service_type=native_request_property(original,"networkServiceType");
            Method timeout=lookup(request->isa,"timeoutInterval");if(!timeout)stop("Native request timeout primitive unavailable",selector);
            copy->timeout=((double (*)(Word,const char *))timeout)(original,"timeoutInterval");request_validate_policy(copy->policy,selector);
        }
    }
    active_guest_call_boundary=call.previous;if(failed){metal_object_release((Word)copy);propagate_guest_failure();}return (Word)copy;
}
