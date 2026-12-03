 

struct OperationQueue;
struct Operation {
    Word object, dependencies, blocks, completion, target, argument, name;
    Word invocation,result;
    const char *action;
    void (*cleanup)(void *);
    void *cleanup_context;
    void (*function)(void *);
    void *function_context;
    struct OperationQueue *queue;
    int scheduled, executing, finished, cancelled, enqueued, discard_dependencies;
    long quality;
    struct Operation *next;
};
struct OperationQueue {
    Word object, name, operations, underlying;
    long maximum;
    long quality;
    int main, suspended, failed;
    size_t active;
    struct OperationQueue *next;
};
static pthread_mutex_t operations_mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t operations_condition=PTHREAD_COND_INITIALIZER;
static struct Operation *operation_states;
static Word operation_state_tag;
static struct OperationQueue *operation_queues;
static struct HostObject main_operation_queue;
static _Thread_local struct OperationQueue *active_operation_queue;
static void operation_dispatch_run(void *);
static void key_will_change(Word,const char *,Word),key_did_change(Word,const char *,Word);
struct ScheduledOperation { struct Operation *state; struct OperationQueue *queue; };
/* Registry pins must not invoke guest callbacks while holding the lock. */
struct OperationSnapshot { Word *items; size_t count; };
static void operation_snapshot_release(void *pointer) {
    struct OperationSnapshot *snapshot=pointer;
    for(size_t i=0;i<snapshot->count;++i)metal_root_release(snapshot->items[i]);
    free(snapshot->items);snapshot->items=NULL;snapshot->count=0;
}
static struct OperationSnapshot operation_snapshot_locked(struct Sequence *source) {
    struct OperationSnapshot result={.count=source->count};
    result.items=result.count ? calloc(result.count,sizeof(Word)) : NULL;
    if(result.count && !result.items){pthread_mutex_unlock(&operations_mutex);stop("Allocation failed","Operation snapshot");}
    for(size_t i=0;i<result.count;++i)result.items[i]=metal_root_retain(source->items[i]);
    return result;
}
static void operation_state_dispose(Word object) {
    pthread_mutex_lock(&operations_mutex);
    struct Operation **slot=&operation_states;while(*slot && (*slot)->object!=object)slot=&(*slot)->next;
    struct Operation *state=*slot;if(state)*slot=state->next;
    pthread_mutex_unlock(&operations_mutex);
    if(!state)return;
    struct Sequence *blocks=(void *)state->blocks,*dependencies=(void *)state->dependencies;
    for(size_t i=0;i<blocks->count;++i)_Block_release((void *)blocks->items[i]);
    for(size_t i=0;i<dependencies->count;++i)metal_object_release(dependencies->items[i]);
    sequence_destroy(blocks);sequence_destroy(dependencies);
    _Block_release((void *)state->completion);
    metal_object_release(state->invocation);metal_object_release(state->result);metal_object_release(state->name);
    if(state->cleanup)state->cleanup(state->cleanup_context);
    free(state);
}
static void operation_queue_dispose(Word object) {
    pthread_mutex_lock(&operations_mutex);
    struct OperationQueue **slot=&operation_queues;while(*slot && (*slot)->object!=object)slot=&(*slot)->next;
    struct OperationQueue *queue=*slot;if(queue)*slot=queue->next;
    pthread_mutex_unlock(&operations_mutex);
    if(!queue)return;
    sequence_destroy((void *)queue->operations);metal_object_release(queue->name);
    if(queue->underlying){void (*release)(void *)=dispatch_export("dispatch_release");if(release)release((void *)queue->underlying);}
    free(queue);
}
static void operation_native_dispose(Word object) { operation_state_dispose(object);operation_queue_dispose(object); }
/* Keep zero-count records until unlinking to prevent queue resurrection. */
static void operation_object_destroy(Word object) { object_dispose(object); }
static void operation_queue_destroy(Word object) { object_dispose(object); }

static struct Operation *operation_state(Word object) {
    if (__atomic_load_n((Word *)(object+16),__ATOMIC_ACQUIRE)==(Word)&operation_state_tag) return (void *)read_word(object+8);
    pthread_mutex_lock(&operations_mutex);
    struct Operation *state=read_word(object+16)==(Word)&operation_state_tag ? (void *)read_word(object+8) : NULL;
    if (!state) {
        state=calloc(1,sizeof(*state));
        if (!state) { pthread_mutex_unlock(&operations_mutex); stop("Allocation failed","NSOperation"); }
        state->object=object;
        state->quality=-1;
        state->dependencies=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
        ((struct Sequence *)state->dependencies)->owns_items=0;
        state->blocks=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
        ((struct Sequence *)state->blocks)->owns_items=0; /* Existing block-copy ownership. */
        state->next=operation_states;
        operation_states=state;
        memcpy((void *)(object+8),&state,sizeof(state)); __atomic_store_n((Word *)(object+16),(Word)&operation_state_tag,__ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&operations_mutex);
    return state;
}

static struct OperationQueue *operation_queue(Word object) {
    pthread_mutex_lock(&operations_mutex);
    struct OperationQueue *queue=operation_queues;
    while (queue && queue->object!=object) queue=queue->next;
    if (!queue) {
        queue=calloc(1,sizeof(*queue));
        if (!queue) { pthread_mutex_unlock(&operations_mutex); stop("Allocation failed","NSOperationQueue"); }
        queue->object=object;
        queue->maximum=4;
        queue->quality=-1;
        queue->main=object==(Word)&main_operation_queue;
        if (queue->main) queue->maximum=1;
        queue->operations=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
        /* Do not invoke guest ownership methods under operations_mutex. */
        ((struct Sequence *)queue->operations)->owns_items=0;
        queue->next=operation_queues;
        operation_queues=queue;
    }
    pthread_mutex_unlock(&operations_mutex);
    return queue;
}

static Word operation_finished(Word object) { return __atomic_load_n(&operation_state(object)->finished,__ATOMIC_ACQUIRE); }
static Word operation_executing(Word object) { return __atomic_load_n(&operation_state(object)->executing,__ATOMIC_ACQUIRE); }
static Word operation_cancelled(Word object) { return __atomic_load_n(&operation_state(object)->cancelled,__ATOMIC_ACQUIRE); }
static Word operation_init(Word object) { operation_state(object); return object; }
static Word operation_false(void) { return 0; }
static void operation_quality(Word object,const char *selector,long value) { __atomic_store_n(&operation_state(object)->quality,value,__ATOMIC_RELEASE); }
static Word operation_get_quality(Word object) { return (Word)__atomic_load_n(&operation_state(object)->quality,__ATOMIC_ACQUIRE); }
static void operation_set_name(Word object,const char *selector,Word name) {
    Word copy=name ? text_copy(name,"copy") : 0;struct Operation *state=operation_state(object);
    pthread_mutex_lock(&operations_mutex);Word old=state->name;state->name=copy;pthread_mutex_unlock(&operations_mutex);metal_object_release(old);
}
static Word operation_name(Word object) {
    struct Operation *state=operation_state(object);pthread_mutex_lock(&operations_mutex);Word name=metal_root_retain(state->name);pthread_mutex_unlock(&operations_mutex);return metal_object_autorelease(name);
}
static void queue_quality(Word object,const char *selector,long value) { __atomic_store_n(&operation_queue(object)->quality,value,__ATOMIC_RELEASE); }
static Word queue_get_quality(Word object) { return (Word)__atomic_load_n(&operation_queue(object)->quality,__ATOMIC_ACQUIRE); }

static int dependency_finished(Word object) {
    Method getter=find_implementation(object,"isFinished");
    return getter && (getter(object,"isFinished",0,0,0,0)&255);
}

static Word operation_ready(Word object) {
    if (operation_cancelled(object)) return 1;
    struct Operation *state=operation_state(object);pthread_mutex_lock(&operations_mutex);
    struct OperationSnapshot snapshot=operation_snapshot_locked((void *)state->dependencies);pthread_mutex_unlock(&operations_mutex);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_snapshot_release,.unwind_state=&snapshot};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);Word ready=1;
    if(!failed)for(size_t i=0;i<snapshot.count;++i)if(!dependency_finished(snapshot.items[i])){ready=0;break;}
    active_guest_call_boundary=call.previous;operation_snapshot_release(&snapshot);if(failed)propagate_guest_failure();return ready;
}

static void operation_pump_owned(struct OperationQueue *queue) {
    for (;;) {
        pthread_mutex_lock(&operations_mutex);
        long maximum=queue->main ? 1 : queue->maximum<1 ? 4 : queue->maximum;
        if (queue->suspended || queue->failed || queue->active>=(size_t)maximum) { pthread_mutex_unlock(&operations_mutex); return; }
        struct OperationSnapshot snapshot=operation_snapshot_locked((void *)queue->operations);
        pthread_mutex_unlock(&operations_mutex);
        struct Operation *candidate=NULL;
        GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_snapshot_release,.unwind_state=&snapshot};active_guest_call_boundary=&call;
        int failed=setjmp(call.environment);
        if(!failed)for (size_t index=0;index<snapshot.count;++index) {
            struct Operation *state=operation_state(snapshot.items[index]);
            if (!__atomic_load_n(&state->scheduled,__ATOMIC_ACQUIRE) && !candidate && operation_ready(state->object)) candidate=state;
        }
        active_guest_call_boundary=call.previous;
        if(failed){operation_snapshot_release(&snapshot);propagate_guest_failure();}
        if (!candidate) {operation_snapshot_release(&snapshot);return;}
        struct ScheduledOperation *token=calloc(1,sizeof(*token));
        if(!token){operation_snapshot_release(&snapshot);stop("Allocation failed","Operation callback");}
        pthread_mutex_lock(&operations_mutex);
        maximum=queue->main ? 1 : queue->maximum<1 ? 4 : queue->maximum;
        if (queue->active>=(size_t)maximum || candidate->scheduled || candidate->finished || candidate->queue!=queue || queue->suspended || queue->failed) {
            pthread_mutex_unlock(&operations_mutex);free(token);operation_snapshot_release(&snapshot);return;
        }
        __atomic_store_n(&candidate->scheduled,1,__ATOMIC_RELEASE);
        ++queue->active;
        Word underlying=queue->underlying;
        metal_root_retain(candidate->object);metal_root_retain(queue->object);*token=(struct ScheduledOperation){candidate,queue};
        pthread_mutex_unlock(&operations_mutex);
        operation_snapshot_release(&snapshot);
        if (underlying) {
            void (*enqueue)(void *,void *,void (*)(void *))=dispatch_export("dispatch_async_f");
            if (!enqueue) stop("Dispatch unavailable","NSOperationQueue underlyingQueue");
            enqueue((void *)underlying,token,operation_dispatch_run);
            continue;
        }
        JNIEnv *env=attached_environment("NSOperationQueue scheduling");
        (*env)->CallStaticVoidMethod(env,host_activity_class,schedule_operation_method,(jlong)(Word)token,queue->main);
        if ((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env);
            pthread_mutex_lock(&operations_mutex);queue->failed=1;pthread_cond_broadcast(&operations_condition);pthread_mutex_unlock(&operations_mutex);
            metal_root_release(candidate->object);metal_root_release(queue->object);free(token);
            stop("Operation scheduling failed","Android worker");
        }
    }
}

static void operation_queue_unpin(void *pointer) { metal_root_release(((struct OperationQueue *)pointer)->object); }
static void operation_pump_pinned(struct OperationQueue *queue) {
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_queue_unpin,.unwind_state=queue};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);if(!failed)operation_pump_owned(queue);
    active_guest_call_boundary=call.previous;operation_queue_unpin(queue);if(failed)propagate_guest_failure();
}
static void operation_pump(struct OperationQueue *queue) { metal_root_retain(queue->object);operation_pump_pinned(queue); }
static void operation_pump_all(void) {
    struct OperationSnapshot snapshot={0};pthread_mutex_lock(&operations_mutex);
    for(struct OperationQueue *q=operation_queues;q;q=q->next)++snapshot.count;
    snapshot.items=snapshot.count ? calloc(snapshot.count,sizeof(Word)) : NULL;
    if(snapshot.count && !snapshot.items){pthread_mutex_unlock(&operations_mutex);stop("Allocation failed","Queue snapshot");}
    size_t count=0;for(struct OperationQueue *q=operation_queues;q;q=q->next){Word held=managed_try_retain(q->object);if(held)snapshot.items[count++]=held;}
    snapshot.count=count;pthread_mutex_unlock(&operations_mutex);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_snapshot_release,.unwind_state=&snapshot};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);if(!failed)for(size_t i=0;i<count;++i)operation_pump(operation_queue(snapshot.items[i]));
    active_guest_call_boundary=call.previous;operation_snapshot_release(&snapshot);if(failed)propagate_guest_failure();
}
struct OperationFinish { struct Operation *state; Word completion,queue,dependencies; int queued; void (*cleanup)(void *);void *context; };
static void operation_finish_release(void *pointer) {
    struct OperationFinish *finish=pointer;
    if(finish->cleanup)finish->cleanup(finish->context);
    _Block_release((void *)finish->completion);
    if(finish->dependencies){struct Sequence *items=(void *)finish->dependencies;for(size_t i=0;i<items->count;++i)metal_object_release(items->items[i]);sequence_destroy(items);}
    if(finish->queued)metal_object_release(finish->state->object);
    metal_object_release(finish->queue);metal_root_release(finish->state->object);
}
static void operation_complete(struct Operation *state) {
    pthread_mutex_lock(&operations_mutex);
    if(state->finished){pthread_mutex_unlock(&operations_mutex);return;}
    metal_root_retain(state->object);
    struct OperationFinish finish={.state=state,.completion=state->completion,.cleanup=state->cleanup,.context=state->cleanup_context};
    state->completion=0;state->cleanup=NULL;state->cleanup_context=NULL;
    __atomic_store_n(&state->finished,1,__ATOMIC_RELEASE);__atomic_store_n(&state->executing,0,__ATOMIC_RELEASE);
    if (state->queue) {
        finish.queue=state->queue->object;finish.queued=1;
        if (state->scheduled && state->queue->active) --state->queue->active;
        struct Sequence *items=(void *)state->queue->operations;
        for(size_t i=0;i<items->count;++i) if(items->items[i]==state->object) { memmove(items->items+i,items->items+i+1,(items->count-i-1)*sizeof(Word)); --items->count; ++items->mutation; break; }
        state->queue=NULL;
    }
    /* Prune completed internal dependencies; preserve public dependency lists. */
    if(state->discard_dependencies){finish.dependencies=state->dependencies;state->dependencies=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));((struct Sequence *)state->dependencies)->owns_items=0;}
    pthread_cond_broadcast(&operations_condition);
    pthread_mutex_unlock(&operations_mutex);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_finish_release,.unwind_state=&finish};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed && finish.completion)((void (*)(Word))read_word(finish.completion+16))(finish.completion);
    active_guest_call_boundary=call.previous;operation_finish_release(&finish);
    if(failed)propagate_guest_failure();operation_pump_all();
}

static void operation_main(Word object) {
    struct Operation *state=operation_state(object);
    if (state->function) state->function(state->function_context);
    struct Sequence *blocks=(void *)state->blocks;
    for (size_t index=0;index<blocks->count;++index) {
        Word block=blocks->items[index];
        ((void (*)(Word))read_word(block+16))(block);
    }
    if(state->invocation){invocation_invoke(state->invocation);return;}
    if (state->target && state->action) {
        Method method=find_implementation(state->target,state->action);
        if (!method) stop("Unimplemented operation target",state->action);
        method(state->target,state->action,state->argument,0,0,0);
    }
}

static void operation_start(Word object) {
    struct Operation *state=operation_state(object);
    pthread_mutex_lock(&operations_mutex);
    if(state->finished || state->executing){pthread_mutex_unlock(&operations_mutex);return;}
    __atomic_store_n(&state->executing,1,__ATOMIC_RELEASE);pthread_mutex_unlock(&operations_mutex);
    if (!operation_cancelled(object)) {
        Method main=find_implementation(object,"main");
        if (main) main(object,"main",0,0,0,0);
    }
    operation_complete(state);
}

static void operation_cancel(Word object) { __atomic_store_n(&operation_state(object)->cancelled,1,__ATOMIC_RELEASE);operation_pump_all(); }
static Word operation_snapshot_array(struct OperationSnapshot *snapshot) {
    struct Sequence *result=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_snapshot_release,.unwind_state=snapshot};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed)for(size_t i=0;i<snapshot->count;++i)sequence_add(result,"Operation snapshot",snapshot->items[i]);
    active_guest_call_boundary=call.previous;operation_snapshot_release(snapshot);
    if(failed){sequence_destroy(result);propagate_guest_failure();}return (Word)result;
}
static Word operation_dependencies(Word object) {
    struct Operation *state=operation_state(object);pthread_mutex_lock(&operations_mutex);
    struct OperationSnapshot snapshot=operation_snapshot_locked((void *)state->dependencies);pthread_mutex_unlock(&operations_mutex);return operation_snapshot_array(&snapshot);
}
static void operation_add_dependency(Word object,const char *selector,Word dependency) {
    if (!dependency || object==dependency) stop("Invalid operation dependency",selector);
    struct Operation *state=operation_state(object);metal_object_retain(dependency);int added=0;
    pthread_mutex_lock(&operations_mutex);struct Sequence *items=(void *)state->dependencies;
    if(state->scheduled || state->executing || state->finished){pthread_mutex_unlock(&operations_mutex);metal_object_release(dependency);stop("Cannot change running operation dependencies",selector);}
    size_t i=0;while(i<items->count && items->items[i]!=dependency)++i;
    if(i==items->count){sequence_add(items,selector,dependency);added=1;}
    pthread_mutex_unlock(&operations_mutex);if(!added)metal_object_release(dependency);
}
static void operation_remove_dependency(Word object,const char *selector,Word dependency) {
    struct Operation *state=operation_state(object);int removed=0;pthread_mutex_lock(&operations_mutex);
    struct Sequence *items=(void *)state->dependencies;
    if(state->scheduled || state->executing || state->finished){pthread_mutex_unlock(&operations_mutex);stop("Cannot change running operation dependencies",selector);}
    for(size_t i=0;i<items->count;++i)if(items->items[i]==dependency){memmove(items->items+i,items->items+i+1,(items->count-i-1)*sizeof(Word));--items->count;++items->mutation;removed=1;break;}
    pthread_mutex_unlock(&operations_mutex);if(removed)metal_object_release(dependency);operation_pump_all();
}
static void operation_completion(Word object,const char *selector,Word block) {
    if(block && !runtime_block(block))stop("Invalid completion block",selector);
    Word copy=block ? (Word)_Block_copy((void *)block) : 0;struct Operation *state=operation_state(object);
    pthread_mutex_lock(&operations_mutex);Word old=state->completion;state->completion=copy;pthread_mutex_unlock(&operations_mutex);_Block_release((void *)old);
}
static Word operation_get_completion(Word object) {
    struct Operation *state=operation_state(object);pthread_mutex_lock(&operations_mutex);Word result=state->completion ? (Word)_Block_copy((void *)state->completion) : 0;pthread_mutex_unlock(&operations_mutex);return reference_autorelease(result);
}

static void operation_changed(Word object,const char *selector,Word key) {
    if (!strcmp(string_bytes(key,selector),"isFinished") && dependency_finished(object)) operation_complete(operation_state(object));
}

static void operation_add_block(Word object,const char *selector,Word block) {
    if(!block || !runtime_block(block))stop("Invalid execution block",selector);
    Word copy=(Word)_Block_copy((void *)block);struct Operation *state=operation_state(object);pthread_mutex_lock(&operations_mutex);
    if(state->scheduled || state->executing || state->finished){pthread_mutex_unlock(&operations_mutex);_Block_release((void *)copy);stop("Cannot add block to running operation",selector);}
    sequence_add((void *)state->blocks,selector,copy);pthread_mutex_unlock(&operations_mutex);
}
static Word block_operation(Word cls,const char *selector,Word block) {
    Word object=host_allocate(cls);operation_add_block(object,selector,block);return object;
}
static Word invocation_operation(Word self,const char *selector,Word target,const char *action,Word argument) {
    Word signature=target && action ? signature_for_selector_owned(target,"methodSignatureForSelector:",action) : 0;
    if(!signature)stop("Invalid invocation operation target",selector);
    struct SignatureState *types=signature_state(signature);if(types->count>3 || (types->count==3 && types->arguments[2].code!='@'))stop("Invocation operation needs zero or one object argument",selector);
    struct Operation *state=operation_state(self);
    metal_object_release(state->invocation);state->invocation=0;
    state->target=target; state->action=action; state->argument=argument;
    state->invocation=invocation_create_owned(external_class("_OBJC_CLASS_$_NSInvocation"),selector,signature);
    metal_object_release(signature);
    invocation_target(state->invocation,selector,target);invocation_selector(state->invocation,selector,action);
    if(types->count==3)invocation_set_argument(state->invocation,selector,&argument,2);
    invocation_retain_arguments(state->invocation);
    return self;
}
static Word invocation_operation_init_invocation(Word object,const char *selector,Word invocation) {
    if(!invocation)stop("Nil invocation",selector);invocation_state(invocation);struct Operation *state=operation_state(object);
    Word previous=state->invocation;state->invocation=metal_object_retain(invocation);metal_object_release(previous);state->target=invocation_property(invocation,"target");state->action=(void *)invocation_property(invocation,"selector");
    invocation_retain_arguments(invocation);return object;
}
static Word invocation_operation_get_invocation(Word object) { return operation_state(object)->invocation; }
static Word invocation_operation_result(Word object,const char *selector) {
    struct Operation *state=operation_state(object);if(!operation_finished(object))return 0;
    if(operation_cancelled(object))stop("NSInvocationOperationCancelledException",selector);
    if(!state->invocation)return 0;
    struct InvocationState *v=invocation_state(state->invocation);struct InvocationType *type=&signature_state(v->signature)->result;
    if(type->code=='v')stop("NSInvocationOperationVoidResultException",selector);
    if(type->code=='@' || type->code=='#')return read_word((Word)v->result);
    if(!state->result)state->result=value_encoded(external_class("_OBJC_CLASS_$_NSValue"),selector,v->result,type->encoding);
    return state->result;
}

static Word main_queue(Word cls) { main_operation_queue.isa=cls; return (Word)&main_operation_queue; }
static Word current_operation_queue(Word cls) {
    if (active_operation_queue) return active_operation_queue->object;
    return gettid()==getpid() ? main_queue(cls) : 0;
}
static void queue_set_name(Word self,const char *selector,Word name) {
    Word copy=name ? text_copy(name,"copy") : 0;struct OperationQueue *queue=operation_queue(self);pthread_mutex_lock(&operations_mutex);
    Word old=queue->name;queue->name=copy;pthread_mutex_unlock(&operations_mutex);metal_object_release(old);
}
static Word queue_name(Word self) {
    struct OperationQueue *queue=operation_queue(self);pthread_mutex_lock(&operations_mutex);Word name=metal_root_retain(queue->name);pthread_mutex_unlock(&operations_mutex);return metal_object_autorelease(name);
}
static Word queue_underlying(Word self) {
    struct OperationQueue *queue=operation_queue(self);
    if (queue->main) return (Word)dispatch_export("_dispatch_main_q");
    pthread_mutex_lock(&operations_mutex);
    Word result=queue->underlying;
    pthread_mutex_unlock(&operations_mutex);
    return result;
}
static void queue_set_underlying(Word self,const char *selector,Word value) {
    struct OperationQueue *queue=operation_queue(self);
    if (queue->main) stop("Cannot change main operation queue",selector);
    void (*retain)(void *)=dispatch_export("dispatch_retain"),(*release)(void *)=dispatch_export("dispatch_release");
    if (!retain || !release) stop("Dispatch ownership unavailable",selector);
    pthread_mutex_lock(&operations_mutex);
    if (queue->active || ((struct Sequence *)queue->operations)->count) {
        pthread_mutex_unlock(&operations_mutex); stop("Cannot change nonempty operation queue",selector);
    }
    if (value) retain((void *)value);
    Word previous=queue->underlying; queue->underlying=value;
    pthread_mutex_unlock(&operations_mutex);
    if (previous) release((void *)previous);
}
static void queue_set_maximum(Word self,const char *selector,long maximum) {
    struct OperationQueue *queue=operation_queue(self);
    if (maximum==0 || maximum<-1) stop("Invalid operation concurrency",selector);
    pthread_mutex_lock(&operations_mutex); queue->maximum=maximum; pthread_mutex_unlock(&operations_mutex);
    operation_pump(queue);
}
static Word queue_maximum(Word self) { struct OperationQueue *queue=operation_queue(self);pthread_mutex_lock(&operations_mutex);Word value=queue->maximum;pthread_mutex_unlock(&operations_mutex);return value; }
static void queue_set_suspended(Word self,const char *selector,unsigned char suspended) {
    struct OperationQueue *queue=operation_queue(self);
    pthread_mutex_lock(&operations_mutex); queue->suspended=suspended; pthread_mutex_unlock(&operations_mutex);
    if (!suspended) operation_pump(queue);
}
static Word queue_suspended(Word self) { struct OperationQueue *queue=operation_queue(self);pthread_mutex_lock(&operations_mutex);Word value=queue->suspended;pthread_mutex_unlock(&operations_mutex);return value; }
static Word queue_operations(Word self) {
    struct Sequence *source=(void *)operation_queue(self)->operations;
    pthread_mutex_lock(&operations_mutex);
    struct OperationSnapshot snapshot=operation_snapshot_locked(source);pthread_mutex_unlock(&operations_mutex);return operation_snapshot_array(&snapshot);
}
static void queue_add(Word self,const char *selector,Word object) {
    if(!object)stop("Nil operation",selector);
    const char *base=external_base(read_word(object));
    if(!base || (strcmp(base,"_OBJC_CLASS_$_NSOperation") && strcmp(base,"_OBJC_CLASS_$_NSBlockOperation") && strcmp(base,"_OBJC_CLASS_$_NSInvocationOperation")))stop("Expected NSOperation",selector);
    struct OperationQueue *queue=operation_queue(self);
    struct Operation *state=operation_state(object);
    metal_object_retain(object);metal_object_retain(self);
    pthread_mutex_lock(&operations_mutex);
    if (state->enqueued || state->finished || state->executing) { pthread_mutex_unlock(&operations_mutex);metal_object_release(object);metal_object_release(self);stop("Operation already enqueued or started",selector); }
    state->queue=queue;state->enqueued=1;
    sequence_add((void *)queue->operations,selector,object);
    /* Another pump may finish this operation as soon as we unlock. */
    metal_root_retain(self);
    pthread_mutex_unlock(&operations_mutex);
    operation_pump_pinned(queue);
}
static void schedule_queue_function(Word queue,void (*function)(void *),void *context,void (*cleanup)(void *)) {
    Word object=host_allocate(external_class("_OBJC_CLASS_$_NSOperation")); struct Operation *state=operation_state(object);
    state->function=function; state->function_context=context; state->cleanup=cleanup; state->cleanup_context=context;
    queue_add(queue,"addOperation:",object);
    metal_object_release(object);
}
static void queue_add_block(Word self,const char *selector,Word block) {
    Word object=block_operation(external_class("_OBJC_CLASS_$_NSBlockOperation"),selector,block);queue_add(self,selector,object);metal_object_release(object);
}
static void operation_wait(Word object,const char *selector) {
    struct Operation *state=operation_state(object);
    pthread_mutex_lock(&operations_mutex);
    while (!__atomic_load_n(&state->finished,__ATOMIC_ACQUIRE)) {
        if (state->queue && state->queue->failed) { pthread_mutex_unlock(&operations_mutex); stop("Operation queue failed",selector); }
        if (state->queue && state->queue->main && gettid()==getpid()) { pthread_mutex_unlock(&operations_mutex); stop("Waiting on main-queue operation from main thread",selector); }
        pthread_cond_wait(&operations_condition,&operations_mutex);
    }
    pthread_mutex_unlock(&operations_mutex);
}
static void queue_add_many(Word self,const char *selector,struct Sequence *items,unsigned char wait) {
    struct ArrayView view=array_view((Word)items,selector);
    for (size_t i=0;i<view.count;++i) queue_add(self,selector,array_view_at(&view,i,selector));
    if (wait) for (size_t i=0;i<view.count;++i) operation_wait(array_view_at(&view,i,selector),selector);
}
static void queue_wait_all(Word self,const char *selector) {
    struct OperationQueue *queue=operation_queue(self);pthread_mutex_lock(&operations_mutex);
    while(((struct Sequence *)queue->operations)->count){
        if(queue->failed || (queue->main && gettid()==getpid()) || active_operation_queue==queue){pthread_mutex_unlock(&operations_mutex);stop("Cannot wait on this operation queue",selector);}
        pthread_cond_wait(&operations_condition,&operations_mutex);
    }
    pthread_mutex_unlock(&operations_mutex);
}
static void queue_cancel_all(Word self,const char *selector) {
    struct Sequence *items=(void *)queue_operations(self);
    for (size_t i=0;i<items->count;++i) {
        Method cancel=find_implementation(items->items[i],"cancel");
        if (cancel) cancel(items->items[i],"cancel",0,0,0,0);
    }
    sequence_destroy(items);
    operation_pump(operation_queue(self));
}
static Word queue_count(Word self) {
    struct Sequence *items=(void *)queue_operations(self);
    Word count=items->count;
    sequence_destroy(items);
    return count;
}

static Word recursive_lock_init(Word self) {
    struct HostObject *object=(void *)self;
    if (!object->content[0]) {
        pthread_mutex_t *mutex=calloc(1,sizeof(*mutex));
        pthread_mutexattr_t attr;
        if (!mutex) stop("Allocation failed","NSRecursiveLock");
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE);
        int result=pthread_mutex_init(mutex,&attr);
        pthread_mutexattr_destroy(&attr);
        if (result) stop("Recursive lock initialization failed","pthread");
        object->content[0]=(Word)mutex;
    }
    return self;
}
static void recursive_lock(Word self) { recursive_lock_init(self); pthread_mutex_lock((void *)read_word(self+8)); }
static void recursive_unlock(Word self) { pthread_mutex_unlock((void *)read_word(self+8)); }
static Word recursive_try_lock(Word self) { recursive_lock_init(self); return pthread_mutex_trylock((void *)read_word(self+8))==0; }
static void recursive_set_name(struct HostObject *self,const char *selector,Word name) { self->content[1]=name; }
static Word recursive_name(struct HostObject *self) { return self->content[1]; }

struct ConditionState { pthread_mutex_t mutex; pthread_cond_t condition; };
static struct ConditionState *condition_state(Word object) {
    struct HostObject *self=(void *)object;
    Word current=__atomic_load_n(&self->content[0],__ATOMIC_ACQUIRE); if (current) return (void *)current;
    struct ConditionState *state=calloc(1,sizeof(*state)); if (!state) stop("Allocation failed","NSCondition");
    pthread_mutexattr_t attributes; pthread_mutexattr_init(&attributes); pthread_mutexattr_settype(&attributes,PTHREAD_MUTEX_ERRORCHECK);
    int result=pthread_mutex_init(&state->mutex,&attributes); pthread_mutexattr_destroy(&attributes);
    if (result) { free(state); stop("Condition mutex initialization failed",strerror(result)); }
    result=pthread_cond_init(&state->condition,NULL);
    if (result) { pthread_mutex_destroy(&state->mutex); free(state); stop("Condition initialization failed",strerror(result)); }
    Word expected=0;
    if (!__atomic_compare_exchange_n(&self->content[0],&expected,(Word)state,0,__ATOMIC_RELEASE,__ATOMIC_ACQUIRE)) { pthread_cond_destroy(&state->condition); pthread_mutex_destroy(&state->mutex); free(state); return (void *)expected; }
    return state;
}
static Word condition_init(Word object) { condition_state(object); return object; }
static void condition_lock(Word object) { int error=pthread_mutex_lock(&condition_state(object)->mutex); if (error) stop("Lock failed",strerror(error)); }
static void condition_unlock(Word object) { int error=pthread_mutex_unlock(&condition_state(object)->mutex); if (error) stop("Unlock failed",strerror(error)); }
static Word condition_try(Word object) { int error=pthread_mutex_trylock(&condition_state(object)->mutex); if (error && error!=EBUSY) stop("Try lock failed",strerror(error)); return !error; }
static struct timespec condition_deadline(Word date) {
    double seconds=date_seconds(date); if (!isfinite(seconds) || seconds>(double)INT64_MAX/2) stop("Invalid wait deadline","NSDate");
    if (seconds<0) seconds=0;
    double whole=floor(seconds); return (struct timespec){(time_t)whole,(long)((seconds-whole)*1e9)};
}
static Word condition_lock_until(Word object,const char *selector,Word date) { struct timespec until=condition_deadline(date); int error=pthread_mutex_timedlock(&condition_state(object)->mutex,&until); if (error && error!=ETIMEDOUT) stop("Timed lock failed",strerror(error)); return !error; }
static void condition_wait(Word object) { struct ConditionState *state=condition_state(object); int error=pthread_cond_wait(&state->condition,&state->mutex); if (error) stop("Condition wait failed",strerror(error)); }
static Word condition_wait_until(Word object,const char *selector,Word date) { struct ConditionState *state=condition_state(object); struct timespec until=condition_deadline(date); int error=pthread_cond_timedwait(&state->condition,&state->mutex,&until); if (error && error!=ETIMEDOUT) stop("Condition wait failed",strerror(error)); return !error; }
static void condition_signal(Word object,const char *selector) { struct ConditionState *state=condition_state(object); int error=!strcmp(selector,"broadcast") ? pthread_cond_broadcast(&state->condition) : pthread_cond_signal(&state->condition); if (error) stop("Condition signal failed",strerror(error)); }
static void condition_dealloc(struct HostObject *self) {
    struct ConditionState *state=(void *)self->content[0];
    if (state) { int error=pthread_cond_destroy(&state->condition); if (error) stop("Condition still in use",strerror(error)); error=pthread_mutex_destroy(&state->mutex); if (error) stop("Lock still in use",strerror(error)); free(state); }
    free(self);
}

static Method operations_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver) return NULL;
    if (!class_receiver && (!strcmp(receiver,"_OBJC_CLASS_$_NSCondition") || !strcmp(receiver,"_OBJC_CLASS_$_NSLock"))) {
        if (!strcmp(selector,"init")) return (Method)condition_init;
        if (!strcmp(selector,"lock")) return (Method)condition_lock;
        if (!strcmp(selector,"unlock")) return (Method)condition_unlock;
        if (!strcmp(selector,"tryLock")) return (Method)condition_try;
        if (!strcmp(selector,"lockBeforeDate:")) return (Method)condition_lock_until;
        if (!strcmp(selector,"setName:")) return (Method)recursive_set_name;
        if (!strcmp(selector,"name")) return (Method)recursive_name;
        if (!strcmp(selector,"dealloc")) return (Method)condition_dealloc;
        if (!strcmp(receiver,"_OBJC_CLASS_$_NSCondition")) {
            if (!strcmp(selector,"wait")) return (Method)condition_wait;
            if (!strcmp(selector,"waitUntilDate:")) return (Method)condition_wait_until;
            if (!strcmp(selector,"signal") || !strcmp(selector,"broadcast")) return (Method)condition_signal;
        }
    }
    const char *queue_base=external_base(class_receiver ? object : read_word(object));
    if (queue_base && !strcmp(queue_base,"_OBJC_CLASS_$_NSOperationQueue")) {
        if (class_receiver && !strcmp(selector,"mainQueue")) return (Method)main_queue;
        if (class_receiver && !strcmp(selector,"currentQueue")) return (Method)current_operation_queue;
        if (!class_receiver) {
            if (!strcmp(selector,"setQualityOfService:")) return (Method)queue_quality;
            if (!strcmp(selector,"qualityOfService")) return (Method)queue_get_quality;
            if (!strcmp(selector,"setName:")) return (Method)queue_set_name;
            if (!strcmp(selector,"name")) return (Method)queue_name;
            if (!strcmp(selector,"underlyingQueue")) return (Method)queue_underlying;
            if (!strcmp(selector,"setUnderlyingQueue:")) return (Method)queue_set_underlying;
            if (!strcmp(selector,"setMaxConcurrentOperationCount:")) return (Method)queue_set_maximum;
            if (!strcmp(selector,"maxConcurrentOperationCount")) return (Method)queue_maximum;
            if (!strcmp(selector,"setSuspended:")) return (Method)queue_set_suspended;
            if (!strcmp(selector,"isSuspended")) return (Method)queue_suspended;
            if (!strcmp(selector,"addOperation:")) return (Method)queue_add;
            if (!strcmp(selector,"addOperationWithBlock:")) return (Method)queue_add_block;
            if (!strcmp(selector,"addOperations:waitUntilFinished:")) return (Method)queue_add_many;
            if (!strcmp(selector,"cancelAllOperations")) return (Method)queue_cancel_all;
            if (!strcmp(selector,"operationCount")) return (Method)queue_count;
            if (!strcmp(selector,"operations")) return (Method)queue_operations;
            if (!strcmp(selector,"waitUntilAllOperationsAreFinished")) return (Method)queue_wait_all;
        }
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSRecursiveLock") && !class_receiver) {
        if (!strcmp(selector,"init")) return (Method)recursive_lock_init;
        if (!strcmp(selector,"lock")) return (Method)recursive_lock;
        if (!strcmp(selector,"unlock")) return (Method)recursive_unlock;
        if (!strcmp(selector,"tryLock")) return (Method)recursive_try_lock;
        if (!strcmp(selector,"setName:")) return (Method)recursive_set_name;
        if (!strcmp(selector,"name")) return (Method)recursive_name;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSBlockOperation") && class_receiver && !strcmp(selector,"blockOperationWithBlock:")) return (Method)block_operation;
    const char *base=external_base(class_receiver ? object : read_word(object));
    int operation=base && (!strcmp(base,"_OBJC_CLASS_$_NSOperation") || !strcmp(base,"_OBJC_CLASS_$_NSBlockOperation") || !strcmp(base,"_OBJC_CLASS_$_NSInvocationOperation"));
    if (operation && !class_receiver) {
        if (!strcmp(selector,"setName:")) return (Method)operation_set_name;
        if (!strcmp(selector,"name")) return (Method)operation_name;
        if (!strcmp(selector,"setQualityOfService:")) return (Method)operation_quality;
        if (!strcmp(selector,"qualityOfService")) return (Method)operation_get_quality;
        if (!strcmp(selector,"init")) return (Method)operation_init;
        if (!strcmp(selector,"start")) return (Method)operation_start;
        if (!strcmp(selector,"waitUntilFinished")) return (Method)operation_wait;
        if (!strcmp(selector,"main")) return (Method)operation_main;
        if (!strcmp(selector,"cancel")) return (Method)operation_cancel;
        if (!strcmp(selector,"isCancelled")) return (Method)operation_cancelled;
        if (!strcmp(selector,"isFinished")) return (Method)operation_finished;
        if (!strcmp(selector,"isExecuting")) return (Method)operation_executing;
        if (!strcmp(selector,"isReady")) return (Method)operation_ready;
        if (!strcmp(selector,"isAsynchronous") || !strcmp(selector,"isConcurrent")) return (Method)operation_false;
        if (!strcmp(selector,"addDependency:")) return (Method)operation_add_dependency;
        if (!strcmp(selector,"removeDependency:")) return (Method)operation_remove_dependency;
        if (!strcmp(selector,"dependencies")) return (Method)operation_dependencies;
        if (!strcmp(selector,"setCompletionBlock:")) return (Method)operation_completion;
        if (!strcmp(selector,"completionBlock")) return (Method)operation_get_completion;
        if (!strcmp(selector,"addExecutionBlock:")) return (Method)operation_add_block;
        if (!strcmp(selector,"initWithTarget:selector:object:")) return (Method)invocation_operation;
        if(base && !strcmp(base,"_OBJC_CLASS_$_NSInvocationOperation")){
            if(!strcmp(selector,"initWithInvocation:"))return (Method)invocation_operation_init_invocation;
            if(!strcmp(selector,"invocation"))return (Method)invocation_operation_get_invocation;
            if(!strcmp(selector,"result"))return (Method)invocation_operation_result;
        }
        if (!strcmp(selector,"willChangeValueForKey:")) return (Method)key_will_change;
        if (!strcmp(selector,"didChangeValueForKey:")) return (Method)key_did_change;
    }
    return NULL;
}

static void scheduled_operation_release(void *pointer) {
    struct ScheduledOperation *token=pointer;metal_root_release(token->state->object);metal_root_release(token->queue->object);free(token);
}
struct OperationRun { struct ScheduledOperation *scheduled;struct OperationQueue *previous;Word pool;char previous_stage[sizeof(stage)]; };
static void operation_run_release(void *pointer) {
    struct OperationRun *run=pointer;active_operation_queue=run->previous;memcpy(stage,run->previous_stage,sizeof(stage));
    scheduled_operation_release(run->scheduled);pool_pop(run->pool);
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_runOperation)(JNIEnv *env,jobject instance,jlong token) {
    struct ScheduledOperation *scheduled=(void *)(Word)token;struct Operation *state=scheduled->state;
    struct OperationRun run={.scheduled=scheduled,.previous=active_operation_queue,.pool=pool_push()};memcpy(run.previous_stage,stage,sizeof(stage));
    active_operation_queue=scheduled->queue;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=operation_run_release,.unwind_state=&run};
    active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        snprintf(stage,sizeof(stage),"Operation %s",class_name(read_word(state->object)));
        Method start=find_implementation(state->object,"start");
        if (!start) stop("Missing operation start",stage);
        start(state->object,"start",0,0,0,0);
        if (dependency_finished(state->object)) operation_complete(state);
    }
    active_guest_call_boundary=call.previous;
    if (failed) {
        pthread_mutex_lock(&operations_mutex); scheduled->queue->failed=1; pthread_cond_broadcast(&operations_condition); pthread_mutex_unlock(&operations_mutex);
    }
    jstring error=failed ? (*env)->NewStringUTF(env,status) : NULL;
    if(failed){
        GUEST_CALL_BOUNDARY(cleanup_call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&cleanup_call;
        int cleanup_failed=setjmp(cleanup_call.environment);if(!cleanup_failed)operation_complete(state);
        active_guest_call_boundary=cleanup_call.previous;
    }
    operation_run_release(&run);return error;
}
static void operation_dispatch_run(void *context) {
    JNIEnv *env=attached_environment("NSOperationQueue underlyingQueue");
    if ((*env)->PushLocalFrame(env,8)<0) { (*env)->ExceptionClear(env); stop("Allocation failed","NSOperationQueue callback"); }
    jstring failure=HOST_JNI(HostActivity_runOperation)(env,NULL,(jlong)(Word)context);
    if (failure) {
        jclass type=host_class_local(env);
        jmethodID report=type ? (*env)->GetMethodID(env,type,"guestFailure","(Ljava/lang/String;)V") : NULL;
        if (report) host_call_void(env,report,failure);
        if (!report || (*env)->ExceptionCheck(env)) {
            (*env)->ExceptionClear(env); (*env)->PopLocalFrame(env,NULL);
            stop("Operation failure reporting failed","NSOperationQueue underlyingQueue");
        }
    }
    (*env)->PopLocalFrame(env,NULL);
}
