struct ObjcResolution { Word cls;const char *selector;struct ObjcResolution *previous; };
static _Thread_local struct ObjcResolution *objc_resolution;
static void resolution_unwind(void *previous) { objc_resolution=previous; }
struct ResolvedMessage { Word cls;const char *selector;unsigned class_receiver,epoch;struct ResolvedMessage *next; };
static struct ResolvedMessage *resolved_messages;
static pthread_mutex_t resolution_mutex=PTHREAD_MUTEX_INITIALIZER;
static int message_resolution_seen(Word cls,const char *selector,unsigned class_receiver,unsigned epoch) {
    pthread_mutex_lock(&resolution_mutex);
    int found=0;
    for(struct ResolvedMessage *item=resolved_messages;item;item=item->next)
        if(item->cls==cls && item->class_receiver==class_receiver && item->selector==selector){found=item->epoch==epoch;break;}
    pthread_mutex_unlock(&resolution_mutex);return found;
}
static void message_resolution_record(Word cls,const char *selector,unsigned class_receiver,unsigned epoch) {
    pthread_mutex_lock(&resolution_mutex);
    struct ResolvedMessage *item=resolved_messages;
    while(item && (item->cls!=cls || item->class_receiver!=class_receiver || item->selector!=selector))item=item->next;
    if(!item){item=calloc(1,sizeof(*item));if(!item){pthread_mutex_unlock(&resolution_mutex);stop("Allocation failed","Objective-C resolution");}item->cls=cls;item->selector=selector;item->class_receiver=class_receiver;item->next=resolved_messages;resolved_messages=item;}
    item->epoch=epoch;pthread_mutex_unlock(&resolution_mutex);
}
static Method objc_message_method(Word object,const char *selector) {
    if(!object || !selector)return NULL;
    Method method=find_implementation(object,selector);if(method)return method;
    int class_receiver=host_symbol(object)!=NULL || guest_class_object(object);
    Word cls=class_receiver ? object : read_word(object);
    selector=register_selector(selector,1,1);
    unsigned epoch=__atomic_load_n(&method_cache_epoch,__ATOMIC_ACQUIRE);
    const char *action=class_receiver ? "resolveClassMethod:" : "resolveInstanceMethod:";
    Method resolver=find_implementation(cls,action);unsigned recursive=0;
    for(struct ObjcResolution *entry=objc_resolution;entry;entry=entry->previous)
        if(entry->cls==cls && !strcmp(entry->selector,selector)){recursive=1;break;}
    if(resolver && !recursive && !message_resolution_seen(cls,selector,class_receiver,epoch)){
        struct ObjcResolution resolution={cls,selector,objc_resolution};objc_resolution=&resolution;
        GUEST_CALL_BOUNDARY(boundary)={.previous=active_guest_call_boundary,.unwind_cleanup=resolution_unwind,.unwind_state=resolution.previous};active_guest_call_boundary=&boundary;
        int failed=setjmp(boundary.environment);
        if(!failed)resolver(cls,action,(Word)selector,0,0,0);
        active_guest_call_boundary=boundary.previous;objc_resolution=resolution.previous;
        if(failed)propagate_guest_failure();
        message_resolution_record(cls,selector,class_receiver,epoch);
        method=find_implementation(object,selector);if(method)return method;
    }
    Method forward=find_implementation(object,"forwardInvocation:");
    if(find_implementation(object,"forwardingTargetForSelector:") ||
       (forward && forward!=(Method)object_forward_invocation && find_implementation(object,"methodSignatureForSelector:")))
        return (Method)message_forward;
    return NULL;
}
struct ForwardFrame {
    Word integers[8],indirect,link;
    uint64_t floating[8][2];
    struct InvocationRegisters returned;
};
_Static_assert(sizeof(struct ForwardFrame)==256,"Forwarding register frame");
_Static_assert(offsetof(struct ForwardFrame,floating)==80,"Forwarding FP offset");
_Static_assert(offsetof(struct ForwardFrame,returned)==208,"Forwarding result offset");
struct ObjcForwarding { Word object;const char *selector;struct ObjcForwarding *previous; };
struct ForwardUnwind { struct ObjcForwarding *previous;volatile Word *invocation,*signature; };
static _Thread_local struct ObjcForwarding *objc_forwarding;
static void forwarding_unwind(void *pointer) {
    struct ForwardUnwind *state=pointer;objc_forwarding=state->previous;
    metal_object_release(*state->invocation);metal_object_release(*state->signature);
}
static void objc_forward_missing(Word object,const char *selector) {
    Method reject=find_implementation(object,"doesNotRecognizeSelector:");
    if(reject)reject(object,"doesNotRecognizeSelector:",(Word)selector,0,0,0);
    const char *name=class_name(host_symbol(object) || guest_class_object(object) ? object : read_word(object));
    char detail[256];snprintf(detail,sizeof(detail),"[%s %s]",name ? name : "unknown",selector);
    stop("Unrecognized forwarded message",detail);
}
static void forwarding_arguments(struct ForwardFrame *frame,const unsigned char *stack,struct InvocationState *invocation) {
    struct SignatureState *signature=signature_state(invocation->signature);unsigned ng=0,nf=0;size_t ns=0;
    for(size_t i=0;i<signature->count;++i){
        struct InvocationType *type=signature->arguments+i;void *dest=invocation->arguments[i];
        if(type->count && nf+type->count<=8){
            size_t element=type->floating=='f' ? 4 : 8;
            for(unsigned j=0;j<type->count;++j)memcpy((char *)dest+j*element,&frame->floating[nf+j][0],element);
            nf+=type->count;continue;
        }
        if(type->count){nf=8;ns=invocation_align(ns,type->alignment);memcpy(dest,stack+ns,type->size);ns+=type->size;continue;}
        int indirect=type->size>16;size_t size=indirect ? sizeof(Word) : type->size,words=(size+7)/8;
        const void *source;
        if(ng+words<=8){source=frame->integers+ng;ng+=words;}
        else {ng=8;ns=invocation_align(ns,indirect ? sizeof(Word) : type->alignment);source=stack+ns;ns+=size;}
        if(indirect){Word address;memcpy(&address,source,sizeof(address));if(!address)stop("Missing aggregate argument","Objective-C forwarding");memcpy(dest,(void *)address,type->size);}
        else memcpy(dest,source,size);
    }
}
static void forwarding_return(struct ForwardFrame *frame,struct InvocationState *invocation) {
    struct SignatureState *signature=signature_state(invocation->signature);
    memset(&frame->returned,0,sizeof(frame->returned));
    if(signature->result.count){
        size_t element=signature->result.floating=='f' ? 4 : 8;
        for(unsigned i=0;i<signature->result.count;++i)memcpy(frame->returned.floating+i,invocation->result+i*element,element);
    }else if(signature->result.size<=8 && signature->result.code!='{' && signature->result.code!='(' && signature->result.code!='[')
        frame->returned.integers[0]=invocation_integer(&signature->result,invocation->result);
    else if(signature->result.size<=sizeof(frame->returned.integers))
        memcpy(frame->returned.integers,invocation->result,signature->result.size);
    else {if(!frame->indirect)stop("Missing aggregate return buffer","Objective-C forwarding");memcpy((void *)frame->indirect,invocation->result,signature->result.size);}
}
static Word objc_forward_frame_mode(struct ForwardFrame *frame,const unsigned char *stack,int from_super) {
    Word object=frame->integers[0];const char *selector=(void *)frame->integers[1];
    unsigned depth=0;
    for(struct ObjcForwarding *entry=objc_forwarding;entry;entry=entry->previous){
        if(++depth>=64)stop("Message forwarding too deep",selector);
        if(entry->object==object && !strcmp(entry->selector,selector))stop("Cyclic message forwarding",selector);
    }
    struct ObjcForwarding forwarding={object,selector,objc_forwarding};objc_forwarding=&forwarding;
    GUEST_CALL_BOUNDARY(boundary)={.previous=active_guest_call_boundary};active_guest_call_boundary=&boundary;
    volatile Word invocation=0,owned_signature=0;Word implementation=0;
    struct ForwardUnwind unwind={forwarding.previous,&invocation,&owned_signature};
    boundary.unwind_cleanup=forwarding_unwind;boundary.unwind_state=&unwind;
    int failed=setjmp(boundary.environment);
    if(!failed){
        Word visited[64];unsigned count=0;
        for(;;){
            for(unsigned i=0;i<count;++i)if(visited[i]==object)stop("Cyclic forwarding target",selector);
            if(count>=COUNT(visited))stop("Too many forwarding targets",selector);visited[count++]=object;
            if(count>1 && !host_symbol(object))initialize_guest_class(guest_class_object(object) ? object : read_word(object));
            Method method=count==1 ? (from_super ? NULL : find_implementation(object,selector)) : objc_message_method(object,selector);
            if(method && method!=(Method)message_forward){
                frame->integers[0]=object;
                if(invocation_darwin_method(method)){implementation=(Word)method;break;}
                owned_signature=signature_for_selector_owned(object,"methodSignatureForSelector:",selector);
                if(!owned_signature)stop("Forwarded host method signature unavailable",selector);
                invocation=invocation_create_owned(external_class("_OBJC_CLASS_$_NSInvocation"),"Objective-C forwarding",owned_signature);
                struct InvocationState *state=invocation_state(invocation);forwarding_arguments(frame,stack,state);
                invocation_invoke(invocation);forwarding_return(frame,state);break;
            }
            Method fast=find_implementation(object,"forwardingTargetForSelector:");
            Word target=fast ? fast(object,"forwardingTargetForSelector:",(Word)selector,0,0,0) : 0;
            if(target && target!=object){object=target;continue;}
            Method signature_method=find_implementation(object,"methodSignatureForSelector:");
            Method forward=find_implementation(object,"forwardInvocation:");
            Word signature=signature_method ? signature_method(object,"methodSignatureForSelector:",(Word)selector,0,0,0) : 0;
            if(!signature || !forward)objc_forward_missing(object,selector);
            invocation=invocation_create_owned(external_class("_OBJC_CLASS_$_NSInvocation"),"Objective-C forwarding",signature);
            frame->integers[0]=object;
            struct InvocationState *state=invocation_state(invocation);forwarding_arguments(frame,stack,state);
            forward(object,"forwardInvocation:",invocation,0,0,0);
            forwarding_return(frame,state);break;
        }
    }
    active_guest_call_boundary=boundary.previous;objc_forwarding=forwarding.previous;
    if(invocation)metal_object_release(invocation);
    if(owned_signature)metal_object_release(owned_signature);
    if(failed)propagate_guest_failure();
    return implementation;
}

__attribute__((used,noinline)) static Word objc_forward_frame(struct ForwardFrame *frame,const unsigned char *stack) { return objc_forward_frame_mode(frame,stack,0); }
__attribute__((used,noinline)) static Word objc_super_forward_frame(struct ForwardFrame *frame,const unsigned char *stack) { return objc_forward_frame_mode(frame,stack,1); }
static void message_super_forward(void);
static Method objc_super_forwarding(const Word *pair,const char *selector) {
    Word parent=read_word(pair[1]+8);int class_receiver=host_symbol(pair[0])!=NULL || guest_class_object(pair[0]);
    Word target=class_receiver ? pair[0] : parent;
    const char *action=class_receiver ? "resolveClassMethod:" : "resolveInstanceMethod:";
    unsigned epoch=__atomic_load_n(&method_cache_epoch,__ATOMIC_ACQUIRE);
    Method resolver=find_implementation(target,action);
    if(resolver && !message_resolution_seen(parent,selector,class_receiver,epoch)){
        message_resolution_record(parent,register_selector(selector,1,1),class_receiver,epoch);
        resolver(target,action,(Word)selector,0,0,0);Method resolved=lookup(parent,selector);if(resolved)return resolved;
    }
    return (Method)message_super_forward;
}
static unsigned char responder_can_perform(Word object,const char *selector,const char *action,Word sender) {
    if(!action)return 0;
    for(unsigned depth=0;object && depth<128;++depth){
        if(find_implementation(object,action))return 1;
        Method next=find_implementation(object,"nextResponder");
        object=next ? next(object,"nextResponder",0,0,0,0) : 0;
        if(!object)return 0;
        Method query=find_implementation(object,"canPerformAction:withSender:");
        if(query && query!=(Method)responder_can_perform)return query(object,"canPerformAction:withSender:",(Word)action,sender,0,0)!=0;
    }
    if(object)stop("Cyclic action responder chain",selector);
    return 0;
}
__attribute__((naked)) static void message_super_forward(void) {
    __asm__ volatile(
        "sub sp,sp,#256\n .cfi_def_cfa_offset 256\n .cfi_offset 30,-184\n stp x0,x1,[sp]\n stp x2,x3,[sp,#16]\n stp x4,x5,[sp,#32]\n"
        "stp x6,x7,[sp,#48]\n stp x8,x30,[sp,#64]\n stp q0,q1,[sp,#80]\n stp q2,q3,[sp,#112]\n"
        "stp q4,q5,[sp,#144]\n stp q6,q7,[sp,#176]\n mov x0,sp\n add x1,sp,#256\n bl objc_super_forward_frame\n"
        "cbnz x0,1f\n ldp x0,x1,[sp,#208]\n ldp d0,d1,[sp,#224]\n ldp d2,d3,[sp,#240]\n"
        "ldp x8,x30,[sp,#64]\n add sp,sp,#256\n ret\n"
        "1: mov x16,x0\n ldp q6,q7,[sp,#176]\n ldp q4,q5,[sp,#144]\n ldp q2,q3,[sp,#112]\n"
        "ldp q0,q1,[sp,#80]\n ldp x8,x30,[sp,#64]\n ldp x6,x7,[sp,#48]\n ldp x4,x5,[sp,#32]\n"
        "ldp x2,x3,[sp,#16]\n ldp x0,x1,[sp]\n add sp,sp,#256\n br x16\n");
}
__attribute__((naked)) static void message_forward(void) {
    __asm__ volatile(
        "sub sp,sp,#256\n .cfi_def_cfa_offset 256\n .cfi_offset 30,-184\n stp x0,x1,[sp]\n stp x2,x3,[sp,#16]\n stp x4,x5,[sp,#32]\n"
        "stp x6,x7,[sp,#48]\n stp x8,x30,[sp,#64]\n stp q0,q1,[sp,#80]\n stp q2,q3,[sp,#112]\n"
        "stp q4,q5,[sp,#144]\n stp q6,q7,[sp,#176]\n mov x0,sp\n add x1,sp,#256\n bl objc_forward_frame\n"
        "cbnz x0,1f\n ldp x0,x1,[sp,#208]\n ldp d0,d1,[sp,#224]\n ldp d2,d3,[sp,#240]\n"
        "ldp x8,x30,[sp,#64]\n add sp,sp,#256\n ret\n"
        "1: mov x16,x0\n ldp q6,q7,[sp,#176]\n ldp q4,q5,[sp,#144]\n ldp q2,q3,[sp,#112]\n"
        "ldp q0,q1,[sp,#80]\n ldp x8,x30,[sp,#64]\n ldp x6,x7,[sp,#48]\n ldp x4,x5,[sp,#32]\n"
        "ldp x2,x3,[sp,#16]\n ldp x0,x1,[sp]\n add sp,sp,#256\n br x16\n");
}
