/* Immutable records keep atomic readers alive without invoking objects under the registry lock. */
struct Association { Word object,key,value,policy;unsigned references;struct Association *next; };
static struct Association *associations[256];
static pthread_mutex_t association_mutex=PTHREAD_MUTEX_INITIALIZER;
static unsigned association_bucket(Word object) { return (unsigned)((object>>3)^(object>>13))&255; }
static void association_release(struct Association *entry) {
    if(!entry || __atomic_fetch_sub(&entry->references,1,__ATOMIC_ACQ_REL)!=1)return;
    Word value=entry->value,policy=entry->policy;free(entry);
    if(policy&1)dictionary_reference(value,"release");
}
static Word associated_object(Word object,Word key) {
    if(!object)return 0;
    pthread_mutex_lock(&association_mutex);
    struct Association *entry=associations[association_bucket(object)];
    while(entry && (entry->object!=object || entry->key!=key))entry=entry->next;
    Word value=entry ? entry->value : 0;
    int atomic=value && (entry->policy&0x100);
    if(atomic)__atomic_add_fetch(&entry->references,1,__ATOMIC_RELAXED);
    pthread_mutex_unlock(&association_mutex);
    if(!atomic)return value;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);volatile Word held=0;
    if(!failed)held=dictionary_reference(value,"retain");
    active_guest_call_boundary=call.previous;association_release(entry);
    if(failed)propagate_guest_failure();
    return reference_autorelease(held);
}
static void associate_object(Word object,Word key,Word value,Word policy) {
    if(!object){if(value)stop("Nil association owner","objc_setAssociatedObject");return;}
    if(value && policy!=0 && policy!=1 && policy!=3 && policy!=0x301 && policy!=0x303)
        stop("Unsupported association policy","objc_setAssociatedObject");
    Word cls=read_word(object);
    if(in_image(cls)){
        Word ro=read_word(cls+32)&~(Word)7;uint32_t flags;
        if(!class_ro_valid(cls,ro))stop("Invalid association owner class","objc_setAssociatedObject");
        memcpy(&flags,(void *)ro,sizeof(flags));
        if(flags&(1U<<10))stop("Class forbids associated objects","objc_setAssociatedObject");
    }
    struct MetalLifetime *life=metal_object_lifetime(object);
    if(value && life && !__atomic_load_n(&life->references,__ATOMIC_ACQUIRE))
        stop("Association owner is deallocating","objc_setAssociatedObject");
    struct Association *entry=NULL;
    if(value){
        entry=calloc(1,sizeof(*entry));if(!entry)stop("Allocation failed","objc association");
        entry->object=object;entry->key=key;entry->policy=policy;entry->references=1;
        GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
        int failed=setjmp(call.environment);
        if(!failed)entry->value=(policy&3)==3 ? copied_object(value) : (policy&1) ? dictionary_reference(value,"retain") : value;
        active_guest_call_boundary=call.previous;
        if(failed){free(entry);propagate_guest_failure();}
    }
    pthread_mutex_lock(&association_mutex);
    struct Association **slot=&associations[association_bucket(object)];
    while(*slot && ((*slot)->object!=object || (*slot)->key!=key))slot=&(*slot)->next;
    struct Association *previous=*slot;
    if(entry){entry->next=previous ? previous->next : NULL;*slot=entry;
        if(life)__atomic_fetch_or(&life->flags,MANAGED_ASSOCIATIONS,__ATOMIC_RELEASE);
    }else if(previous)*slot=previous->next;
    pthread_mutex_unlock(&association_mutex);
    association_release(previous);
}
static void remove_associated_objects(Word object) {
    if(!object)return;
    pthread_mutex_lock(&association_mutex);
    struct Association **slot=&associations[association_bucket(object)],*removed=NULL;
    while(*slot){struct Association *entry=*slot;
        if(entry->object!=object){slot=&entry->next;continue;}
        *slot=entry->next;entry->next=removed;removed=entry;
    }
    pthread_mutex_unlock(&association_mutex);
    char failure[sizeof(status)]={0};
    while(removed){struct Association *entry=removed;removed=entry->next;
        GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
        int failed=setjmp(call.environment);if(!failed)association_release(entry);
        active_guest_call_boundary=call.previous;
        if(failed && !failure[0])memcpy(failure,status,sizeof(failure));
    }
    if(failure[0]){memcpy(status,failure,sizeof(status));propagate_guest_failure();}
}
