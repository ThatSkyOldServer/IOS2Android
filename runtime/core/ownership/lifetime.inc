enum { MANAGED_WEAK=1,MANAGED_ASSOCIATIONS=2,MANAGED_NATIVE=4,MANAGED_DESTRUCTED=8 };
struct MetalLifetime { unsigned references,flags; void (*destroy)(Word); };
static void managed_weak_clear(Word);
static void remove_associated_objects(Word);
/* Side records preserve guest ABI and distinguish heap objects from static objects. */
struct AllocationLifetime { Word object;struct MetalLifetime life;struct AllocationLifetime *next; };
static struct AllocationLifetime *allocation_lifetimes[1024];
static pthread_mutex_t allocation_lifetime_mutex=PTHREAD_MUTEX_INITIALIZER;
static unsigned allocation_bucket(Word object) { return (unsigned)((object>>4)^(object>>15))&1023; }
static void allocation_lifetime_init(Word object,void (*destroy)(Word),unsigned flags) {
    struct AllocationLifetime *entry=calloc(1,sizeof(*entry));
    if(!entry)stop("Allocation failed","Object lifetime");
    entry->object=object;entry->life=(struct MetalLifetime){1,flags,destroy};
    unsigned bucket=allocation_bucket(object);pthread_mutex_lock(&allocation_lifetime_mutex);
    entry->next=allocation_lifetimes[bucket];allocation_lifetimes[bucket]=entry;
    pthread_mutex_unlock(&allocation_lifetime_mutex);
}
static struct MetalLifetime *allocation_lifetime_find(Word object) {
    pthread_mutex_lock(&allocation_lifetime_mutex);
    struct AllocationLifetime *entry=allocation_lifetimes[allocation_bucket(object)];
    while(entry && entry->object!=object)entry=entry->next;
    pthread_mutex_unlock(&allocation_lifetime_mutex);return entry ? &entry->life : NULL;
}
static void allocation_lifetime_forget(Word object) {
    pthread_mutex_lock(&allocation_lifetime_mutex);
    struct AllocationLifetime **slot=&allocation_lifetimes[allocation_bucket(object)];
    while(*slot && (*slot)->object!=object)slot=&(*slot)->next;
    struct AllocationLifetime *entry=*slot;if(entry)*slot=entry->next;
    pthread_mutex_unlock(&allocation_lifetime_mutex);free(entry);
}
static Method native_ownership_method(Word,const char *);
static size_t metal_symbol_lifetime_offsets[COUNT(symbols)];
static size_t metal_extra_lifetime_offsets[COUNT(extra_class_names)];
static size_t *metal_lifetime_class_slot(Word cls) {
    Word base=(Word)symbol_objects;
    if (cls>=base && cls-base<sizeof(symbol_objects) && (cls-base)%sizeof(symbol_objects[0])==0)
        return &metal_symbol_lifetime_offsets[(cls-base)/sizeof(symbol_objects[0])];
    base=(Word)extra_class_objects;
    if (cls>=base && cls-base<sizeof(extra_class_objects) && (cls-base)%sizeof(extra_class_objects[0])==0)
        return &metal_extra_lifetime_offsets[(cls-base)/sizeof(extra_class_objects[0])];
    return NULL;
}
static void metal_lifetime_init(Word object,size_t offset,void (*destroy)(Word)) {
    struct MetalLifetime *life=(void *)(object+offset);
    life->references=1; life->flags=0; life->destroy=destroy;
    size_t *slot=metal_lifetime_class_slot(read_word(object));
    if (!slot) stop("Unsupported Metal ownership class","lifetime initialization");
    size_t previous=__atomic_load_n(slot,__ATOMIC_ACQUIRE);
    if (previous && previous!=offset+1) stop("Inconsistent Metal ownership layout","lifetime initialization");
    if (!previous) __atomic_store_n(slot,offset+1,__ATOMIC_RELEASE);
}
static struct MetalLifetime *metal_object_lifetime(Word object) {
     
    if (object<4096 || (object&(sizeof(Word)-1))) return NULL;
    size_t *slot=metal_lifetime_class_slot(read_word(object));
    size_t offset=slot ? __atomic_load_n(slot,__ATOMIC_ACQUIRE) : 0;
    return offset ? (void *)(object+offset-1) : allocation_lifetime_find(object);
}
static Word metal_root_retain(Word object) {
    if(security_reference(object,1))return object;
    struct MetalLifetime *life=metal_object_lifetime(object);
    if (life) {
        unsigned previous=__atomic_fetch_add(&life->references,1,__ATOMIC_RELAXED);
        if (!previous || previous==UINT_MAX) stop("Invalid Metal retain count","retain");
    }
    return object;
}
static void metal_root_release(Word object) {
    if(security_reference(object,0))return;
    struct MetalLifetime *life=metal_object_lifetime(object);
    if(!life)return;
    unsigned previous=__atomic_fetch_sub(&life->references,1,__ATOMIC_ACQ_REL);
    if(!previous)stop("Unbalanced object release","release");
    if(previous!=1)return;
    unsigned flags=__atomic_load_n(&life->flags,__ATOMIC_ACQUIRE);
    void (*destroy)(Word)=life->destroy;
    if(flags&MANAGED_NATIVE){destroy(object);return;}
    /* Keep the zero-count record visible until weak slots have been cleared. */
    managed_weak_clear(object);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed && (flags&MANAGED_ASSOCIATIONS))remove_associated_objects(object);
    active_guest_call_boundary=call.previous;
    /* The destructor may free the object; do not access its lifetime fields afterward. */
    allocation_lifetime_forget(object);
    destroy(object);
    if(failed)propagate_guest_failure();
}
static Word metal_object_retain(Word object) {
    Method method=native_ownership_method(object,"retain");
    return method ? method(object,"retain",0,0,0,0) : metal_root_retain(object);
}
static void metal_object_release(Word object) {
    Method method=native_ownership_method(object,"release");
    if(method)method(object,"release",0,0,0,0);else metal_root_release(object);
}
static Word metal_object_autorelease(Word);
static Word metal_claim_autoreleased(Word);
static Word metal_retain_autorelease(Word);
static void metal_block_retain(const void *object) { metal_object_retain((Word)object); }
static void metal_block_release(const void *object) { metal_object_release((Word)object); }
static void metal_block_destruct(const void *block) { (void)block; }

struct WeakSlot { Word *slot,object;struct WeakSlot *slot_next,*object_next; };
static struct WeakSlot *weak_slots[64],*weak_objects[64];
static pthread_mutex_t weak_mutex=PTHREAD_MUTEX_INITIALIZER;
static unsigned weak_bucket(Word value) { return (unsigned)((value>>3)^(value>>11))&63; }
static Word managed_try_retain(Word object) {
    struct MetalLifetime *life=metal_object_lifetime(object);if(!life)return object;
    unsigned references=__atomic_load_n(&life->references,__ATOMIC_ACQUIRE);
    while(references){if(references==UINT_MAX)stop("Invalid retain count","Weak reference");if(__atomic_compare_exchange_n(&life->references,&references,references+1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return object;}
    return 0;
}
static void weak_remove_slot(Word *slot) {
    struct WeakSlot **link=&weak_slots[weak_bucket((Word)slot)];while(*link && (*link)->slot!=slot)link=&(*link)->slot_next;
    struct WeakSlot *entry=*link;if(!entry)return;*link=entry->slot_next;
    link=&weak_objects[weak_bucket(entry->object)];while(*link && *link!=entry)link=&(*link)->object_next;if(*link)*link=entry->object_next;free(entry);
}
static Word store_weak(Word *slot,Word value) {
    if(!slot)return value;pthread_mutex_lock(&weak_mutex);weak_remove_slot(slot);
    struct MetalLifetime *life=metal_object_lifetime(value);Word retained=life ? managed_try_retain(value) : 0;if(life && !retained)value=0;
    if(retained){struct WeakSlot *entry=malloc(sizeof(*entry));if(!entry){*slot=0;pthread_mutex_unlock(&weak_mutex);metal_object_release(retained);stop("Allocation failed","Weak reference");}
        unsigned a=weak_bucket((Word)slot),b=weak_bucket(value);*entry=(struct WeakSlot){slot,value,weak_slots[a],weak_objects[b]};weak_slots[a]=weak_objects[b]=entry;__atomic_fetch_or(&life->flags,MANAGED_WEAK,__ATOMIC_RELEASE);}
    *slot=value;pthread_mutex_unlock(&weak_mutex);if(retained)metal_object_release(retained);return value;
}
static Word load_weak_retained(Word *slot) {
    if(!slot)return 0;pthread_mutex_lock(&weak_mutex);Word value=managed_try_retain(*slot);pthread_mutex_unlock(&weak_mutex);return value;
}
static Word load_weak(Word *slot) { return metal_object_autorelease(load_weak_retained(slot)); }
static void destroy_weak(Word *slot) { if(!slot)return;pthread_mutex_lock(&weak_mutex);weak_remove_slot(slot);*slot=0;pthread_mutex_unlock(&weak_mutex); }
static void move_weak(Word *destination,Word *source) {
    if(destination==source)return;Word value=load_weak_retained(source);store_weak(destination,value);destroy_weak(source);metal_object_release(value);
}
static void managed_weak_clear(Word object) {
    pthread_mutex_lock(&weak_mutex);struct WeakSlot **link=&weak_objects[weak_bucket(object)];
    while(*link){struct WeakSlot *entry=*link;if(entry->object!=object){link=&entry->object_next;continue;}*link=entry->object_next;
        struct WeakSlot **slot=&weak_slots[weak_bucket((Word)entry->slot)];while(*slot && *slot!=entry)slot=&(*slot)->slot_next;if(*slot)*slot=entry->slot_next;*entry->slot=0;free(entry);}
    pthread_mutex_unlock(&weak_mutex);
}
