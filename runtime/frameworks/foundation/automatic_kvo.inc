/* Original classes share notifying metadata; each registration owns its object binding. */
struct AutomaticKeySetter { const char *selector,*types;struct KeyName key;Word signature;struct MethodRecord *record;unsigned epoch;struct AutomaticKeySetter *next; };
struct AutomaticKeyClass {
    Word original,notifying;unsigned state;pthread_t creator;
    struct AutomaticKeySetter *setters;struct AutomaticKeyClass *original_next,*notifying_next;
};
struct AutomaticKeyObject { Word object_id,object;unsigned references;struct AutomaticKeyClass *cls;struct AutomaticKeyObject *next; };
static struct AutomaticKeyClass *automatic_original_classes[256],*automatic_notifying_classes[256];
static struct AutomaticKeyObject *automatic_key_objects[256];
static pthread_mutex_t automatic_key_mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t automatic_key_condition=PTHREAD_COND_INITIALIZER;
static Word allocate_class_pair(Word,const char *,size_t);
static void register_class_pair(Word);
static unsigned char add_class_method(Word,const char *,Method,const char *);
static unsigned automatic_key_bucket(Word object) { return (unsigned)((object>>4)^(object>>12))&255; }
static struct AutomaticKeyClass *automatic_class_locked(Word cls,int original) {
    struct AutomaticKeyClass *entry=(original ? automatic_original_classes : automatic_notifying_classes)[automatic_key_bucket(cls)];
    while(entry && (original ? entry->original : entry->notifying)!=cls)entry=original ? entry->original_next : entry->notifying_next;
    return entry;
}
static Word automatic_key_visible_class(Word object) {
    Word cls=read_word(object);pthread_mutex_lock(&automatic_key_mutex);
    struct AutomaticKeyClass *entry=automatic_class_locked(cls,0);Word original=entry ? entry->original : cls;
    pthread_mutex_unlock(&automatic_key_mutex);return original;
}
static void automatic_key_release(struct AutomaticKeyObject *binding) {
    if(!binding)return;
    pthread_mutex_lock(&automatic_key_mutex);
    if(--binding->references){pthread_mutex_unlock(&automatic_key_mutex);return;}
    struct AutomaticKeyObject **slot=&automatic_key_objects[automatic_key_bucket(binding->object_id)];
    while(*slot && *slot!=binding)slot=&(*slot)->next;
    if(*slot)*slot=binding->next;
    if(binding->object){Word expected=binding->cls->notifying;__atomic_compare_exchange_n((Word *)binding->object,&expected,binding->cls->original,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);}
    pthread_mutex_unlock(&automatic_key_mutex);free(binding);
}
static void automatic_key_publish(struct KeyObserver *item,struct AutomaticKeyClass *cls) {
    struct AutomaticKeyObject *fresh=calloc(1,sizeof(*fresh));if(!fresh)stop("Allocation failed","KVO object binding");
    Word object=item->object_id;
    pthread_mutex_lock(&automatic_key_mutex);
    Word current=__atomic_load_n((Word *)object,__ATOMIC_ACQUIRE);
    if(current!=cls->original && current!=cls->notifying){pthread_mutex_unlock(&automatic_key_mutex);free(fresh);stop("Object class changed during KVO registration","addObserver:");}
    unsigned bucket=automatic_key_bucket(object);struct AutomaticKeyObject *binding=automatic_key_objects[bucket];
    while(binding && binding->object!=object)binding=binding->next;
    if(binding && (binding->cls!=cls || binding->references==UINT_MAX)){pthread_mutex_unlock(&automatic_key_mutex);free(fresh);stop("Invalid automatic observation binding","addObserver:");}
    if(current==cls->original && !__atomic_compare_exchange_n((Word *)object,&current,cls->notifying,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
        pthread_mutex_unlock(&automatic_key_mutex);free(fresh);stop("Object class changed during KVO registration","addObserver:");
    }
    if(!binding){binding=fresh;fresh=NULL;binding->object_id=binding->object=object;binding->cls=cls;binding->next=automatic_key_objects[bucket];automatic_key_objects[bucket]=binding;}
    ++binding->references;item->automatic=binding;
    pthread_mutex_lock(&key_observers_mutex);
    item->active=1;key_observer_retain(item);item->next=key_observers;key_observers=item;
    pthread_mutex_unlock(&key_observers_mutex);pthread_mutex_unlock(&automatic_key_mutex);free(fresh);
}
static void automatic_key_dealloc(Word object,const char *selector) {
    Word original=automatic_key_visible_class(object);
    pthread_mutex_lock(&automatic_key_mutex);
    for(struct AutomaticKeyObject *binding=automatic_key_objects[automatic_key_bucket(object)];binding;binding=binding->next)
        if(binding->object==object)binding->object=0;
    __atomic_store_n((Word *)object,original,__ATOMIC_RELEASE);
    pthread_mutex_unlock(&automatic_key_mutex);
    key_observers_remove_object(object);
    Method destroy=find_implementation(object,selector);
    if(!destroy || destroy==(Method)automatic_key_dealloc)stop("Original object deallocation is unavailable","Automatic KVO");
    destroy(object,selector,0,0,0,0);
}
static struct AutomaticKeyClass *automatic_key_class_prepare(Word original) {
    pthread_mutex_lock(&automatic_key_mutex);
    struct AutomaticKeyClass *entry=automatic_class_locked(original,1);
    if(entry){
        while(entry->state==1 && !pthread_equal(entry->creator,pthread_self()))pthread_cond_wait(&automatic_key_condition,&automatic_key_mutex);
        unsigned state=entry->state;pthread_mutex_unlock(&automatic_key_mutex);
        if(state!=2)stop(state==1 ? "Recursive KVO class creation" : "KVO class creation previously failed","Automatic KVO");
        return entry;
    }
    entry=calloc(1,sizeof(*entry));
    if(!entry){pthread_mutex_unlock(&automatic_key_mutex);stop("Allocation failed","KVO class");}
    entry->original=original;entry->state=1;entry->creator=pthread_self();unsigned bucket=automatic_key_bucket(original);
    entry->original_next=automatic_original_classes[bucket];automatic_original_classes[bucket]=entry;
    pthread_mutex_unlock(&automatic_key_mutex);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        char name[96];snprintf(name,sizeof(name),"I2AKVONotifying_%lx",original);
        entry->notifying=allocate_class_pair(original,name,0);
        if(!entry->notifying || !add_class_method(entry->notifying,"class",(Method)automatic_key_visible_class,"#16@0:8") ||
           !add_class_method(entry->notifying,"dealloc",(Method)automatic_key_dealloc,"v16@0:8"))stop("KVO subclass creation failed",name);
        dynamic_class(entry->notifying)->initialization=2;register_class_pair(entry->notifying);
    }
    active_guest_call_boundary=call.previous;
    pthread_mutex_lock(&automatic_key_mutex);
    if(!failed){bucket=automatic_key_bucket(entry->notifying);entry->notifying_next=automatic_notifying_classes[bucket];automatic_notifying_classes[bucket]=entry;}
    entry->state=failed ? 3 : 2;pthread_cond_broadcast(&automatic_key_condition);pthread_mutex_unlock(&automatic_key_mutex);
    if(failed)propagate_guest_failure();return entry;
}
static struct AutomaticKeyClass *automatic_key_prepare(Word object,const struct KeyName *name) {
    Word key=name->string;
    Word original=automatic_key_visible_class(object);
    struct MetalLifetime *life=metal_object_lifetime(object);
    if((life && !(life->flags&MANAGED_NATIVE)) || host_symbol(original) || (!in_image(original) && !dynamic_class(original)))
        stop("Automatic KVO requires an original Objective-C instance","addObserver:");
    if(in_image(original) && (read_word(original+32)&3))stop("Automatic KVO for Swift class layouts is unavailable","addObserver:");
    initialize_guest_class(original);
    const char *selector=key_accessor(object,key,1,"Automatic KVO");
    if(!selector && !key_direct_ivar(object,key,1,"Automatic KVO"))stop("Automatic KVO requires a setter or declared ivar",string_bytes(key,"Automatic KVO"));
    struct AutomaticKeyClass *cls=automatic_key_class_prepare(original);
    if(!selector)return cls;
    pthread_mutex_lock(&automatic_key_mutex);struct AutomaticKeySetter *cached=cls->setters;
    while(cached && strcmp(cached->selector,selector))cached=cached->next;
    int matching=cached && key_name_equal(&cached->key,name);pthread_mutex_unlock(&automatic_key_mutex);
    if(cached){if(!matching)stop("Automatic setter maps to conflicting keys",selector);return cls;}
    struct AutomaticKeySetter *candidate=calloc(1,sizeof(*candidate));if(!candidate)stop("Allocation failed","KVO setter");
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);volatile int published=0;
    if(!failed){
        candidate->selector=selector;candidate->record=(void *)instance_method(original,selector);
        if(!candidate->record || !candidate->record->types)stop("Automatic KVO requires a declared setter signature",selector);
        candidate->types=candidate->record->types;
        candidate->signature=signature_create_owned(external_class("_OBJC_CLASS_$_NSMethodSignature"),"Automatic KVO",candidate->record->types);
        struct SignatureState *type=signature_state(candidate->signature);
        if(type->result.code!='v' || type->count!=3 || type->arguments[0].size!=sizeof(Word) || type->arguments[1].code!=':' || !type->arguments[2].size)
            stop("Unsupported automatic KVO setter signature",selector);
        candidate->key=key_name_create(key,"Automatic KVO");
        pthread_mutex_lock(&automatic_key_mutex);
        struct AutomaticKeySetter *previous=cls->setters;
        while(previous && strcmp(previous->selector,selector))previous=previous->next;
        int conflict=previous && !key_name_equal(&previous->key,&candidate->key),added=previous!=NULL;
        if(!previous){
            added=add_class_method(cls->notifying,selector,(Method)automatic_key_message,candidate->record->types);
            if(added){candidate->epoch=__atomic_load_n(&method_cache_epoch,__ATOMIC_ACQUIRE);candidate->next=cls->setters;cls->setters=candidate;published=1;}
        }
        pthread_mutex_unlock(&automatic_key_mutex);
        if(conflict)stop("Automatic setter maps to conflicting keys",selector);
        if(!added)stop("Automatic KVO setter registration failed",selector);
    }
    active_guest_call_boundary=call.previous;
    if(!published){metal_object_release(candidate->signature);key_name_dispose(candidate->key);free(candidate);}
    if(failed)propagate_guest_failure();return cls;
}
static int automatic_key_interested(Word object,Word key) {
    if(in_image(read_word(object)))return 0;
    pthread_mutex_lock(&automatic_key_mutex);int notifying=automatic_class_locked(read_word(object),0)!=NULL;pthread_mutex_unlock(&automatic_key_mutex);
    if(!notifying)return 0;
    struct KeyName name=key_name_create(key,"Automatic KVO");key_observers_prune();int interested=0;
    pthread_mutex_lock(&key_observers_mutex);
    for(struct KeyObserver *item=key_observers;item;item=item->next)
        if(item->automatic && item->object_id==object && key_name_equal(&item->key,&name)){interested=1;break;}
    pthread_mutex_unlock(&key_observers_mutex);key_name_dispose(name);
    return interested;
}
static struct KeyChange *automatic_key_begin(Word object,Word key) { return automatic_key_interested(object,key) ? key_change_begin(object,"Automatic KVO",key,1) : NULL; }
static void automatic_key_end(struct KeyChange *change,int aborted) {
    if(!change)return;
    key_change_unlink(change);
    struct KeyChangeUnwind unwind={.change=change,.saved=key_delivery_details};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_change_unwind,.unwind_state=&unwind};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed && !aborted)key_change_complete(change->object,"Automatic KVO",&change->key,change);
    active_guest_call_boundary=call.previous;key_change_release(change);
    if(failed)propagate_guest_failure();
}
static Method automatic_key_implementation(struct AutomaticKeyClass *cls,struct AutomaticKeySetter *setter) {
    unsigned epoch=__atomic_load_n(&method_cache_epoch,__ATOMIC_ACQUIRE);
    pthread_mutex_lock(&automatic_key_mutex);struct MethodRecord *record=setter->record;int current=setter->epoch==epoch;pthread_mutex_unlock(&automatic_key_mutex);
    if(!current){
        record=(void *)instance_method(cls->original,setter->selector);
        if(!record || !record->types || strcmp(record->types,setter->types))stop("Observed setter signature changed",setter->selector);
        pthread_mutex_lock(&automatic_key_mutex);setter->record=record;setter->epoch=epoch;pthread_mutex_unlock(&automatic_key_mutex);
    }
    Method implementation=__atomic_load_n(&record->implementation,__ATOMIC_ACQUIRE);
    if(!implementation || implementation==(Method)automatic_key_message)stop("Invalid original KVO setter",setter->selector);
    if(runtime_extension.wrap_method)implementation=runtime_extension.wrap_method(implementation);
    if(!implementation || implementation==(Method)automatic_key_message)stop("Invalid wrapped KVO setter",setter->selector);
    return implementation;
}
struct AutomaticKeyUnwind { volatile Word *invocation;struct KeyChange *volatile *change; };
static void automatic_frame_unwind(void *pointer) {
    struct AutomaticKeyUnwind *state=pointer;
    if(*state->change)automatic_key_end(*state->change,1);
    metal_object_release(*state->invocation);
}
__attribute__((used,noinline)) static void automatic_key_frame(struct ForwardFrame *frame,const unsigned char *stack) {
    Word object=frame->integers[0];const char *selector=(void *)frame->integers[1];Word isa=read_word(object);
    pthread_mutex_lock(&automatic_key_mutex);
    struct AutomaticKeyClass *cls=automatic_class_locked(isa,0);if(!cls)cls=automatic_class_locked(isa,1);
    struct AutomaticKeySetter *setter=cls ? cls->setters : NULL;
    while(setter && strcmp(setter->selector,selector))setter=setter->next;
    pthread_mutex_unlock(&automatic_key_mutex);
    if(!setter)stop("Missing automatic KVO setter",selector);
    volatile Word invocation=0;struct KeyChange *volatile change=NULL;
    struct AutomaticKeyUnwind unwind={&invocation,&change};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=automatic_frame_unwind,.unwind_state=&unwind};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        Method implementation=automatic_key_implementation(cls,setter);
        invocation=invocation_create_owned(external_class("_OBJC_CLASS_$_NSInvocation"),"Automatic KVO",setter->signature);
        struct InvocationState *state=invocation_state(invocation);forwarding_arguments(frame,stack,state);
        struct SignatureState *signature=signature_state(state->signature);
        for(size_t i=0;i<signature->count;++i)if(signature->arguments[i].code=='@'){
            invocation_owned_argument(signature->arguments+i,state->arguments[i],1);state->owned[i]=1;
        }
        change=automatic_key_begin(object,setter->key.string);
        invocation_invoke_method(invocation,implementation);
        struct KeyChange *completed=change;change=NULL;automatic_key_end(completed,0);
    }
    active_guest_call_boundary=call.previous;if(change)automatic_key_end(change,1);
    if(invocation)metal_object_release(invocation);if(failed)propagate_guest_failure();
}
__attribute__((naked)) static void automatic_key_message(void) {
    __asm__ volatile(
        "sub sp,sp,#256\n .cfi_def_cfa_offset 256\n .cfi_offset 30,-184\n stp x0,x1,[sp]\n stp x2,x3,[sp,#16]\n stp x4,x5,[sp,#32]\n"
        "stp x6,x7,[sp,#48]\n stp x8,x30,[sp,#64]\n stp q0,q1,[sp,#80]\n stp q2,q3,[sp,#112]\n"
        "stp q4,q5,[sp,#144]\n stp q6,q7,[sp,#176]\n mov x0,sp\n add x1,sp,#256\n bl automatic_key_frame\n"
        "ldp x8,x30,[sp,#64]\n add sp,sp,#256\n ret\n");
}
static Word automatic_key_default(Word cls,const char *selector,Word key) { return 1; }
