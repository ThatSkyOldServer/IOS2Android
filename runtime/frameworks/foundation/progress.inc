/* Parents own unfinished children; current scopes retain independently. */
struct Progress;
struct ProgressChild { struct Progress *child;int64_t units;long double fraction;struct ProgressChild *next; };
static pthread_mutex_t progress_tree_mutex=PTHREAD_MUTEX_INITIALIZER;
struct ProgressInfo { struct GuestMap *map; unsigned references; };
struct ProgressValues { int64_t total,completed; unsigned cancellable,pausable,cancelled,paused;long double children; };
struct Progress {
    Word isa,cancellation,pausing,resuming;
    struct ProgressValues values;
    struct ProgressInfo *info;
    struct Progress *parent;
    struct ProgressChild *children;
    pthread_mutex_t mutex;
    struct MetalLifetime lifetime;
};
static void progress_add_child(struct Progress *,const char *,struct Progress *,int64_t);
static void progress_parent_update(struct Progress *);
static void progress_control(struct Progress *,const char *);
struct ProgressScope { struct Progress *progress;int64_t units;int child_added;struct ProgressScope *previous; };
static pthread_key_t progress_current_key;
static pthread_once_t progress_current_once=PTHREAD_ONCE_INIT;
static void progress_scope_cleanup(void *pointer) {
    struct ProgressScope *scope=pointer;
    while(scope){struct ProgressScope *previous=scope->previous;metal_object_release((Word)scope->progress);free(scope);scope=previous;}
}
static void progress_current_initialize(void) { if(pthread_key_create(&progress_current_key,progress_scope_cleanup))stop("Progress TLS unavailable","NSProgress"); }
static struct ProgressScope *progress_scope(void) { pthread_once(&progress_current_once,progress_current_initialize);return pthread_getspecific(progress_current_key); }
static struct ProgressInfo *progress_info_create(struct GuestMap *map) {
    struct ProgressInfo *info=calloc(1,sizeof(*info));
    if (!info) stop("Allocation failed","NSProgress userInfo");
    info->map=map; info->references=1; return info;
}
static void progress_info_release(struct ProgressInfo *info) {
    if (info && __atomic_fetch_sub(&info->references,1,__ATOMIC_ACQ_REL)==1) { map_destroy(info->map); free(info); }
}
static struct ProgressInfo *progress_info_hold(struct Progress *p) {
    pthread_mutex_lock(&p->mutex); struct ProgressInfo *info=p->info;
    __atomic_add_fetch(&info->references,1,__ATOMIC_RELAXED); pthread_mutex_unlock(&p->mutex); return info;
}
static void progress_destroy(Word object) {
    struct Progress *p=(void *)object;
    key_observers_remove_object(object);
    pthread_mutex_lock(&progress_tree_mutex);struct ProgressChild *children=p->children;p->children=NULL;
    for(struct ProgressChild *edge=children;edge;edge=edge->next)edge->child->parent=NULL;
    pthread_mutex_unlock(&progress_tree_mutex);
    while(children){struct ProgressChild *next=children->next;metal_object_release((Word)children->child);free(children);children=next;}
    progress_info_release(p->info);
    _Block_release((void *)p->cancellation); _Block_release((void *)p->pausing); _Block_release((void *)p->resuming);
    pthread_mutex_destroy(&p->mutex); free(p);
}
static Word progress_allocate(Word cls) {
    if (cls!=external_class("_OBJC_CLASS_$_NSProgress")) stop("NSProgress subclass layout unavailable","alloc");
    struct Progress *p=calloc(1,sizeof(*p));
    if (!p) stop("Allocation failed","NSProgress");
    p->isa=cls; p->values.cancellable=1;
    if (pthread_mutex_init(&p->mutex,NULL)) { free(p); stop("Progress lock unavailable","NSProgress"); }
    p->info=progress_info_create((void *)empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary")));
    metal_lifetime_init((Word)p,offsetof(struct Progress,lifetime),progress_destroy); return (Word)p;
}
static Word progress_init(struct Progress *p,const char *selector,Word parent,Word info) {
    struct ProgressScope *scope=progress_scope();
    if(parent && (!scope || (Word)scope->progress!=parent))stop("Progress parent must be current on this thread",selector);
    if (info) {
        struct ProgressInfo *copy=progress_info_create((void *)map_copy((void *)info,"mutableCopy"));
        pthread_mutex_lock(&p->mutex); struct ProgressInfo *old=p->info; p->info=copy; pthread_mutex_unlock(&p->mutex);
        progress_info_release(old);
    }
    if(parent){scope->child_added=1;progress_add_child((void *)parent,selector,p,scope->units);}
    return (Word)p;
}
static struct ProgressValues progress_values(struct Progress *p) {
    pthread_mutex_lock(&progress_tree_mutex); struct ProgressValues values=p->values; pthread_mutex_unlock(&progress_tree_mutex); return values;
}
static int progress_indeterminate(struct ProgressValues values) { return values.completed<0 || values.total<0 || (!values.completed && !values.total); }
static int progress_finished(struct ProgressValues values) { return !progress_indeterminate(values) && (long double)values.completed+values.children>=values.total; }
static double progress_fraction_value(struct ProgressValues values) { return progress_indeterminate(values) ? 0 : !values.total ? 1 : (double)(((long double)values.completed+values.children)/values.total); }
static double progress_fraction(struct Progress *p) { return progress_fraction_value(progress_values(p)); }
static int64_t progress_count(struct Progress *p,const char *selector) { struct ProgressValues values=progress_values(p); return !strcmp(selector,"totalUnitCount") ? values.total : values.completed; }
static Word progress_property(struct Progress *p,const char *selector) {
    struct ProgressValues values=progress_values(p);
    return !strcmp(selector,"isCancellable") ? values.cancellable : !strcmp(selector,"isPausable") ? values.pausable :
        !strcmp(selector,"isCancelled") ? values.cancelled : !strcmp(selector,"isPaused") ? values.paused :
        !strcmp(selector,"isFinished") ? progress_finished(values) : progress_indeterminate(values);
}
enum ProgressField { PROGRESS_TOTAL,PROGRESS_COMPLETED,PROGRESS_CANCELLABLE,PROGRESS_PAUSABLE,PROGRESS_CANCELLED,PROGRESS_PAUSED };
static const char *progress_field_name(unsigned field) {
    static const char *names[]={"totalUnitCount","completedUnitCount","cancellable","pausable","cancelled","paused"};
    return names[field];
}
static int64_t progress_field_value(struct ProgressValues values,unsigned field) {
    switch(field) {
    case PROGRESS_TOTAL:return values.total;
    case PROGRESS_COMPLETED:return values.completed;
    case PROGRESS_CANCELLABLE:return values.cancellable;
    case PROGRESS_PAUSABLE:return values.pausable;
    case PROGRESS_CANCELLED:return values.cancelled;
    default:return values.paused;
    }
}
static Word progress_box(struct ProgressValues values,unsigned field,unsigned dependent) {
    if (dependent==1) return real_number_factory(external_class("_OBJC_CLASS_$_NSNumber"),"numberWithDouble:",progress_fraction_value(values));
    if (dependent==2) return number_bool(external_class("_OBJC_CLASS_$_NSNumber"),"KVO",progress_finished(values));
    if (dependent==3) return number_bool(external_class("_OBJC_CLASS_$_NSNumber"),"KVO",progress_indeterminate(values));
    if (field<=PROGRESS_COMPLETED) return number_integer((Word)progress_field_value(values,field));
    return number_bool(external_class("_OBJC_CLASS_$_NSNumber"),"KVO",progress_field_value(values,field)!=0);
}
struct ProgressChange { struct KeyName keys[4]; Word old[4];struct KeyChange links[4]; unsigned interested[4],count;struct Progress *owner;struct ProgressChild *retired; };
static void progress_change_prepare(struct ProgressChange *change,struct Progress *p,struct ProgressValues old,unsigned field) {
    const char *names[]={progress_field_name(field),"fractionCompleted","finished","indeterminate"};
    change->count=field<=PROGRESS_COMPLETED ? 4 : 1;
    for (unsigned i=0;i<change->count;++i) {
        change->interested[i]=key_observers_interested((Word)p,names[i]);
        if (!change->interested[i]) continue;
        change->keys[i]=key_name_create(copy_string(names[i]),"NSProgress notification");
        change->old[i]=sequence_item_reference(progress_box(old,field,i),"retain");
        change->links[i].object=(Word)p;change->links[i].key=change->keys[i];key_links_capture(&change->links[i]);
    }
}
static void progress_change_dispose(struct ProgressChange *change) {
    for (unsigned i=0;i<change->count;++i) { key_link_changes_release(change->links[i].linked);sequence_item_reference(change->old[i],"release"); key_name_dispose(change->keys[i]); }
}
static void progress_change_release(void *pointer) {
    struct ProgressChange *change=pointer;progress_change_dispose(change);
    if(change->retired){metal_object_release((Word)change->retired->child);free(change->retired);}
    metal_object_release((Word)change->owner);free(change);
}
static void progress_change_prior(struct ProgressChange *change,struct Progress *p) {
    for (unsigned i=0;i<change->count;++i)
        if (change->interested[i]) { key_observers_emit((Word)p,&change->keys[i],change->old[i],0,1);key_links_notify(&change->links[i],1); }
}
static void progress_change_after(struct ProgressChange *change,struct Progress *p,struct ProgressValues values,unsigned field) {
    for (unsigned i=change->count;i>0;--i)
        if (change->interested[i-1]) { key_observers_emit((Word)p,&change->keys[i-1],change->old[i-1],progress_box(values,field,i-1),0);key_links_notify(&change->links[i-1],0); }
}
static void progress_mutate(struct Progress *p,unsigned field,int64_t value) {
    struct ProgressValues old=progress_values(p);
    if (progress_field_value(old,field)==value) return;
    metal_object_retain((Word)p);
    struct ProgressChange *change=calloc(1,sizeof(*change));
    if (!change) { metal_object_release((Word)p); stop("Allocation failed","NSProgress change"); }
    change->owner=p;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=progress_change_release,.unwind_state=change}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        progress_change_prepare(change,p,old,field); progress_change_prior(change,p);
        /* Release the tree mutex before invoking observers to avoid lock inversion. */
        pthread_mutex_lock(&progress_tree_mutex);
        switch(field) {
        case PROGRESS_TOTAL:p->values.total=value;break;
        case PROGRESS_COMPLETED:p->values.completed=value;break;
        case PROGRESS_CANCELLABLE:p->values.cancellable=value!=0;break;
        case PROGRESS_PAUSABLE:p->values.pausable=value!=0;break;
        case PROGRESS_CANCELLED:p->values.cancelled=value!=0;break;
        default:p->values.paused=value!=0;break;
        }
        struct ProgressValues current=p->values; pthread_mutex_unlock(&progress_tree_mutex);
        progress_change_after(change,p,current,field);
        if(field<=PROGRESS_COMPLETED)progress_parent_update(p);
    }
    active_guest_call_boundary=call.previous;
    progress_change_release(change);
    if (failed) propagate_guest_failure();
}
static void progress_set_count(struct Progress *p,const char *selector,int64_t count) { progress_mutate(p,!strcmp(selector,"setTotalUnitCount:") ? PROGRESS_TOTAL : PROGRESS_COMPLETED,count); }
static void progress_parent_update(struct Progress *child) {
    pthread_mutex_lock(&progress_tree_mutex);
    struct Progress *parent=child->parent;
    if(parent && !managed_try_retain((Word)parent))parent=NULL;
    pthread_mutex_unlock(&progress_tree_mutex);if(!parent)return;
    struct ProgressChange *change=calloc(1,sizeof(*change));if(!change){metal_object_release((Word)parent);stop("Allocation failed","Progress parent change");}
    change->owner=parent;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=progress_change_release,.unwind_state=change};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        progress_change_prepare(change,parent,progress_values(parent),PROGRESS_COMPLETED);progress_change_prior(change,parent);
        pthread_mutex_lock(&progress_tree_mutex);
        struct ProgressChild **slot=&parent->children;while(*slot && (*slot)->child!=child)slot=&(*slot)->next;
        struct ProgressChild *edge=*slot;
        if(edge){
            long double fraction=progress_fraction_value(child->values);if(fraction<0)fraction=0;if(fraction>1)fraction=1;
            if(fraction>=1 && parent->values.completed<=INT64_MAX-edge->units){
                parent->values.completed+=edge->units;*slot=edge->next;child->parent=NULL;change->retired=edge;
            }else edge->fraction=fraction;
            parent->values.children=0;for(struct ProgressChild *item=parent->children;item;item=item->next)parent->values.children+=item->fraction*item->units;
        }
        struct ProgressValues current=parent->values;pthread_mutex_unlock(&progress_tree_mutex);
        progress_change_after(change,parent,current,PROGRESS_COMPLETED);progress_parent_update(parent);
    }
    active_guest_call_boundary=call.previous;progress_change_release(change);if(failed)propagate_guest_failure();
}
static void progress_add_child(struct Progress *parent,const char *selector,struct Progress *child,int64_t units) {
    Word cls=external_class("_OBJC_CLASS_$_NSProgress");
    if(!parent || parent->isa!=cls || !child || child->isa!=cls || units<0)stop("Invalid progress parent, child or pending units",selector);
    struct ProgressChild *edge=calloc(1,sizeof(*edge));if(!edge)stop("Allocation failed",selector);
    edge->child=child;edge->units=units;metal_object_retain((Word)child);
    pthread_mutex_lock(&progress_tree_mutex);
    int invalid=child->parent!=NULL;for(struct Progress *p=parent;p;p=p->parent)if(p==child)invalid=1;
    if(invalid){pthread_mutex_unlock(&progress_tree_mutex);free(edge);metal_object_release((Word)child);stop("Progress already has a parent or creates a cycle",selector);}
    edge->next=parent->children;parent->children=edge;child->parent=parent;
    int cancelled=parent->values.cancelled,paused=parent->values.paused;
    pthread_mutex_unlock(&progress_tree_mutex);
    if(cancelled)progress_control(child,"cancel");if(paused)progress_control(child,"pause");progress_parent_update(child);
}
static Word progress_current(void) { struct ProgressScope *scope=progress_scope();return scope ? (Word)scope->progress : 0; }
static void progress_become_current(struct Progress *p,const char *selector,int64_t units) {
    if(units<0)stop("Negative progress pending units",selector);
    struct ProgressScope *previous=progress_scope(),*scope=calloc(1,sizeof(*scope));if(!scope)stop("Allocation failed",selector);
    *scope=(struct ProgressScope){(void *)metal_object_retain((Word)p),units,0,previous};
    if(pthread_setspecific(progress_current_key,scope)){metal_object_release((Word)p);free(scope);stop("Progress TLS unavailable",selector);}
}
static void progress_resign_current(struct Progress *p,const char *selector) {
    struct ProgressScope *scope=progress_scope();if(!scope || scope->progress!=p)stop("Unbalanced current progress scope",selector);
    pthread_setspecific(progress_current_key,scope->previous);
    int64_t units=scope->units;int child_added=scope->child_added;free(scope);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=p};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed && !child_added){struct ProgressValues values=progress_values(p);if(values.completed>INT64_MAX-units)stop("Progress unit count overflow",selector);progress_mutate(p,PROGRESS_COMPLETED,values.completed+units);}
    active_guest_call_boundary=call.previous;metal_object_release((Word)p);if(failed)propagate_guest_failure();
}
static void progress_set_property(struct Progress *p,const char *selector,unsigned char value) { progress_mutate(p,!strcmp(selector,"setCancellable:") ? PROGRESS_CANCELLABLE : PROGRESS_PAUSABLE,value!=0); }
static void progress_handler_invoke(void *context) {
    Word block=(Word)context;
    JNIEnv *env=attached_environment("NSProgress callback");
    if ((*env)->PushLocalFrame(env,8)<0) { (*env)->ExceptionClear(env); _Block_release((void *)block); stop("Allocation failed","NSProgress callback"); }
    Word pool=pool_push();
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) ((void (*)(Word))read_word(block+16))(block);
    active_guest_call_boundary=call.previous;
    _Block_release((void *)block); pool_pop(pool); (*env)->PopLocalFrame(env,NULL);
    if (failed) propagate_guest_failure();
}
static void progress_handler_schedule(Word block) {
    if (!block) return;
    void *(*global_queue)(long,unsigned long)=dispatch_export("dispatch_get_global_queue");
    void (*enqueue)(void *,void *,void (*)(void *))=dispatch_export("dispatch_async_f");
    void *queue=global_queue ? global_queue(0,0) : NULL;
    if (!queue || !enqueue) { _Block_release((void *)block); stop("Progress callback queue unavailable","NSProgress"); }
    enqueue(queue,(void *)block,progress_handler_invoke);
}
static void progress_handler_set(struct Progress *p,const char *selector,Word block) {
    if (block && !runtime_block(block)) stop("Invalid progress handler",selector);
    Word copy=block ? (Word)_Block_copy((void *)block) : 0;
    pthread_mutex_lock(&p->mutex);
    Word *slot=!strcmp(selector,"setCancellationHandler:") ? &p->cancellation : !strcmp(selector,"setPausingHandler:") ? &p->pausing : &p->resuming;
    Word old=*slot; *slot=copy;
    struct ProgressValues values=progress_values(p);
    int invoke=slot==&p->cancellation ? values.cancelled : slot==&p->pausing ? values.paused : 0;
    Word pending=invoke && copy ? (Word)_Block_copy((void *)copy) : 0;
    pthread_mutex_unlock(&p->mutex); _Block_release((void *)old); progress_handler_schedule(pending);
}
static Word progress_handler(struct Progress *p,const char *selector) {
    pthread_mutex_lock(&p->mutex);
    Word value=!strcmp(selector,"cancellationHandler") ? p->cancellation : !strcmp(selector,"pausingHandler") ? p->pausing : p->resuming;
    /* Property blocks are already copied; this retain cannot invoke guest capture code. */
    Word held=value ? (Word)_Block_copy((void *)value) : 0;
    pthread_mutex_unlock(&p->mutex);
    if(value && !held)stop("Allocation failed",selector);
    return reference_autorelease(held);
}
struct ProgressControl { struct Progress *owner,**children;size_t count; };
static void progress_control_release(void *pointer) {
    struct ProgressControl *held=pointer;for(size_t i=0;i<held->count;++i)metal_object_release((Word)held->children[i]);
    free(held->children);metal_object_release((Word)held->owner);free(held);
}
static void progress_control(struct Progress *p,const char *selector) {
    int cancel=!strcmp(selector,"cancel"),pause=!strcmp(selector,"pause");struct ProgressValues previous=progress_values(p);
    if(cancel ? previous.cancelled : previous.paused==(unsigned)pause)return;
    struct ProgressControl *held=calloc(1,sizeof(*held));if(!held)stop("Allocation failed",selector);held->owner=(void *)metal_object_retain((Word)p);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=progress_control_release,.unwind_state=held}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        progress_mutate(p,cancel ? PROGRESS_CANCELLED : PROGRESS_PAUSED,cancel || pause);
        pthread_mutex_lock(&p->mutex);
        Word block=cancel ? p->cancellation : pause ? p->pausing : p->resuming;
        block=block ? (Word)_Block_copy((void *)block) : 0;
        pthread_mutex_unlock(&p->mutex); progress_handler_schedule(block);
        pthread_mutex_lock(&progress_tree_mutex);size_t count=0;
        for(struct ProgressChild *edge=p->children;edge;edge=edge->next)++count;
        held->children=count ? calloc(count,sizeof(*held->children)) : NULL;
        if(count && !held->children){pthread_mutex_unlock(&progress_tree_mutex);stop("Allocation failed","Progress children");}
        for(struct ProgressChild *edge=p->children;edge;edge=edge->next)held->children[held->count++]=(void *)metal_object_retain((Word)edge->child);
        pthread_mutex_unlock(&progress_tree_mutex);
        for(size_t i=0;i<held->count;++i)progress_control(held->children[i],selector);
    }
    active_guest_call_boundary=call.previous;progress_control_release(held);
    if (failed) propagate_guest_failure();
}
static Word progress_user_info(struct Progress *p,const char *selector) {
    struct ProgressInfo *info=progress_info_hold(p);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment); Word result=0;
    if (!failed) result=map_copy(info->map,"copy");
    active_guest_call_boundary=call.previous; progress_info_release(info);
    if (failed) propagate_guest_failure();
    return result;
}
struct ProgressInfoChange { struct ProgressInfo *source,*replacement; struct KeyName key;struct KeyChange links; Word old_value,new_value; };
static void progress_set_info(struct Progress *p,const char *selector,Word value,Word key) {
    if (!key) stop("Nil progress user-info key",selector);
    metal_object_retain((Word)p);
    struct ProgressInfoChange *change=calloc(1,sizeof(*change));
    if (!change) { metal_object_release((Word)p); stop("Allocation failed",selector); }
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        int interested=key_observers_interested((Word)p,"userInfo");
        if (interested) {
            change->key=key_name_create(copy_string("userInfo"),selector);
            change->old_value=progress_user_info(p,selector);
            change->links.object=(Word)p;change->links.key=change->key;key_links_capture(&change->links);
            key_observers_emit((Word)p,&change->key,change->old_value,0,1);key_links_notify(&change->links,1);
        }
        for (;;) {
            change->source=progress_info_hold(p);
            change->replacement=progress_info_create((void *)map_copy(change->source->map,"mutableCopy"));
            if (value) map_set(change->replacement->map,selector,value,key); else dictionary_remove(change->replacement->map,selector,key);
            pthread_mutex_lock(&p->mutex);
            int current=p->info==change->source;
            if (current) { __atomic_add_fetch(&change->replacement->references,1,__ATOMIC_RELAXED); p->info=change->replacement; }
            pthread_mutex_unlock(&p->mutex);
            if (current) {
                progress_info_release(change->source); /* old property owner */
                if (interested) change->new_value=map_copy(change->replacement->map,"copy");
                progress_info_release(change->replacement); change->replacement=NULL; break; /* new property owns it */
            }
            progress_info_release(change->replacement); change->replacement=NULL;
            progress_info_release(change->source); change->source=NULL;
        }
        if (interested) { key_observers_emit((Word)p,&change->key,change->old_value,change->new_value,0);key_links_notify(&change->links,0); }
    }
    active_guest_call_boundary=call.previous;
    progress_info_release(change->replacement); progress_info_release(change->source); key_name_dispose(change->key);
    key_link_changes_release(change->links.linked);metal_object_release(change->old_value);metal_object_release(change->new_value);
    free(change); metal_object_release((Word)p);
    if (failed) propagate_guest_failure();
}
static Word progress_discrete(Word cls,const char *selector,int64_t total) { struct Progress *p=(void *)progress_allocate(cls); p->values.total=total; return metal_object_autorelease((Word)p); }
static Word progress_implicit(Word cls,const char *selector,int64_t total) {
    Word object=progress_discrete(cls,selector,total);struct ProgressScope *scope=progress_scope();
    if(scope){scope->child_added=1;progress_add_child(scope->progress,selector,(void *)object,scope->units);}return object;
}
static Word progress_explicit(Word cls,const char *selector,int64_t total,struct Progress *parent,int64_t units) {
    Word object=progress_discrete(cls,selector,total);if(parent)progress_add_child(parent,selector,(void *)object,units);return object;
}
static Word progress_manual_notifications(Word cls,const char *selector,Word key) { return 0; }
static Method progress_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver || strcmp(receiver,"_OBJC_CLASS_$_NSProgress")) return NULL;
    if (class_receiver) {
        if (!strcmp(selector,"alloc") || !strcmp(selector,"allocWithZone:") || !strcmp(selector,"new")) return (Method)progress_allocate;
        if (!strcmp(selector,"discreteProgressWithTotalUnitCount:")) return (Method)progress_discrete;
        if (!strcmp(selector,"progressWithTotalUnitCount:")) return (Method)progress_implicit;
        if (!strcmp(selector,"progressWithTotalUnitCount:parent:pendingUnitCount:")) return (Method)progress_explicit;
        if (!strcmp(selector,"currentProgress")) return (Method)progress_current;
        if (!strcmp(selector,"automaticallyNotifiesObserversForKey:")) return (Method)progress_manual_notifications;
        return NULL;
    }
    if (read_word(object)!=external_class("_OBJC_CLASS_$_NSProgress")) stop("NSProgress subclass layout unavailable",selector);
    if (!strcmp(selector,"init")) return (Method)identity;
    if (!strcmp(selector,"initWithParent:userInfo:")) return (Method)progress_init;
    if (!strcmp(selector,"addChild:withPendingUnitCount:")) return (Method)progress_add_child;
    if (!strcmp(selector,"becomeCurrentWithPendingUnitCount:")) return (Method)progress_become_current;
    if (!strcmp(selector,"resignCurrent")) return (Method)progress_resign_current;
    if (!strcmp(selector,"totalUnitCount") || !strcmp(selector,"completedUnitCount")) return (Method)progress_count;
    if (!strcmp(selector,"setTotalUnitCount:") || !strcmp(selector,"setCompletedUnitCount:")) return (Method)progress_set_count;
    if (!strcmp(selector,"fractionCompleted")) return (Method)progress_fraction;
    if (!strcmp(selector,"isCancellable") || !strcmp(selector,"isPausable") || !strcmp(selector,"isCancelled") || !strcmp(selector,"isPaused") || !strcmp(selector,"isFinished") || !strcmp(selector,"isIndeterminate")) return (Method)progress_property;
    if (!strcmp(selector,"setCancellable:") || !strcmp(selector,"setPausable:")) return (Method)progress_set_property;
    if (!strcmp(selector,"setCancellationHandler:") || !strcmp(selector,"setPausingHandler:") || !strcmp(selector,"setResumingHandler:")) return (Method)progress_handler_set;
    if (!strcmp(selector,"cancellationHandler") || !strcmp(selector,"pausingHandler") || !strcmp(selector,"resumingHandler")) return (Method)progress_handler;
    if (!strcmp(selector,"cancel") || !strcmp(selector,"pause") || !strcmp(selector,"resume")) return (Method)progress_control;
    if (!strcmp(selector,"userInfo")) return (Method)progress_user_info;
    if (!strcmp(selector,"setUserInfoObject:forKey:")) return (Method)progress_set_info;
    return NULL;
}
