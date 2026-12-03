/* Copy APIs return caller-owned lists; protocol metadata remains loaded. */
static Word host_declared_protocol(Word cls) {
    const char *name=host_symbol(cls);
    if (name && !strcmp(name,"_OBJC_CLASS_$_I2AMetalCommandBuffer"))
        return protocol_from_name("MTLCommandBuffer");
    return 0;
}
static int host_protocol_conforms(Word cls,Word protocol) {
    Word declared=host_declared_protocol(cls);
    return declared && protocol_conforms(declared,protocol);
}
static const Word *protocol_list_items(Word list,size_t *count,const char *operation) {
    *count=0;
    if (!list) return NULL;
    if (!ivar_metadata_readable(list,sizeof(Word))) stop("Invalid protocol list",operation);
    size_t size=read_word(list);
    if (size>UINT_MAX || size>SIZE_MAX/sizeof(Word)-1 || !ivar_metadata_readable(list,(size+1)*sizeof(Word)))
        stop("Invalid protocol list",operation);
    *count=size;
    return (const Word *)(list+sizeof(Word));
}
static Word protocol_adopted(Word protocol,const char *operation) {
    if (!protocol) return 0;
    if (!ivar_metadata_readable(protocol,24)) stop("Invalid protocol",operation);
    return read_word(protocol+16);
}
static Word protocol_canonical(Word protocol,const char *operation) {
    const char *name=protocol_name(protocol);
    if (!name) stop("Nil adopted protocol",operation);
    return named_runtime_insert(guest_protocol_names,name,protocol);
}
static Word *protocol_copy_protocols(Word protocol,unsigned *out_count) {
    const char *operation="protocol_copyProtocolList";
    if (out_count) *out_count=0;
    size_t count;
    const Word *items=protocol_list_items(protocol_adopted(protocol,operation),&count,operation);
    if (!count) return NULL;
    Word *copy=calloc(count+1,sizeof(*copy));
    if (!copy) stop("Allocation failed",operation);
    for (size_t i=0;i<count;++i) copy[i]=protocol_canonical(items[i],operation);
    if (out_count) *out_count=(unsigned)count;
    return copy;
}
struct ProtocolMethodDescription { const char *name,*types; };
_Static_assert(sizeof(struct ProtocolMethodDescription)==16,"Objective-C method description ABI");
static struct GuestMethodList *protocol_method_descriptions(Word protocol,unsigned char required,unsigned char instance,const char *operation) {
    if (!protocol) return NULL;
    if (!ivar_metadata_readable(protocol,56)) stop("Invalid protocol",operation);
    size_t offset=24+(required ? 0 : 16)+(instance ? 0 : 8);
    return materialize_method_list_kind(read_word(protocol+offset),operation,1);
}
static struct ProtocolMethodDescription *protocol_copy_descriptions(Word protocol,unsigned char required,unsigned char instance,unsigned *out_count) {
    const char *operation="protocol_copyMethodDescriptionList";
    if (out_count) *out_count=0;
    struct GuestMethodList *methods=protocol_method_descriptions(protocol,required,instance,operation);
    if (!methods) return NULL;
    struct ProtocolMethodDescription *copy=calloc((size_t)methods->count+1,sizeof(*copy));
    if (!copy) stop("Allocation failed",operation);
    for (unsigned i=0;i<methods->count;++i)
        copy[i]=(struct ProtocolMethodDescription){methods->records[i].name,methods->records[i].types};
    if (out_count) *out_count=methods->count;
    return copy;
}
static void protocol_visit(Word protocol,Word *ancestors,unsigned depth,const char *operation) {
    if (depth>=64) stop("Protocol hierarchy too deep",operation);
    for (unsigned i=0;i<depth;++i) if (ancestors[i]==protocol) stop("Cyclic protocol hierarchy",operation);
    ancestors[depth]=protocol;
}
static struct ProtocolMethodDescription protocol_find_description(Word protocol,const char *selector,unsigned char required,unsigned char instance,Word *ancestors,unsigned depth) {
    const char *operation="protocol_getMethodDescription";
    if (!protocol || !selector) return (struct ProtocolMethodDescription){0};
    protocol_visit(protocol,ancestors,depth,operation);
    struct GuestMethodList *methods=protocol_method_descriptions(protocol,required,instance,operation);
    for (unsigned i=0;methods && i<methods->count;++i)
        if (!strcmp(methods->records[i].name,selector))
            return (struct ProtocolMethodDescription){methods->records[i].name,methods->records[i].types};
    size_t count;
    const Word *items=protocol_list_items(protocol_adopted(protocol,operation),&count,operation);
    for (size_t i=0;i<count;++i) {
        struct ProtocolMethodDescription result=protocol_find_description(protocol_canonical(items[i],operation),selector,required,instance,ancestors,depth+1);
        if (result.name) return result;
    }
    return (struct ProtocolMethodDescription){0};
}
static struct ProtocolMethodDescription protocol_get_description(Word protocol,const char *selector,unsigned char required,unsigned char instance) {
    Word ancestors[64];
    return protocol_find_description(protocol,selector,required,instance,ancestors,0);
}
static int protocol_conforms_path(Word protocol,const char *target,Word *ancestors,unsigned depth) {
    const char *operation="protocol_conformsToProtocol";
    if (!protocol) return 0;
    if (!strcmp(protocol_name(protocol),target)) return 1;
    protocol_visit(protocol,ancestors,depth,operation);
    size_t count;
    const Word *items=protocol_list_items(protocol_adopted(protocol,operation),&count,operation);
    for (size_t i=0;i<count;++i)
        if (protocol_conforms_path(protocol_canonical(items[i],operation),target,ancestors,depth+1)) return 1;
    return 0;
}
static unsigned char protocol_conforms(Word protocol,Word target) {
    if (!protocol || !target) return 0;
    Word ancestors[64];
    return protocol_conforms_path(protocol,protocol_name(target),ancestors,0)!=0;
}
static unsigned char protocols_equal(Word first,Word second) {
    return first==second || (protocol_conforms(first,second) && protocol_conforms(second,first));
}
static int protocol_list_conforms(Word list,Word target) {
    if (!target) return 0;
    size_t count;
    const Word *items=protocol_list_items(list,&count,"conformsToProtocol:");
    for (size_t i=0;i<count;++i) if (protocol_conforms(items[i],target)) return 1;
    return 0;
}
static Word protocol_metadata_export(const char *name) {
    if (!strcmp(name,"_protocol_copyProtocolList")) return (Word)protocol_copy_protocols;
    if (!strcmp(name,"_protocol_copyMethodDescriptionList")) return (Word)protocol_copy_descriptions;
    if (!strcmp(name,"_protocol_getMethodDescription")) return (Word)protocol_get_description;
    if (!strcmp(name,"_protocol_conformsToProtocol")) return (Word)protocol_conforms;
    if (!strcmp(name,"_protocol_isEqual")) return (Word)protocols_equal;
    return 0;
}
