/* Registry locks protect records; invoke object callbacks only after unlocking. */
struct KeyName { Word string; uint16_t *units; size_t length; };
struct AutomaticKeyClass;
struct AutomaticKeyObject;
struct KeyObserver {
    Word object_id,observer_id,object,observer,context,options;
    struct KeyName key;
    unsigned references,active;
    struct AutomaticKeyObject *automatic;
    struct KeyObserver *owner;
    unsigned linked,rebuilding;
    struct KeyObserver *next;
};
struct KeyLinkChange;
struct KeyChange {
    Word object,old,indexes,collection_before,mutation_objects;
    unsigned kind,set_mutation;
    struct KeyLinkChange *linked;
    struct KeyName key;
    pthread_t thread;
    unsigned references,automatic;
    struct KeyChange *next;
};
static pthread_mutex_t key_observers_mutex=PTHREAD_MUTEX_INITIALIZER;
static struct KeyObserver *key_observers;
static struct KeyChange *key_changes;
static struct AutomaticKeyClass *automatic_key_prepare(Word,const struct KeyName *);
static void automatic_key_publish(struct KeyObserver *,struct AutomaticKeyClass *);
static void automatic_key_release(struct AutomaticKeyObject *);
static struct KeyChange *automatic_key_begin(Word,Word);
static int automatic_key_interested(Word,Word);
static void automatic_key_end(struct KeyChange *,int);
static struct KeyChange *key_change_begin(Word,const char *,Word,unsigned);
static Word automatic_key_default(Word,const char *,Word);
#include "key_value.inc"
static struct KeyName key_name_create(Word key,const char *operation) {
    if (!key || !class_inherits(read_word(key),external_class("_OBJC_CLASS_$_NSString"))) stop("Invalid observation key",operation);
    struct TextView text=text_view(key,operation);
    uint16_t *units=text.length ? malloc(text.length*sizeof(*units)) : NULL;
    if (text.length && !units) { free(text.owned); stop("Allocation failed",operation); }
    if (text.length) memcpy(units,text.units,text.length*sizeof(*units));
    free(text.owned);
    return (struct KeyName){text_from_units(external_class("_OBJC_CLASS_$_NSString"),units,text.length),units,text.length};
}
static int key_name_equal(const struct KeyName *a,const struct KeyName *b) {
    return a->length==b->length && (!a->length || !memcmp(a->units,b->units,a->length*sizeof(*a->units)));
}
static void key_name_dispose(struct KeyName key) { free(key.units); dictionary_reference(key.string,"release"); }
static void key_observer_release(struct KeyObserver *item) {
    if (__atomic_fetch_sub(&item->references,1,__ATOMIC_ACQ_REL)!=1) return;
    automatic_key_release(item->automatic);
    destroy_weak(&item->object); destroy_weak(&item->observer); key_name_dispose(item->key);
    if(item->owner)key_observer_release(item->owner);free(item);
}
static void key_observer_retain(struct KeyObserver *item) {
    unsigned previous=__atomic_fetch_add(&item->references,1,__ATOMIC_RELAXED);
    if (!previous || previous==UINT_MAX) stop("Invalid observation reference count","KVO");
}
static void key_observer_release_list(struct KeyObserver *items) {
    while (items) { struct KeyObserver *next=items->next; key_observer_release(items); items=next; }
}
static void key_observers_prune(void) {
    struct KeyObserver *removed=NULL;
    pthread_mutex_lock(&key_observers_mutex);
    /* Read weak slots under weak_mutex and destroy records after unlocking. */
    pthread_mutex_lock(&weak_mutex);
    struct KeyObserver **slot=&key_observers;
    while (*slot) {
        struct KeyObserver *item=*slot;
        if (item->object && item->observer && (!item->owner || (item->owner->object && item->owner->observer && __atomic_load_n(&item->owner->active,__ATOMIC_ACQUIRE)))) { slot=&item->next; continue; }
        *slot=item->next; __atomic_store_n(&item->active,0,__ATOMIC_RELEASE); item->next=removed; removed=item;
    }
    pthread_mutex_unlock(&weak_mutex); pthread_mutex_unlock(&key_observers_mutex);
    key_observer_release_list(removed);
}
static void key_observer_unlink(struct KeyObserver *item) {
    struct KeyObserver *removed=NULL;
    pthread_mutex_lock(&key_observers_mutex);
    struct KeyObserver **slot=&key_observers;
    while(*slot){
        struct KeyObserver *entry=*slot;
        if(entry!=item && entry->owner!=item){slot=&entry->next;continue;}
        *slot=entry->next;__atomic_store_n(&entry->active,0,__ATOMIC_RELEASE);entry->next=removed;removed=entry;
    }
    pthread_mutex_unlock(&key_observers_mutex);key_observer_release_list(removed);
}
static void key_registration_unwind(void *pointer) { struct KeyObserver *item=pointer;key_observer_unlink(item);key_observer_release(item); }
static Word key_weak_hold(Word *slot) {
    Word value=load_weak_retained(slot);
    return value && !metal_object_lifetime(value) ? dictionary_reference(value,"retain") : value;
}
struct KeyDelivery { Word object,observer,old,value,change; };
struct KeyChangeDetails { Word indexes;unsigned kind; };
static _Thread_local struct KeyChangeDetails key_delivery_details;
static void key_delivery_release(void *pointer) {
    struct KeyDelivery *held=pointer;metal_object_autorelease(held->change);
    dictionary_reference(held->value,"release");dictionary_reference(held->old,"release");
    dictionary_reference(held->observer,"release");dictionary_reference(held->object,"release");free(held);
}
static void key_observer_deliver(struct KeyObserver *item,Word old,Word value,int prior,int initial) {
    if(item->owner)return;
    if (!__atomic_load_n(&item->active,__ATOMIC_ACQUIRE)) return;
    struct KeyDelivery *held=calloc(1,sizeof(*held));
    if (!held) stop("Allocation failed","KVO delivery");
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_delivery_release,.unwind_state=held}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        held->object=key_weak_hold(&item->object); held->observer=key_weak_hold(&item->observer);
        if (held->object && held->observer && __atomic_load_n(&item->active,__ATOMIC_ACQUIRE)) {
            held->old=sequence_item_reference(old,"retain"); held->value=sequence_item_reference(value,"retain");
            struct GuestMap *change=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
            held->change=(Word)change;
            unsigned kind=initial ? 1 : key_delivery_details.kind ? key_delivery_details.kind : 1;
            map_set(change,"KVO",number_integer(kind),copy_string("kind"));
            if(!initial && key_delivery_details.indexes)map_set(change,"KVO",key_delivery_details.indexes,copy_string("indexes"));
            Word null=null_object(external_class("_OBJC_CLASS_$_NSNull"));
            if ((item->options&1) && !prior && kind!=3) map_set(change,"KVO",held->value ? held->value : null,copy_string("new"));
            if ((item->options&2) && !initial && kind!=2) map_set(change,"KVO",held->old ? held->old : null,copy_string("old"));
            if (prior) map_set(change,"KVO",number_bool(external_class("_OBJC_CLASS_$_NSNumber"),"KVO",1),copy_string("notificationIsPrior"));
            const char *selector="observeValueForKeyPath:ofObject:change:context:";
            Method callback=find_implementation(held->observer,selector);
            if (!callback) stop("Missing key-value observer callback",selector);
            /* Delivery owns +1; an observer can retain the dictionary to escape. */
            callback(held->observer,selector,item->key.string,held->object,(Word)change,item->context);
        }
    }
    active_guest_call_boundary=call.previous;
    key_delivery_release(held);
    if (failed) propagate_guest_failure();
}
struct KeySnapshotUnwind { struct KeyObserver **items;size_t count; };
static void key_snapshot_unwind(void *pointer) { struct KeySnapshotUnwind *s=pointer;for(size_t i=0;i<s->count;++i)key_observer_release(s->items[i]);free(s->items); }
static void key_observers_emit(Word object,const struct KeyName *key,Word old,Word value,int prior) {
    key_observers_prune();
    pthread_mutex_lock(&key_observers_mutex);
    size_t count=0;
    for (struct KeyObserver *item=key_observers;item;item=item->next)
        if (!item->linked && item->object_id==object && key_name_equal(key,&item->key) && (!prior || (item->options&8))) ++count;
    struct KeyObserver **items=count ? calloc(count,sizeof(*items)) : NULL;
    if (count && !items) { pthread_mutex_unlock(&key_observers_mutex); stop("Allocation failed","KVO snapshot"); }
    size_t i=0;
    for (struct KeyObserver *item=key_observers;item;item=item->next)
        if (!item->linked && item->object_id==object && key_name_equal(key,&item->key) && (!prior || (item->options&8))) { key_observer_retain(item); items[i++]=item; }
    pthread_mutex_unlock(&key_observers_mutex);
    struct KeySnapshotUnwind unwind={items,count};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_snapshot_unwind,.unwind_state=&unwind}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) for (i=0;i<count;++i) key_observer_deliver(items[i],old,value,prior,0);
    active_guest_call_boundary=call.previous;
    for (i=0;i<count;++i) key_observer_release(items[i]); free(items);
    if (failed) propagate_guest_failure();
}
static int key_observers_interested(Word object,const char *ascii_key) {
    size_t length=strlen(ascii_key);
    key_observers_prune(); int found=0;
    pthread_mutex_lock(&key_observers_mutex);
    for (struct KeyObserver *item=key_observers;item;item=item->next) {
        if (item->object_id!=object || item->key.length!=length) continue;
        size_t i=0;
        while (i<length && item->key.units[i]==(unsigned char)ascii_key[i]) ++i;
        if (i==length) { found=1; break; }
    }
    pthread_mutex_unlock(&key_observers_mutex); return found;
}
static void key_observers_remove_object(Word object) {
    struct KeyObserver *removed=NULL;
    pthread_mutex_lock(&key_observers_mutex);
    struct KeyObserver **slot=&key_observers;
    while (*slot) {
        struct KeyObserver *item=*slot;
        if (item->object_id!=object && item->observer_id!=object && (!item->owner || (item->owner->object_id!=object && item->owner->observer_id!=object))) { slot=&item->next; continue; }
        *slot=item->next; __atomic_store_n(&item->active,0,__ATOMIC_RELEASE); item->next=removed; removed=item;
    }
    pthread_mutex_unlock(&key_observers_mutex); key_observer_release_list(removed);
}
static Word key_dependencies(Word,Word);
static void key_links_rebuild(struct KeyObserver *);
static struct KeyObserver *key_observer_create(Word object,const char *selector,Word observer,Word key,Word options,Word context,struct KeyObserver *owner) {
    if (!object || !observer || options>15) stop("Unsupported KVO registration",selector);
    struct KeyObserver *item=calloc(1,sizeof(*item));
    if (!item) stop("Allocation failed",selector);
    item->references=1; item->object_id=object; item->observer_id=observer; item->options=options; item->context=context;
    item->owner=owner;if(owner)key_observer_retain(owner);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_registration_unwind,.unwind_state=item}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        item->key=key_name_create(key,selector);
        unsigned path=0;
        if(!item->key.length)stop("Empty KVO key path",selector);
        for(size_t i=0;i<item->key.length;++i){
            if(!item->key.units[i])stop("Invalid KVO key path",selector);
            if(item->key.units[i]=='.'){if(!i || i+1==item->key.length || item->key.units[i-1]=='.')stop("Empty KVO path component",selector);path=1;}
        }
        item->linked=!owner && (path || key_dependencies(object,key)!=0);
        const char *name=string_bytes(item->key.string,selector),*base=external_base(read_word(object));
        int app=object==application_object && !strcmp(name,"delegate");
        int operation=base && (!strcmp(base,"_OBJC_CLASS_$_NSOperation") || !strcmp(base,"_OBJC_CLASS_$_NSBlockOperation") || !strcmp(base,"_OBJC_CLASS_$_NSInvocationOperation"));
        struct AutomaticKeyClass *automatic=NULL;
        if (!item->linked && !app && !operation) {
            Method policy=find_implementation(read_word(object),"automaticallyNotifiesObserversForKey:");
            if (!policy || (policy(read_word(object),"automaticallyNotifiesObserversForKey:",item->key.string,0,0,0)&255))
                automatic=automatic_key_prepare(object,&item->key);
        }
        store_weak(&item->object,object); store_weak(&item->observer,observer); key_observers_prune();
        if(automatic)automatic_key_publish(item,automatic);
        else {
            pthread_mutex_lock(&key_observers_mutex);
            item->active=1; key_observer_retain(item); item->next=key_observers; key_observers=item;
            pthread_mutex_unlock(&key_observers_mutex);
        }
        if(owner && !__atomic_load_n(&owner->active,__ATOMIC_ACQUIRE))key_observer_unlink(item);
        if(item->linked)key_links_rebuild(item);
        if (options&4) key_observer_deliver(item,0,key_path_value(object,selector,item->key.string),0,1);
    }
    active_guest_call_boundary=call.previous;
    if(failed){key_observer_unlink(item);key_observer_release(item);propagate_guest_failure();}
    return item;
}
static void key_observer_add(Word object,const char *selector,Word observer,Word key,Word options,Word context) {
    key_observer_release(key_observer_create(object,selector,observer,key,options,context,NULL));
}
static void key_observer_remove_context(Word object,const char *selector,Word observer,Word key,Word context) {
    struct KeyName name=key_name_create(key,selector);
    int match_context=strstr(selector,":context:")!=NULL;
    key_observers_prune();
    pthread_mutex_lock(&key_observers_mutex);
    struct KeyObserver **slot=&key_observers;
    while (*slot && ((*slot)->owner || (*slot)->object_id!=object || (*slot)->observer_id!=observer || !key_name_equal(&(*slot)->key,&name) || (match_context && (*slot)->context!=context))) slot=&(*slot)->next;
    struct KeyObserver *item=*slot;
    if(item)key_observer_retain(item);
    pthread_mutex_unlock(&key_observers_mutex); key_name_dispose(name);
    if (!item) stop("Observer registration not found",selector);
    key_observer_unlink(item);key_observer_release(item);
}
static void key_observer_remove(Word object,const char *selector,Word observer,Word key) { key_observer_remove_context(object,selector,observer,key,0); }
#include "kvo_links.inc"
static void key_change_release(struct KeyChange *change) {
    if (!change || __atomic_fetch_sub(&change->references,1,__ATOMIC_ACQ_REL)!=1) return;
    key_link_changes_release(change->linked);metal_object_release(change->indexes);
    metal_object_release(change->collection_before);metal_object_release(change->mutation_objects);
    sequence_item_reference(change->old,"release"); dictionary_reference(change->object,"release"); key_name_dispose(change->key); free(change);
}
static void key_change_unlink(struct KeyChange *change) {
    pthread_mutex_lock(&key_observers_mutex);
    struct KeyChange **slot=&key_changes;
    while (*slot && *slot!=change) slot=&(*slot)->next;
    int found=*slot!=NULL;
    if (found) *slot=change->next;
    pthread_mutex_unlock(&key_observers_mutex);
    if (found) key_change_release(change);
}
struct KeyChangeUnwind { struct KeyChange *change;struct KeyChangeDetails saved;struct KeyDelivery *held;unsigned unlink; };
static void key_change_unwind(void *pointer) {
    struct KeyChangeUnwind *state=pointer;key_delivery_details=state->saved;
    if(state->held)key_delivery_release(state->held);
    if(state->unlink)key_change_unlink(state->change);
    key_change_release(state->change);
}
static void key_collection_capture(struct KeyChange *,const char *);
static struct KeyChange *key_change_begin_full(Word object,const char *selector,Word key,unsigned automatic,unsigned kind,Word indexes,unsigned mutation,Word objects) {
    struct KeyChange *change=calloc(1,sizeof(*change));
    if (!change) stop("Allocation failed",selector);
    change->references=1; change->thread=pthread_self(); change->automatic=automatic;
    change->kind=kind;change->set_mutation=mutation;
    struct KeyChangeDetails saved=key_delivery_details;
    struct KeyChangeUnwind unwind={.change=change,.saved=saved,.unlink=1};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_change_unwind,.unwind_state=&unwind}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        change->key=key_name_create(key,selector); change->object=dictionary_reference(object,"retain");
        change->indexes=indexes ? dictionary_reference(indexes,"copy") : 0;
        change->mutation_objects=objects ? dictionary_reference(objects,"copy") : 0;
        if(kind || mutation)key_collection_capture(change,selector);
        else change->old=sequence_item_reference(key_value(object,selector,change->key.string),"retain");
        key_links_capture(change);
        key_delivery_details=(struct KeyChangeDetails){change->indexes,change->kind};
        pthread_mutex_lock(&key_observers_mutex);
        __atomic_add_fetch(&change->references,1,__ATOMIC_RELAXED); change->next=key_changes; key_changes=change;
        pthread_mutex_unlock(&key_observers_mutex);
        key_observers_emit(object,&change->key,change->old,0,1);
        key_links_notify(change,1);
    }
    active_guest_call_boundary=call.previous;key_delivery_details=saved;
    if (failed) { key_change_unlink(change); key_change_release(change); propagate_guest_failure(); }
    return change;
}
static struct KeyChange *key_change_begin(Word object,const char *selector,Word key,unsigned automatic) { return key_change_begin_full(object,selector,key,automatic,0,0,0,0); }
static void key_will_change(Word object,const char *selector,Word key) { key_change_release(key_change_begin(object,selector,key,0)); }
#include "kvo_collections.inc"
static void key_change_complete(Word object,const char *selector,const struct KeyName *name,struct KeyChange *change) {
    struct KeyChangeDetails saved=key_delivery_details;
    key_delivery_details=(struct KeyChangeDetails){change ? change->indexes : 0,change ? change->kind : 0};
    struct KeyDelivery *held=calloc(1,sizeof(*held));
    if (!held) stop("Allocation failed",selector);
    struct KeyChangeUnwind unwind={.saved=saved,.held=held};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_change_unwind,.unwind_state=&unwind}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        held->object=dictionary_reference(object,"retain");
        held->value=change && (change->kind || change->set_mutation) ? key_collection_new(change,selector) : sequence_item_reference(key_value(object,selector,name->string),"retain");
        key_observers_emit(object,name,change ? change->old : 0,held->value,0);
        key_links_notify(change,0);
        const char *base=external_base(read_word(object));
        if (base && (!strcmp(base,"_OBJC_CLASS_$_NSOperation") || !strcmp(base,"_OBJC_CLASS_$_NSBlockOperation") || !strcmp(base,"_OBJC_CLASS_$_NSInvocationOperation"))) operation_changed(object,selector,name->string);
    }
    active_guest_call_boundary=call.previous;
    key_delivery_details=saved;
    sequence_item_reference(held->value,"release"); dictionary_reference(held->object,"release"); free(held);
    if (failed) propagate_guest_failure();
}
struct KeyDidUnwind { struct KeyName *name;struct KeyChange *change; };
static void key_did_unwind(void *pointer) { struct KeyDidUnwind *state=pointer;key_change_release(state->change);key_name_dispose(*state->name); }
static void key_did_change_full(Word object,const char *selector,Word key,unsigned kind,Word indexes,unsigned mutation) {
    struct KeyName name=key_name_create(key,selector);
    pthread_mutex_lock(&key_observers_mutex);
    struct KeyChange **slot=&key_changes;
    while(*slot && ((*slot)->automatic || (*slot)->object!=object || !pthread_equal((*slot)->thread,pthread_self()) || !key_name_equal(&(*slot)->key,&name)))slot=&(*slot)->next;
    struct KeyChange *change=*slot;if(change)*slot=change->next;
    pthread_mutex_unlock(&key_observers_mutex);
    struct KeyDidUnwind unwind={&name,change};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_did_unwind,.unwind_state=&unwind};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        if((kind || mutation) && (!change || change->set_mutation!=mutation || (!mutation && (change->kind!=kind || !key_indexes_equal(change->indexes,indexes)))))stop("Unpaired collection KVO notification",selector);
        key_change_complete(object,selector,&name,change);
    }
    active_guest_call_boundary=call.previous;key_change_release(change);key_name_dispose(name);
    if(failed)propagate_guest_failure();
}
static void key_did_change(Word object,const char *selector,Word key) { key_did_change_full(object,selector,key,0,0,0); }
static void key_did_indexed(Word object,const char *selector,Word kind,Word indexes,Word key) { key_did_change_full(object,selector,key,(unsigned)kind,indexes,0); }
static void key_did_set(Word object,const char *selector,Word key,Word mutation,Word objects) { (void)objects;key_did_change_full(object,selector,key,0,0,(unsigned)mutation); }
static Method kvo_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (class_receiver) return !strcmp(selector,"automaticallyNotifiesObserversForKey:") ? (Method)automatic_key_default : NULL;
    if (!strcmp(selector,"addObserver:forKeyPath:options:context:")) return (Method)key_observer_add;
    if (!strcmp(selector,"removeObserver:forKeyPath:")) return (Method)key_observer_remove;
    if (!strcmp(selector,"removeObserver:forKeyPath:context:")) return (Method)key_observer_remove_context;
    if (!strcmp(selector,"willChange:valuesAtIndexes:forKey:")) return (Method)key_will_indexed;
    if (!strcmp(selector,"didChange:valuesAtIndexes:forKey:")) return (Method)key_did_indexed;
    if (!strcmp(selector,"willChangeValueForKey:withSetMutation:usingObjects:")) return (Method)key_will_set;
    if (!strcmp(selector,"didChangeValueForKey:withSetMutation:usingObjects:")) return (Method)key_did_set;
    if (!strcmp(selector,"willChangeValueForKey:")) return (Method)key_will_change;
    if (!strcmp(selector,"didChangeValueForKey:")) return (Method)key_did_change;
    if (!strcmp(selector,"valueForKey:")) return (Method)key_value;
    if (!strcmp(selector,"valueForKeyPath:")) return (Method)key_path_value;
    if (!strcmp(selector,"setValue:forKey:")) return (Method)key_set_value;
    if (!strcmp(selector,"setValue:forKeyPath:")) return (Method)key_path_set_value;
    if (!strcmp(selector,"setValuesForKeysWithDictionary:")) return (Method)key_set_values;
    return NULL;
}
#include "automatic_kvo.inc"
