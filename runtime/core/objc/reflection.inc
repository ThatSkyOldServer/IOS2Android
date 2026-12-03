/* Enumerate only declarations owned by this class, including categories. */
struct ReflectionPointers { Word *items; size_t count,capacity; };
static void reflection_append(struct ReflectionPointers *list,Word item,const char *operation) {
    if (list->count==UINT_MAX || list->count>=SIZE_MAX/sizeof(Word)-1) stop("Metadata list too large",operation);
    if (list->count+1>=list->capacity) {
        size_t capacity=list->capacity ? list->capacity*2 : 16;
        if (capacity<list->capacity || capacity>SIZE_MAX/sizeof(Word)) stop("Metadata list too large",operation);
        Word *items=realloc(list->items,capacity*sizeof(*items));
        if (!items) stop("Allocation failed",operation);
        list->items=items; list->capacity=capacity;
    }
    list->items[list->count++]=item;
    list->items[list->count]=0;
}
static Word reflection_class_ro(Word cls,const char *operation) {
    if (!cls || host_symbol(cls) || dynamic_class(cls)) return 0;
    if (!ivar_metadata_readable(cls,40)) stop("Invalid reflection class",operation);
    Word ro=read_word(cls+32)&~(Word)7;
    if (!class_ro_valid(cls,ro)) stop("Invalid class metadata",operation);
    uint32_t flags; memcpy(&flags,(void *)ro,4);
    if (!(flags&1)) {
        if (!class_layouts_ready) stop("Class layouts are not ready",operation);
        realize_class_layout(cls,0);
        ro=read_word(cls+32)&~(Word)7;
        if (!class_ro_valid(cls,ro)) stop("Invalid realized class metadata",operation);
    }
    return ro;
}
static void reflection_append_methods(struct ReflectionPointers *output,Word list,const char *operation) {
    struct GuestMethodList *methods=materialize_method_list(list,operation);
    for (uint32_t i=0;methods && i<methods->count;++i) reflection_append(output,(Word)&methods->records[i],operation);
}
static struct MethodRecord **copy_method_list(Word cls,unsigned *out_count) {
    const char *operation="class_copyMethodList";
    if (out_count) *out_count=0;
    if (!cls) return NULL;
    Word ro=reflection_class_ro(cls,operation);
    struct ReflectionPointers output={0};
    /* An acquired head snapshots append-only entries without holding dynamic_mutex. */
    for (struct AddedMethod *entry=__atomic_load_n(&added_methods,__ATOMIC_ACQUIRE);entry;entry=entry->next)
        if (entry->cls==cls) reflection_append(&output,(Word)&entry->record,operation);
    const Word *categories=(void *)(aslr+CATEGORIES_OFFSET);
    for (unsigned i=CATEGORIES_COUNT;i>0;--i) {
        Word category=categories[i-1],target=read_word(category+8);
        Word list=target==cls ? read_word(category+16) : target && read_word(target)==cls ? read_word(category+24) : 0;
        reflection_append_methods(&output,list,operation);
    }
    if (ro) reflection_append_methods(&output,read_word(ro+32),operation);
    unsigned count; struct MethodRecord *host=host_instance_records(host_symbol(cls),&count);
    for (unsigned i=0;i<count;++i) reflection_append(&output,(Word)&host[i],operation);
    if (out_count) *out_count=(unsigned)output.count;
    return (struct MethodRecord **)output.items;
}
static void reflection_append_protocols(struct ReflectionPointers *output,Word list,const char *operation) {
    size_t count; const Word *protocols=protocol_list_items(list,&count,operation);
    for (size_t i=0;i<count;++i) reflection_append(output,protocol_canonical(protocols[i],operation),operation);
}
static Word *copy_class_protocols(Word cls,unsigned *out_count) {
    const char *operation="class_copyProtocolList";
    if (out_count) *out_count=0;
    if (!cls) return NULL;
    Word ro=reflection_class_ro(cls,operation);
    struct ReflectionPointers output={0};
    for (struct AddedProtocol *entry=__atomic_load_n(&added_protocols,__ATOMIC_ACQUIRE);entry;entry=entry->next)
        if (entry->cls==cls) reflection_append(&output,protocol_canonical(entry->protocol,operation),operation);
    const Word *categories=(void *)(aslr+CATEGORIES_OFFSET);
    for (unsigned i=CATEGORIES_COUNT;i>0;--i)
        if (read_word(categories[i-1]+8)==cls) reflection_append_protocols(&output,read_word(categories[i-1]+32),operation);
    if (ro) reflection_append_protocols(&output,read_word(ro+40),operation);
    Word host=host_declared_protocol(cls);
    if (host) reflection_append(&output,protocol_canonical(host,operation),operation);
    if (out_count) *out_count=(unsigned)output.count;
    return output.items;
}
static const char *method_name(struct MethodRecord *method) { return method ? register_selector(method->name,1,1) : NULL; }
static const char *public_class_name(Word cls) {
    const char *name=class_name(cls);
    if (!name) return "nil";
    if (!strncmp(name,"_OBJC_CLASS_$_",14)) return name+14;
    if (!strncmp(name,"_OBJC_METACLASS_$_",18)) return name+18;
    return name;
}
static const char *object_class_name(Word object) {
    if (!object) return "nil";
    return public_class_name(host_symbol(object) || guest_class_object(object) ? object : read_word(object));
}
static Word class_parent(Word cls) {
    if (!cls) return 0;
    if (host_symbol(cls)) return host_superclass(cls);
    return in_image(cls) || dynamic_class(cls) ? read_word(cls+8) : 0;
}
static Word class_method_record(Word cls,const char *selector) {
    if (!cls || !selector) return 0;
    if (host_symbol(cls)) (void)host_superclass(cls);
    return instance_method(read_word(cls),selector);
}
static Word reflection_export(const char *name) {
    if (!strcmp(name,"_class_getName")) return (Word)public_class_name;
    if (!strcmp(name,"_object_getClassName")) return (Word)object_class_name;
    if (!strcmp(name,"_class_getSuperclass")) return (Word)class_parent;
    if (!strcmp(name,"_class_copyMethodList")) return (Word)copy_method_list;
    if (!strcmp(name,"_class_copyProtocolList")) return (Word)copy_class_protocols;
    if (!strcmp(name,"_class_getClassMethod")) return (Word)class_method_record;
    if (!strcmp(name,"_method_getName")) return (Word)method_name;
    return 0;
}
