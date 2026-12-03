/* Change records retain registrations; path components use weak watches. */
struct KeyLinkChange { struct KeyObserver *observer;Word old;struct KeyLinkChange *next; };
static Word key_dependencies(Word object,Word key) {
    Word cls=read_word(object);Method generic=find_implementation(cls,"keyPathsForValuesAffectingValueForKey:");
    if(generic){Word result=generic(cls,"keyPathsForValuesAffectingValueForKey:",key,0,0,0);Method count=result ? find_implementation(result,"count") : NULL;
        if(result && !count)stop("Dependent keys must be an NSSet","KVO");return count && count(result,"count",0,0,0,0) ? result : 0;}
    const char *name=string_bytes(key,"Dependent keys");size_t length=strlen(name);
    if(!length || strchr(name,'.'))return 0;
    char *action=malloc(length+32);if(!action)stop("Allocation failed","Dependent keys");
    snprintf(action,length+32,"keyPathsForValuesAffecting%c%s",name[0]>='a' && name[0]<='z' ? name[0]-32 : name[0],name+1);
    Method method=find_implementation(cls,action);Word result=method ? method(cls,action,0,0,0,0) : 0;free(action);
    Method count=result ? find_implementation(result,"count") : NULL;
    if(result && !count)stop("Dependent keys must be an NSSet","KVO");
    return count && count(result,"count",0,0,0,0) ? result : 0;
}
static void key_links_clear(struct KeyObserver *owner) {
    struct KeyObserver *removed=NULL;pthread_mutex_lock(&key_observers_mutex);
    struct KeyObserver **slot=&key_observers;
    while(*slot){struct KeyObserver *item=*slot;if(item->owner!=owner){slot=&item->next;continue;}
        *slot=item->next;__atomic_store_n(&item->active,0,__ATOMIC_RELEASE);item->next=removed;removed=item;}
    pthread_mutex_unlock(&key_observers_mutex);key_observer_release_list(removed);
}
struct KeyDependencyVisit { Word object,key; };
static void key_links_expand(struct KeyObserver *owner,Word object,Word path,struct KeyDependencyVisit *visited,size_t depth) {
    if(!object)return;
    if(depth>=64)stop("Cyclic or excessively deep dependent key path","KVO");
    for(size_t i=0;i<depth;++i)if(visited[i].object==object && dictionary_key_equal(visited[i].key,path))stop("Cyclic dependent keys","KVO");
    visited[depth]=(struct KeyDependencyVisit){object,path};
    struct Sequence *parts=(void *)split_string(path,"KVO path",copy_string("."));
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=parts};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed)for(size_t i=0;i<parts->count && object;++i){
        Word key=parts->items[i],dependencies=key_dependencies(object,key);
        if(dependencies){
            Method all=find_implementation(dependencies,"allObjects");
            if(!all)stop("Dependent keys must be an NSSet","KVO");
            Word values=all(dependencies,"allObjects",0,0,0,0);struct ArrayView view=array_view(values,"Dependent keys");
            for(size_t j=0;j<view.count;++j)key_links_expand(owner,object,array_view_at(&view,j,"Dependent keys"),visited,depth+1);
        }
        /* Computed properties may have dependencies and no setter of their own. */
        if(!dependencies || key_accessor(object,key,1,"KVO") || key_direct_ivar(object,key,1,"KVO")){
            int exists=0;struct KeyName name=key_name_create(key,"KVO");
            pthread_mutex_lock(&key_observers_mutex);
            for(struct KeyObserver *p=key_observers;p;p=p->next)if(p->owner==owner && p->object_id==object && key_name_equal(&p->key,&name)){exists=1;break;}
            pthread_mutex_unlock(&key_observers_mutex);key_name_dispose(name);
            if(!exists && __atomic_load_n(&owner->active,__ATOMIC_ACQUIRE))
                key_observer_release(key_observer_create(object,"KVO component",owner->observer_id,key,8,0,owner));
        }
        if(i+1<parts->count)object=key_value(object,"KVO path",key);
    }
    active_guest_call_boundary=call.previous;sequence_destroy(parts);if(failed)propagate_guest_failure();
}
struct KeyLinksUnwind { struct KeyObserver *owner;Word object,observer; };
static void key_links_unwind(void *pointer) {
    struct KeyLinksUnwind *state=pointer;dictionary_reference(state->observer,"release");dictionary_reference(state->object,"release");
    __atomic_store_n(&state->owner->rebuilding,0,__ATOMIC_RELEASE);
}
static void key_links_rebuild(struct KeyObserver *owner) {
    if(!__atomic_load_n(&owner->active,__ATOMIC_ACQUIRE))return;
    if(__atomic_exchange_n(&owner->rebuilding,1,__ATOMIC_ACQ_REL))stop("Reentrant observation graph replacement","KVO");
    Word object=key_weak_hold(&owner->object),observer=key_weak_hold(&owner->observer);
    struct KeyLinksUnwind unwind={owner,object,observer};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_links_unwind,.unwind_state=&unwind};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){key_links_clear(owner);if(object && observer){struct KeyDependencyVisit visited[64];key_links_expand(owner,object,owner->key.string,visited,0);}}
    active_guest_call_boundary=call.previous;dictionary_reference(observer,"release");dictionary_reference(object,"release");
    __atomic_store_n(&owner->rebuilding,0,__ATOMIC_RELEASE);if(failed)propagate_guest_failure();
}
static void key_link_changes_release(struct KeyLinkChange *change) {
    while(change){struct KeyLinkChange *next=change->next;dictionary_reference(change->old,"release");key_observer_release(change->observer);free(change);change=next;}
}
static void key_links_capture(struct KeyChange *change) {
    pthread_mutex_lock(&key_observers_mutex);
    for(struct KeyObserver *item=key_observers;item;item=item->next){
        if(!item->owner || item->object_id!=change->object || !key_name_equal(&item->key,&change->key))continue;
        struct KeyLinkChange *entry=change->linked;while(entry && entry->observer!=item->owner)entry=entry->next;
        if(entry)continue;
        entry=calloc(1,sizeof(*entry));if(!entry){pthread_mutex_unlock(&key_observers_mutex);stop("Allocation failed","KVO linked change");}
        key_observer_retain(item->owner);entry->observer=item->owner;entry->next=change->linked;change->linked=entry;
    }
    pthread_mutex_unlock(&key_observers_mutex);
    for(struct KeyLinkChange *entry=change->linked;entry;entry=entry->next){
        Word object=key_weak_hold(&entry->observer->object);
        if(object){entry->old=dictionary_reference(key_path_value(object,"KVO old path",entry->observer->key.string),"retain");dictionary_reference(object,"release");}
    }
}
static void key_details_unwind(void *pointer) { key_delivery_details=*(struct KeyChangeDetails *)pointer; }
static void key_links_notify(struct KeyChange *change,int prior) {
    if(!change)return;
    struct KeyChangeDetails saved=key_delivery_details;key_delivery_details=(struct KeyChangeDetails){0};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_details_unwind,.unwind_state=&saved};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed)for(struct KeyLinkChange *entry=change->linked;entry;entry=entry->next){
        struct KeyObserver *item=entry->observer;
        if(!__atomic_load_n(&item->active,__ATOMIC_ACQUIRE) || (prior && !(item->options&8)))continue;
        if(!prior)key_links_rebuild(item);
        Word object=key_weak_hold(&item->object);
        if(object){Word value=prior ? 0 : key_path_value(object,"KVO new path",item->key.string);
            key_observer_deliver(item,entry->old,value,prior,0);dictionary_reference(object,"release");}
    }
    active_guest_call_boundary=call.previous;key_delivery_details=saved;if(failed)propagate_guest_failure();
}
