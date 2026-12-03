 
struct ArchiveReference { Word object; uint32_t index; struct ArchiveReference *next; };
struct ArchiveClass { Word cls; uint32_t index; struct ArchiveClass *next; };
struct ConditionalReference { plist_t container; char *key; Word object; struct ConditionalReference *next; };
struct ArchiveGraph {
    plist_t root,objects,top;
    struct ArchiveReference *references;
    struct ArchiveClass *classes;
    struct ConditionalReference *conditional;
    Word *decoded,output,allowed,delegate,class_names,decode_classes;
    unsigned char *visited;
    uint32_t count;
    unsigned depth;
    int decoding,finished,secure;unsigned owners,format;
};
struct KeyedCoder { Word isa; struct ArchiveGraph *graph; plist_t container; unsigned generic; };
static plist_t archive_encode(struct ArchiveGraph *,Word);
static Word archive_decode(struct ArchiveGraph *,plist_t);
static void archive_replace_decoded(struct ArchiveGraph *graph,Word previous,Word replacement,uint32_t index) {
    if(!previous || previous==replacement)return;
    for(uint32_t i=1;i<graph->count;++i){Word object=graph->decoded[i];if(!graph->visited[i] || !object || i==index)continue;
        Word cls=read_word(object);if(cls==external_class("_OBJC_CLASS_$_NSArray") || cls==external_class("_OBJC_CLASS_$_NSMutableArray") || cls==external_class("_OBJC_CLASS_$_NSSet") || cls==external_class("_OBJC_CLASS_$_NSMutableSet")){struct Sequence *values=(void *)object;for(size_t j=0;j<values->count;++j)if(values->items[j]==previous){if(!replacement)stop("Nil replacement inside archived collection","NSKeyedUnarchiver");store_strong(&values->items[j],replacement);++values->mutation;}}
        else if(cls==external_class("_OBJC_CLASS_$_NSDictionary") || cls==external_class("_OBJC_CLASS_$_NSMutableDictionary")){struct GuestMap *map=(void *)object;for(size_t j=0;j<map->count;++j)if(map->entries[j].value==previous)store_strong(&map->entries[j].value,replacement);}
    }
}
static void archive_graph_release(struct ArchiveGraph *graph) {
    if(!graph || --graph->owners)return;
    while(graph->references){struct ArchiveReference *next=graph->references->next;metal_object_release(graph->references->object);free(graph->references);graph->references=next;}
    while(graph->classes){struct ArchiveClass *next=graph->classes->next;free(graph->classes);graph->classes=next;}
    while(graph->conditional){struct ConditionalReference *next=graph->conditional->next;free(graph->conditional->key);free(graph->conditional);graph->conditional=next;}
    for(uint32_t i=0;graph->decoded && graph->visited && i<graph->count;++i)if(graph->visited[i])metal_object_release(graph->decoded[i]);
    destroy_weak(&graph->delegate);metal_object_release(graph->class_names);metal_object_release(graph->decode_classes);metal_object_release(graph->output);free(graph->decoded);free(graph->visited);if(graph->root)plist_free(graph->root);free(graph);
}
static void archive_graph_unwind(void *pointer) { archive_graph_release(pointer); }
static void keyed_coder_destroy(Word object) { struct KeyedCoder *coder=(void *)object;archive_graph_release(coder->graph);free(coder); }

static struct KeyedCoder *keyed_coder(struct ArchiveGraph *graph,plist_t container) {
    struct KeyedCoder *coder=calloc(1,sizeof(*coder));
    if (!coder) stop("Allocation failed","NSCoder");
    coder->isa=external_class(graph->decoding ? "_OBJC_CLASS_$_NSKeyedUnarchiver" : "_OBJC_CLASS_$_NSKeyedArchiver");
    coder->graph=graph; coder->container=container;
    ++graph->owners;allocation_lifetime_init((Word)coder,keyed_coder_destroy,MANAGED_WEAK|MANAGED_ASSOCIATIONS);
    return coder;
}
static Word archive_coder_call(Word object,const char *selector,struct ArchiveGraph *graph,plist_t container) {
    struct KeyedCoder *coder=keyed_coder(graph,container);Word result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=coder};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){Method method=find_implementation(object,selector);if(method)result=method(object,selector,(Word)coder,0,0,0);}
    active_guest_call_boundary=call.previous;metal_object_release((Word)coder);if(failed)propagate_guest_failure();return result;
}
struct ArchiveDelegateCall { Word delegate,coder; };
static void archive_delegate_release(void *pointer) { struct ArchiveDelegateCall *call=pointer;metal_object_release(call->delegate);metal_object_release(call->coder); }
static Word archive_delegate_call(struct ArchiveGraph *graph,plist_t container,const char *selector,Word object,Word replacement) {
    struct ArchiveDelegateCall held={load_weak_retained(&graph->delegate),0};if(!held.delegate)return object;held.coder=(Word)keyed_coder(graph,container);Word result=object;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=archive_delegate_release,.unwind_state=&held};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){Method method=find_implementation(held.delegate,selector);if(method)result=method(held.delegate,selector,held.coder,object,replacement,0);}
    active_guest_call_boundary=call.previous;archive_delegate_release(&held);if(failed)propagate_guest_failure();return result;
}
static char *coder_key(struct KeyedCoder *coder,Word key) {
    if (!key) { char text[32]; snprintf(text,sizeof(text),"$%u",coder->generic++); return strdup(text); }
    const char *name=string_bytes(key,"NSCoder key");
    if (*name!='$') return strdup(name);
    size_t length=strlen(name);
    char *escaped=malloc(length+2);
    if (!escaped) stop("Allocation failed","NSCoder key");
    escaped[0]='$'; memcpy(escaped+1,name,length+1); return escaped;
}
static void coder_set(struct KeyedCoder *coder,Word key,plist_t value) {
    if (!coder->graph || coder->graph->decoding || coder->graph->finished) stop("Encoder is not writable","NSKeyedArchiver");
    char *name=coder_key(coder,key);
    plist_dict_set_item(coder->container,name,value); free(name);
}
static plist_t coder_get(struct KeyedCoder *coder,Word key) {
    if (!coder->graph || !coder->graph->decoding || coder->graph->finished) stop("Decoder is not readable","NSKeyedUnarchiver");
    char *name=coder_key(coder,key);
    plist_t value=plist_dict_get_item(coder->container,name); free(name); return value;
}
static uint32_t archive_index(struct ArchiveGraph *graph,Word object) {
    for (struct ArchiveReference *entry=graph->references;entry;entry=entry->next) if (entry->object==object) return entry->index;
    return 0;
}
static const char *archive_class_name(Word cls) {
    const char *name=class_name(cls);
    if (!name) stop("Invalid archive class","NSKeyedArchiver");
    return !strncmp(name,"_OBJC_CLASS_$_",14) ? name+14 : name;
}
static plist_t archive_class(struct ArchiveGraph *graph,Word cls) {
    for (struct ArchiveClass *entry=graph->classes;entry;entry=entry->next) if (entry->cls==cls) return plist_new_uid(entry->index);
    struct ArchiveClass *entry=calloc(1,sizeof(*entry));
    if (!entry) stop("Allocation failed","Archive class");
    entry->cls=cls; entry->index=plist_array_get_size(graph->objects); entry->next=graph->classes; graph->classes=entry;
    plist_t record=plist_new_dict(),classes=plist_new_array();
    Word mapped=graph->class_names ? map_get((void *)graph->class_names,"Archive class name",copy_string(archive_class_name(cls))) : 0;
    plist_dict_set_item(record,"$classname",plist_new_string(mapped ? string_bytes(mapped,"Archive class name") : archive_class_name(cls)));
    Word current=cls;
    for (unsigned depth=0;current && depth<128;++depth) {
        const char *name=archive_class_name(current);
        plist_array_append_item(classes,plist_new_string(name));
        if (!strcmp(name,"NSObject")) break;
        if (in_image(current)) current=read_word(current+8);
        else if (!strncmp(name,"NSMutable",9)) {
            char base[100]; snprintf(base,sizeof(base),"_OBJC_CLASS_$_NS%s",name+9); current=external_class(base);
        } else current=external_class("_OBJC_CLASS_$_NSObject");
    }
    plist_dict_set_item(record,"$classes",classes);
    plist_array_append_item(graph->objects,record);
    return plist_new_uid(entry->index);
}
static int archive_is_class(Word cls,const char *name) { return cls && cls==external_class(name); }
static plist_t archive_encode(struct ArchiveGraph *graph,Word object) {
    if (!object) return plist_new_uid(0);
    uint32_t index=0;for(struct ArchiveReference *ref=graph->references;ref;ref=ref->next)if(ref->object==object)return plist_new_uid(ref->index);
    Method replacement=find_implementation(object,"replacementObjectForKeyedArchiver:");
    if(replacement || graph->delegate){if(++graph->depth>128)stop("Archive replacement cycle","NSKeyedArchiver");Word substitute=replacement ? archive_coder_call(object,"replacementObjectForKeyedArchiver:",graph,graph->top) : object;substitute=archive_delegate_call(graph,graph->top,"archiver:willEncodeObject:",substitute,0);if(substitute!=object){archive_delegate_call(graph,graph->top,"archiver:willReplaceObject:withObject:",object,substitute);plist_t reference=archive_encode(graph,substitute);uint64_t target=0;plist_get_uid_val(reference,&target);struct ArchiveReference *alias=calloc(1,sizeof(*alias));if(!alias)stop("Allocation failed","Archive replacement");*alias=(struct ArchiveReference){metal_object_retain(object),(uint32_t)target,graph->references};graph->references=alias;--graph->depth;return reference;}--graph->depth;}
    if (++graph->depth>128) stop("Archive nesting exceeds limit","NSKeyedArchiver");
    struct ArchiveReference *entry=calloc(1,sizeof(*entry));
    if (!entry) stop("Allocation failed","Archive reference");
    index=plist_array_get_size(graph->objects);
    entry->object=metal_object_retain(object); entry->index=index; entry->next=graph->references; graph->references=entry;
    plist_t record=plist_new_dict(); plist_array_append_item(graph->objects,record);
    Word cls=read_word(object);
    const char *name=archive_class_name(cls);
    if(graph->secure){int builtin=!strncmp(name,"NS",2) && (archive_is_class(cls,"_OBJC_CLASS_$_NSString") || archive_is_class(cls,"_OBJC_CLASS_$_NSNumber") || archive_is_class(cls,"_OBJC_CLASS_$_NSData") || archive_is_class(cls,"_OBJC_CLASS_$_NSArray") || archive_is_class(cls,"_OBJC_CLASS_$_NSMutableArray") || archive_is_class(cls,"_OBJC_CLASS_$_NSDictionary") || archive_is_class(cls,"_OBJC_CLASS_$_NSMutableDictionary") || archive_is_class(cls,"_OBJC_CLASS_$_NSSet") || archive_is_class(cls,"_OBJC_CLASS_$_NSMutableSet") || archive_is_class(cls,"_OBJC_CLASS_$_NSDate") || archive_is_class(cls,"_OBJC_CLASS_$_NSURL") || archive_is_class(cls,"_OBJC_CLASS_$_NSUUID") || archive_is_class(cls,"_OBJC_CLASS_$_NSError") || archive_is_class(cls,"_OBJC_CLASS_$_NSNull"));
        Method secure=find_implementation(cls,"supportsSecureCoding");if(!builtin && (!secure || !(secure(cls,"supportsSecureCoding",0,0,0,0)&255)))stop("Class does not support secure coding",name);}
    if (archive_is_class(cls,"_OBJC_CLASS_$_NSString") || archive_is_class(cls,"_OBJC_CLASS_$_NSNumber") || archive_is_class(cls,"_OBJC_CLASS_$_NSData")) {
        Word ancestors[64]; plist_t primitive=object_property_list(object,ancestors,0);
        if (!primitive) stop("Invalid archive scalar",name);
        plist_array_set_item(graph->objects,primitive,index);
    } else {
        int array=archive_is_class(cls,"_OBJC_CLASS_$_NSArray") || archive_is_class(cls,"_OBJC_CLASS_$_NSMutableArray") || archive_is_class(cls,"_OBJC_CLASS_$_NSSet") || archive_is_class(cls,"_OBJC_CLASS_$_NSMutableSet");
        int dictionary=archive_is_class(cls,"_OBJC_CLASS_$_NSDictionary") || archive_is_class(cls,"_OBJC_CLASS_$_NSMutableDictionary");
        if (array || dictionary) {
            plist_t items=plist_new_array(),keys=dictionary ? plist_new_array() : NULL;
            size_t count=read_word(object+8);
            for (size_t i=0;i<count;++i) {
                Word value=dictionary ? ((struct GuestMap *)object)->entries[i].value : ((struct Sequence *)object)->items[i];
                plist_array_append_item(items,archive_encode(graph,value));
                if (dictionary) plist_array_append_item(keys,archive_encode(graph,((struct GuestMap *)object)->entries[i].key));
            }
            plist_dict_set_item(record,"NS.objects",items);
            if (keys) plist_dict_set_item(record,"NS.keys",keys);
        } else if (archive_is_class(cls,"_OBJC_CLASS_$_NSMutableString")) plist_dict_set_item(record,"NS.string",plist_new_string(string_bytes(object,"Archive string")));
        else if (archive_is_class(cls,"_OBJC_CLASS_$_NSMutableData")) plist_dict_set_item(record,"NS.data",plist_new_data((void *)data_buffer((void *)object),read_word(object+8)));
        else if (archive_is_class(cls,"_OBJC_CLASS_$_NSDate")) plist_dict_set_item(record,"NS.time",plist_new_real(date_seconds(object)-978307200));
        else if (archive_is_class(cls,"_OBJC_CLASS_$_NSURL")) {
            plist_dict_set_item(record,"NS.base",plist_new_uid(0));
            plist_dict_set_item(record,"NS.relative",archive_encode(graph,url_absolute((void *)object,"Archive URL")));
        } else if (archive_is_class(cls,"_OBJC_CLASS_$_NSError")) {
            struct HostObject *error=(void *)object;
            plist_dict_set_item(record,"NSDomain",archive_encode(graph,error->content[0]));
            plist_dict_set_item(record,"NSCode",plist_new_int((int64_t)error->content[1]));
            plist_dict_set_item(record,"NSUserInfo",archive_encode(graph,error->content[2]));
        } else if (archive_is_class(cls,"_OBJC_CLASS_$_NSUUID")) plist_dict_set_item(record,"NS.uuidbytes",plist_new_data((void *)((struct HostObject *)object)->content,16));
        else if (!archive_is_class(cls,"_OBJC_CLASS_$_NSNull")) {
            Method encode=find_implementation(object,"encodeWithCoder:");
            if (!encode) stop("Class has no NSCoding implementation",name);
            archive_coder_call(object,"encodeWithCoder:",graph,record);
        }
        const char *class_selector="classForKeyedArchiver";
        Method class_for_coder=find_implementation(object,class_selector);
        if (!class_for_coder) { class_selector="classForCoder"; class_for_coder=find_implementation(object,class_selector); }
        if (class_for_coder) { Word substitute=class_for_coder(object,class_selector,0,0,0,0); if (substitute) cls=substitute; }
        plist_dict_set_item(record,"$class",archive_class(graph,cls));
    }
    archive_delegate_call(graph,graph->top,"archiver:didEncodeObject:",object,0);--graph->depth;
    return plist_new_uid(index);
}
static struct ArchiveGraph *archive_graph(void) {
    struct ArchiveGraph *graph=calloc(1,sizeof(*graph));
    if (!graph) stop("Allocation failed","NSKeyedArchiver");
    graph->owners=1;graph->format=200;
    graph->root=plist_new_dict(); graph->objects=plist_new_array(); graph->top=plist_new_dict();
    plist_dict_set_item(graph->root,"$archiver",plist_new_string("NSKeyedArchiver"));
    plist_dict_set_item(graph->root,"$version",plist_new_uint(100000));
    plist_dict_set_item(graph->root,"$objects",graph->objects); plist_dict_set_item(graph->root,"$top",graph->top);
    plist_array_append_item(graph->objects,plist_new_string("$null"));
    return graph;
}
static Word archive_finish(struct ArchiveGraph *graph) {
    if(graph->finished)return graph->output;
    archive_delegate_call(graph,graph->top,"archiverWillFinish:",0,0);
    for (struct ConditionalReference *ref=graph->conditional;ref;ref=ref->next)
        plist_dict_set_item(ref->container,ref->key,plist_new_uid(archive_index(graph,ref->object)));
    char *bytes=NULL; uint32_t length=0;
    plist_err_t error=graph->format==100 ? plist_to_xml(graph->root,&bytes,&length) : plist_to_bin(graph->root,&bytes,&length);if(error!=PLIST_ERR_SUCCESS) stop("Archive serialization failed","NSKeyedArchiver");
    Word data;
    if (graph->output) {
        data=graph->output; data_set_length((void *)data,"finishEncoding",0); data_append_bytes((void *)data,"finishEncoding",bytes,length);
    } else data=data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"NSKeyedArchiver",bytes,length);
    plist_mem_free(bytes);if(!graph->output)graph->output=metal_object_retain(data);graph->finished=1;archive_delegate_call(graph,graph->top,"archiverDidFinish:",0,0);
    return data;
}
static Word archived_data(Word cls,const char *selector,Word object) {
    struct ArchiveGraph *graph=archive_graph();Word data=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=archive_graph_unwind,.unwind_state=graph};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){plist_dict_set_item(graph->top,"root",archive_encode(graph,object));data=archive_finish(graph);}
    active_guest_call_boundary=call.previous;archive_graph_release(graph);if(failed)propagate_guest_failure();return data;
}
static Word archived_file(Word cls,const char *selector,Word root,Word file) {
    Word data=archived_data(cls,selector,root);
    return data_write_file((void *)data,selector,file,1,NULL);
}
static Word archiver_init(struct KeyedCoder *coder,const char *selector,Word data) {
    if (!data || read_word(data)!=external_class("_OBJC_CLASS_$_NSMutableData")) stop("Expected mutable archive buffer",selector);
    coder->graph=archive_graph(); coder->container=coder->graph->top; coder->graph->output=metal_object_retain(data);if(!metal_object_lifetime((Word)coder))allocation_lifetime_init((Word)coder,keyed_coder_destroy,0);return (Word)coder;
}
static void coder_encode_object(struct KeyedCoder *coder,const char *selector,Word object,Word key) { coder_set(coder,key,archive_encode(coder->graph,object)); }
static void coder_encode_unkeyed(struct KeyedCoder *coder,const char *selector,Word object) { coder_encode_object(coder,selector,object,0); }
static void coder_encode_conditional(struct KeyedCoder *coder,const char *selector,Word object,Word key) {
    struct ConditionalReference *ref=calloc(1,sizeof(*ref));
    if (!ref) stop("Allocation failed",selector);
    ref->container=coder->container; ref->object=object; ref->key=coder_key(coder,key);
    ref->next=coder->graph->conditional; coder->graph->conditional=ref;
    plist_dict_set_item(coder->container,ref->key,plist_new_uid(archive_index(coder->graph,object)));
}
static void coder_encode_bool(struct KeyedCoder *coder,const char *selector,unsigned char value,Word key) { coder_set(coder,key,plist_new_bool(value!=0)); }
static void coder_encode_integer(struct KeyedCoder *coder,const char *selector,int64_t value,Word key) { coder_set(coder,key,plist_new_int(value)); }
static void coder_encode_int(struct KeyedCoder *coder,const char *selector,int32_t value,Word key) { coder_encode_integer(coder,selector,value,key); }
static void coder_encode_double(struct KeyedCoder *coder,const char *selector,double value,Word key) { coder_set(coder,key,plist_new_real(value)); }
static void coder_encode_float(struct KeyedCoder *coder,const char *selector,float value,Word key) { coder_encode_double(coder,selector,value,key); }
static void coder_encode_bytes(struct KeyedCoder *coder,const char *selector,const void *bytes,size_t length,Word key) { coder_set(coder,key,plist_new_data(bytes,length)); }
static void coder_finish_encoding(struct KeyedCoder *coder) { if (!coder->graph->finished) archive_finish(coder->graph); }
static Word coder_yes(void) { return 1; }
static void coder_secure(struct KeyedCoder *coder,const char *selector,unsigned char required) { if(!coder->graph)stop("Coder has no graph",selector);coder->graph->secure=required!=0; }
static Word coder_is_secure(struct KeyedCoder *coder) { return coder->graph && coder->graph->secure; }
static int archive_allowed(struct ArchiveGraph *graph,Word cls) {
    if(!graph->allowed)return !graph->secure;struct ArrayView list=array_view(graph->allowed,"Allowed archive classes");for(size_t i=0;i<list.count;++i)if(class_inherits(cls,array_view_at(&list,i,"Allowed archive classes")))return 1;return 0;
}

static uint32_t archive_uid(struct ArchiveGraph *graph,plist_t ref) {
    uint64_t index=0;
    if (!ref) return 0;
    if (plist_get_node_type(ref)!=PLIST_UID) stop("Expected keyed archive UID","NSKeyedUnarchiver");
    plist_get_uid_val(ref,&index);
    if (index>=graph->count) stop("Invalid keyed archive reference","NSKeyedUnarchiver");
    return (uint32_t)index;
}
static double archive_real(plist_t value) {
    if (!value) return 0;
    if (plist_get_node_type(value)==PLIST_REAL) { double number=0; plist_get_real_val(value,&number); return number; }
    if (plist_get_node_type(value)==PLIST_BOOLEAN) { uint8_t flag=0; plist_get_bool_val(value,&flag); return flag; }
    int64_t integer=0; plist_get_int_val(value,&integer); return (double)integer;
}
static Word archive_decode(struct ArchiveGraph *graph,plist_t reference) {
    if (!reference) return 0;
    if (plist_get_node_type(reference)!=PLIST_UID){Word value=plist_object(reference,0);if(value && !archive_allowed(graph,read_word(value))){metal_object_release(value);stop("Disallowed primitive archive class","NSKeyedUnarchiver");}return value;}
    uint32_t index=archive_uid(graph,reference);
    if (!index) return 0;
    if (graph->visited[index]) {Word value=graph->decoded[index];if(value && !archive_allowed(graph,read_word(value)))stop("Disallowed cached archive class","NSKeyedUnarchiver");return value;}
    if (++graph->depth>128) stop("Archive nesting exceeds limit","NSKeyedUnarchiver");
    graph->visited[index]=1;
    plist_t record=plist_array_get_item(graph->objects,index);
    if (plist_get_node_type(record)!=PLIST_DICT){graph->decoded[index]=plist_object(record,0);if(graph->decoded[index] && !archive_allowed(graph,read_word(graph->decoded[index])))stop("Disallowed archived primitive","NSKeyedUnarchiver");}
    else {
        uint32_t class_index=archive_uid(graph,plist_dict_get_item(record,"$class"));
        plist_t description=plist_array_get_item(graph->objects,class_index);
        const char *name=plist_get_string_ptr(plist_dict_get_item(description,"$classname"),NULL);
        if (!name) stop("Missing archive class name","NSKeyedUnarchiver");
        Word cls=graph->decode_classes ? map_get((void *)graph->decode_classes,"Decoded class mapping",copy_string(name)) : 0;if(!cls)cls=class_from_name(name);
        if (!cls) stop("Unknown archived class",name);
        if(!archive_allowed(graph,cls))stop("Disallowed archived class before initialization",name);name=archive_class_name(cls);
        int array=!strcmp(name,"NSArray") || !strcmp(name,"NSMutableArray") || !strcmp(name,"NSSet") || !strcmp(name,"NSMutableSet");
        int dictionary=!strcmp(name,"NSDictionary") || !strcmp(name,"NSMutableDictionary");
        if (array || dictionary) {
            plist_t values=plist_dict_get_item(record,"NS.objects"),keys=plist_dict_get_item(record,"NS.keys");
            if (plist_get_node_type(values)!=PLIST_ARRAY || (dictionary && plist_array_get_size(values)!=plist_array_get_size(keys))) stop("Invalid archived collection",name);
            Word collection=array ? sequence_empty(cls) : empty_map(cls); graph->decoded[index]=collection;
            for (uint32_t i=0;i<plist_array_get_size(values);++i) {
                Word value=archive_decode(graph,plist_array_get_item(values,i));
                if (dictionary) map_set((void *)collection,"NSKeyedUnarchiver",value,archive_decode(graph,plist_array_get_item(keys,i)));
                else sequence_add((void *)collection,"NSKeyedUnarchiver",value);
            }
        } else if (!strcmp(name,"NSString") || !strcmp(name,"NSMutableString")) {
            Word string=plist_object(plist_dict_get_item(record,"NS.string"),0); *(Word *)string=cls; graph->decoded[index]=string;
        } else if (!strcmp(name,"NSData") || !strcmp(name,"NSMutableData")) {
            uint64_t length=0; const char *bytes=plist_get_data_ptr(plist_dict_get_item(record,"NS.data"),&length);
            graph->decoded[index]=data_with_bytes(cls,"NSKeyedUnarchiver",bytes,(size_t)length);
        } else if (!strcmp(name,"NSDate")) graph->decoded[index]=date_epoch(cls,"NSKeyedUnarchiver",978307200+archive_real(plist_dict_get_item(record,"NS.time")));
        else if (!strcmp(name,"NSURL")) {
            Word base=archive_decode(graph,plist_dict_get_item(record,"NS.base"));
            Word relative=archive_decode(graph,plist_dict_get_item(record,"NS.relative"));
            if (base) stop("Relative archived URL needs base resolution","NSKeyedUnarchiver");
            graph->decoded[index]=url_from_string(cls,"NSKeyedUnarchiver",relative);
        } else if (!strcmp(name,"NSError")) {
            struct HostObject *error=(void *)host_allocate(cls); graph->decoded[index]=(Word)error;
            error->content[0]=archive_decode(graph,plist_dict_get_item(record,"NSDomain"));
            int64_t code=0; plist_get_int_val(plist_dict_get_item(record,"NSCode"),&code); error->content[1]=(Word)code;
            error->content[2]=metal_object_retain(archive_decode(graph,plist_dict_get_item(record,"NSUserInfo")));
        } else if (!strcmp(name,"NSUUID")) {
            uint64_t length=0; const char *bytes=plist_get_data_ptr(plist_dict_get_item(record,"NS.uuidbytes"),&length);
            if (length!=16) stop("Invalid archived UUID","NSKeyedUnarchiver");
            graph->decoded[index]=uuid_init_bytes((void *)host_allocate(cls),"NSKeyedUnarchiver",bytes);
        } else if (!strcmp(name,"NSNull")) { null_value.isa=cls; graph->decoded[index]=(Word)&null_value; }
        else {
            if(graph->secure){Method secure=find_implementation(cls,"supportsSecureCoding");if(!secure || !(secure(cls,"supportsSecureCoding",0,0,0,0)&255))stop("Archived class does not support secure coding",name);}
            Word object=host_allocate(cls); graph->decoded[index]=object;
            Method initialize=find_implementation(object,"initWithCoder:");
            if (!initialize) stop("Class has no NSCoding initializer",name);
            graph->decoded[index]=archive_coder_call(object,"initWithCoder:",graph,record);archive_replace_decoded(graph,object,graph->decoded[index],index);
            object=graph->decoded[index];Method awake=object ? find_implementation(object,"awakeAfterUsingCoder:") : NULL;
            if(awake){Word replacement=archive_coder_call(object,"awakeAfterUsingCoder:",graph,record);if(replacement!=object){graph->decoded[index]=metal_object_retain(replacement);archive_replace_decoded(graph,object,replacement,index);metal_object_release(object);}}
            if(graph->decoded[index] && !archive_allowed(graph,read_word(graph->decoded[index])))stop("Disallowed replacement archive class",name);
        }
    }
    Word object=graph->decoded[index],replacement=archive_delegate_call(graph,record,"unarchiver:didDecodeObject:",object,0);
    if(replacement!=object){if(replacement && !archive_allowed(graph,read_word(replacement)))stop("Disallowed delegate replacement class","NSKeyedUnarchiver");archive_delegate_call(graph,record,"unarchiver:willReplaceObject:withObject:",object,replacement);graph->decoded[index]=metal_object_retain(replacement);archive_replace_decoded(graph,object,replacement,index);metal_object_release(object);}
    --graph->depth;return graph->decoded[index];
}
static struct ArchiveGraph *unarchive_graph(struct HostObject *data) {
    if (!data || data->content[0]>UINT32_MAX) return NULL;
    struct ArchiveGraph *graph=calloc(1,sizeof(*graph));
    if (!graph) stop("Allocation failed","NSKeyedUnarchiver");
    graph->owners=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=archive_graph_unwind,.unwind_state=graph};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    if (plist_from_memory((void *)data_buffer(data),(uint32_t)data->content[0],&graph->root,NULL)!=PLIST_ERR_SUCCESS || plist_get_node_type(graph->root)!=PLIST_DICT) stop("Invalid keyed archive data","NSKeyedUnarchiver");
    const char *format=plist_get_string_ptr(plist_dict_get_item(graph->root,"$archiver"),NULL);
    if (!format || strcmp(format,"NSKeyedArchiver")) stop("Unexpected archive format","NSKeyedUnarchiver");
    graph->objects=plist_dict_get_item(graph->root,"$objects"); graph->top=plist_dict_get_item(graph->root,"$top");
    if (plist_get_node_type(graph->objects)!=PLIST_ARRAY || plist_get_node_type(graph->top)!=PLIST_DICT) stop("Invalid keyed archive table","NSKeyedUnarchiver");
    graph->count=plist_array_get_size(graph->objects);
    if (!graph->count || graph->count>1000000) stop("Invalid keyed archive object count","NSKeyedUnarchiver");
    graph->decoded=calloc(graph->count,sizeof(Word)); graph->visited=calloc(graph->count,1); graph->decoding=1;
    if (!graph->decoded || !graph->visited) stop("Allocation failed","NSKeyedUnarchiver");
    }
    active_guest_call_boundary=call.previous;if(failed){archive_graph_release(graph);propagate_guest_failure();}return graph;
}
static Word unarchived_data(Word cls,const char *selector,struct HostObject *data) {
    struct ArchiveGraph *graph=unarchive_graph(data);
    if(!graph)return 0;Word result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=archive_graph_unwind,.unwind_state=graph};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)result=metal_object_retain(archive_decode(graph,plist_dict_get_item(graph->top,"root")));
    active_guest_call_boundary=call.previous;archive_graph_release(graph);if(failed)propagate_guest_failure();return metal_object_autorelease(result);
}
static Word unarchived_file(Word cls,const char *selector,Word filename) { return unarchived_data(cls,selector,(void *)data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,filename)); }
static Word unarchiver_init(struct KeyedCoder *coder,const char *selector,struct HostObject *data) {
    coder->graph=unarchive_graph(data); if (!coder->graph) return 0;
    if(!metal_object_lifetime((Word)coder))allocation_lifetime_init((Word)coder,keyed_coder_destroy,0);
    coder->container=coder->graph->top; return (Word)coder;
}
static Word coder_decode_object(struct KeyedCoder *coder,const char *selector,Word key) { return archive_decode(coder->graph,coder_get(coder,key)); }
static Word coder_decode_unkeyed(struct KeyedCoder *coder,const char *selector) { return coder_decode_object(coder,selector,0); }
static Word coder_decode_typed(struct KeyedCoder *coder,const char *selector,Word cls,Word key) {
    if (!coder_is_secure(coder)) return coder_decode_object(coder,selector,key);
    Word classes=new_array(external_class("_OBJC_CLASS_$_NSArray"),selector,&cls,1);Word previous=coder->graph->allowed;coder->graph->allowed=classes;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word value=0;if(!failed)value=coder_decode_object(coder,selector,key);
    active_guest_call_boundary=call.previous;coder->graph->allowed=previous;metal_object_release(classes);if(failed)propagate_guest_failure();return value;
}
static Word coder_decode_classes(struct KeyedCoder *coder,const char *selector,struct Sequence *classes,Word key) {
    if (!coder_is_secure(coder)) return coder_decode_object(coder,selector,key);
    Word previous=coder->graph->allowed;coder->graph->allowed=(Word)classes;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word value=0;if(!failed)value=coder_decode_object(coder,selector,key);
    active_guest_call_boundary=call.previous;coder->graph->allowed=previous;if(failed)propagate_guest_failure();return value;
}
static Word coder_contains(struct KeyedCoder *coder,const char *selector,Word key) { return coder_get(coder,key)!=NULL; }
static Word coder_decode_integer(struct KeyedCoder *coder,const char *selector,Word key) {
    plist_t value=coder_get(coder,key);
    if (!value) return 0;
    if (plist_get_node_type(value)==PLIST_REAL || plist_get_node_type(value)==PLIST_BOOLEAN) return (Word)(int64_t)archive_real(value);
    int64_t number=0; plist_get_int_val(value,&number); return (Word)number;
}
static Word coder_decode_bool(struct KeyedCoder *coder,const char *selector,Word key) { return coder_decode_integer(coder,selector,key)!=0; }
static double coder_decode_double(struct KeyedCoder *coder,const char *selector,Word key) { return archive_real(coder_get(coder,key)); }
static float coder_decode_float(struct KeyedCoder *coder,const char *selector,Word key) { return (float)coder_decode_double(coder,selector,key); }
static Word coder_decode_bytes(struct KeyedCoder *coder,const char *selector,Word key,size_t *length) {
    uint64_t size=0; const char *bytes=plist_get_data_ptr(coder_get(coder,key),&size);
    if (length) *length=(size_t)size; return (Word)bytes;
}
static void coder_finish_decoding(struct KeyedCoder *coder) { if(coder->graph->finished)return;archive_delegate_call(coder->graph,coder->container,"unarchiverWillFinish:",0,0);coder->graph->finished=1;archive_delegate_call(coder->graph,coder->container,"unarchiverDidFinish:",0,0); }
static Word coder_delegate(struct KeyedCoder *coder) { return load_weak(&coder->graph->delegate); }
static void coder_set_delegate(struct KeyedCoder *coder,const char *selector,Word delegate) { store_weak(&coder->graph->delegate,delegate); }
static Word coder_allowed_classes(struct KeyedCoder *coder,const char *selector) { if(!coder->graph->allowed)return 0;struct ArrayView allowed=array_view(coder->graph->allowed,selector);Word result=sequence_empty(external_class("_OBJC_CLASS_$_NSSet"));for(size_t i=0;i<allowed.count;++i)sequence_add((void *)result,selector,array_view_at(&allowed,i,selector));return metal_object_autorelease(result); }
static void archive_error(Word *error) { if(!error)return;Word info=empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));map_set((void *)info,"Archive error",copy_string(status),copy_string("NSLocalizedDescription"));*error=error_with_domain(external_class("_OBJC_CLASS_$_NSError"),"Archive error",copy_string("NSCocoaErrorDomain"),4864,info); }
static Word archived_secure_data(Word cls,const char *selector,Word object,unsigned char secure,Word *error) {
    if(error)*error=0;struct ArchiveGraph *graph=archive_graph();graph->secure=secure!=0;Word result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=archive_graph_unwind,.unwind_state=graph};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){plist_dict_set_item(graph->top,"root",archive_encode(graph,object));result=archive_finish(graph);}
    active_guest_call_boundary=call.previous;archive_graph_release(graph);if(failed)archive_error(error);return result;
}
static Word unarchived_classes_data(Word cls,const char *selector,Word classes,struct HostObject *data,Word *error) {
    if(error)*error=0;struct ArchiveGraph *volatile graph=NULL;Word result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){graph=unarchive_graph(data);call.unwind_cleanup=archive_graph_unwind;call.unwind_state=graph;if(graph){graph->allowed=classes;graph->secure=1;result=metal_object_retain(archive_decode(graph,plist_dict_get_item(graph->top,"root")));}}
    active_guest_call_boundary=call.previous;archive_graph_release(graph);if(failed)archive_error(error);return metal_object_autorelease(result);
}
static Word unarchived_class_data(Word cls,const char *selector,Word allowed,struct HostObject *data,Word *error) { Word classes=new_array(external_class("_OBJC_CLASS_$_NSArray"),selector,&allowed,1);Word result=unarchived_classes_data(cls,selector,classes,data,error);metal_object_release(classes);return result; }
static Word archiver_init_secure(struct KeyedCoder *coder,const char *selector,unsigned char secure) { coder->graph=archive_graph();coder->graph->secure=secure!=0;coder->container=coder->graph->top;coder->graph->output=data_with_bytes(external_class("_OBJC_CLASS_$_NSMutableData"),selector,NULL,0);if(!metal_object_lifetime((Word)coder))allocation_lifetime_init((Word)coder,keyed_coder_destroy,0);return (Word)coder; }
static Word unarchiver_init_error(struct KeyedCoder *coder,const char *selector,struct HostObject *data,Word *error) {
    if (error) *error=0;
    Word result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};
    active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        result=unarchiver_init(coder,selector,data);
        if (result) coder->graph->secure=1;
    }
    active_guest_call_boundary=call.previous;
    if (failed) archive_error(error);
    return result;
}
static Word coder_decode_error(struct KeyedCoder *coder,const char *selector,Word key,Word *error) { if(error)*error=0;Word result=0;GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);if(!failed)result=coder_decode_object(coder,selector,key);active_guest_call_boundary=call.previous;if(failed)archive_error(error);return result; }
static Word coder_encoded_data(struct KeyedCoder *coder) { return archive_finish(coder->graph); }
static Word coder_format(struct KeyedCoder *coder) { return coder->graph->format; }
static void coder_set_format(struct KeyedCoder *coder,const char *selector,Word format) { if(format!=100 && format!=200)stop("Unsupported archive property-list format",selector);if(coder->graph->finished)stop("Archive is already finished",selector);coder->graph->format=(unsigned)format; }
static void coder_set_class_name(struct KeyedCoder *coder,const char *selector,Word name,Word cls) { if(!cls)stop("Missing archive class",selector);if(!coder->graph->class_names)coder->graph->class_names=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary"));Word key=copy_string(archive_class_name(cls));if(name)map_set((void *)coder->graph->class_names,selector,name,key);else dictionary_remove((void *)coder->graph->class_names,selector,key); }
static Word coder_class_name(struct KeyedCoder *coder,const char *selector,Word cls) { return coder->graph->class_names ? map_get((void *)coder->graph->class_names,selector,copy_string(archive_class_name(cls))) : 0; }
static void coder_set_class(struct KeyedCoder *coder,const char *selector,Word cls,Word name) { if(!name)stop("Missing archive class name",selector);if(!coder->graph->decode_classes)coder->graph->decode_classes=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary"));if(cls)map_set((void *)coder->graph->decode_classes,selector,cls,name);else dictionary_remove((void *)coder->graph->decode_classes,selector,name); }
static Word coder_class(struct KeyedCoder *coder,const char *selector,Word name) { return coder->graph->decode_classes ? map_get((void *)coder->graph->decode_classes,selector,name) : 0; }
static Method keyed_archive_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver) return NULL;
    int encoding=!strcmp(receiver,"_OBJC_CLASS_$_NSKeyedArchiver"),decoding=!strcmp(receiver,"_OBJC_CLASS_$_NSKeyedUnarchiver");
    if (!encoding && !decoding) return NULL;
    if (class_receiver) {
        if(encoding && !strcmp(selector,"archivedDataWithRootObject:requiringSecureCoding:error:"))return (Method)archived_secure_data;
        if(decoding && !strcmp(selector,"unarchivedObjectOfClass:fromData:error:"))return (Method)unarchived_class_data;
        if(decoding && !strcmp(selector,"unarchivedObjectOfClasses:fromData:error:"))return (Method)unarchived_classes_data;
        if (encoding && !strcmp(selector,"archivedDataWithRootObject:")) return (Method)archived_data;
        if (encoding && !strcmp(selector,"archiveRootObject:toFile:")) return (Method)archived_file;
        if (decoding && !strcmp(selector,"unarchiveObjectWithData:")) return (Method)unarchived_data;
        if (decoding && !strcmp(selector,"unarchiveObjectWithFile:")) return (Method)unarchived_file;
        return NULL;
    }
    if (!strcmp(selector,"allowsKeyedCoding")) return (Method)coder_yes;
    if(!strcmp(selector,"delegate"))return (Method)coder_delegate;if(!strcmp(selector,"setDelegate:"))return (Method)coder_set_delegate;if(!strcmp(selector,"allowedClasses"))return (Method)coder_allowed_classes;
    if (!strcmp(selector,"requiresSecureCoding")) return (Method)coder_is_secure;
    if (!strcmp(selector,"setRequiresSecureCoding:")) return (Method)coder_secure;
    if (encoding) {
        if(!strcmp(selector,"initRequiringSecureCoding:"))return (Method)archiver_init_secure;if(!strcmp(selector,"encodedData"))return (Method)coder_encoded_data;
        if(!strcmp(selector,"outputFormat"))return (Method)coder_format;if(!strcmp(selector,"setOutputFormat:"))return (Method)coder_set_format;
        if(!strcmp(selector,"setClassName:forClass:"))return (Method)coder_set_class_name;if(!strcmp(selector,"classNameForClass:"))return (Method)coder_class_name;
        if (!strcmp(selector,"initForWritingWithMutableData:")) return (Method)archiver_init;
        if (!strcmp(selector,"encodeObject:forKey:")) return (Method)coder_encode_object;
        if (!strcmp(selector,"encodeConditionalObject:forKey:")) return (Method)coder_encode_conditional;
        if (!strcmp(selector,"encodeObject:")) return (Method)coder_encode_unkeyed;
        if (!strcmp(selector,"encodeBool:forKey:")) return (Method)coder_encode_bool;
        if (!strcmp(selector,"encodeInt:forKey:") || !strcmp(selector,"encodeInt32:forKey:")) return (Method)coder_encode_int;
        if (!strcmp(selector,"encodeInt64:forKey:") || !strcmp(selector,"encodeInteger:forKey:")) return (Method)coder_encode_integer;
        if (!strcmp(selector,"encodeDouble:forKey:")) return (Method)coder_encode_double;
        if (!strcmp(selector,"encodeFloat:forKey:")) return (Method)coder_encode_float;
        if (!strcmp(selector,"encodeBytes:length:forKey:")) return (Method)coder_encode_bytes;
        if (!strcmp(selector,"finishEncoding")) return (Method)coder_finish_encoding;
    } else {
        if(!strcmp(selector,"initForReadingFromData:error:"))return (Method)unarchiver_init_error;if(!strcmp(selector,"decodeTopLevelObjectForKey:error:"))return (Method)coder_decode_error;
        if(!strcmp(selector,"setClass:forClassName:"))return (Method)coder_set_class;if(!strcmp(selector,"classForClassName:"))return (Method)coder_class;
        if (!strcmp(selector,"initForReadingWithData:")) return (Method)unarchiver_init;
        if (!strcmp(selector,"decodeObjectForKey:")) return (Method)coder_decode_object;
        if (!strcmp(selector,"decodeObjectOfClass:forKey:")) return (Method)coder_decode_typed;
        if (!strcmp(selector,"decodeObjectOfClasses:forKey:")) return (Method)coder_decode_classes;
        if (!strcmp(selector,"decodeObject")) return (Method)coder_decode_unkeyed;
        if (!strcmp(selector,"containsValueForKey:")) return (Method)coder_contains;
        if (!strcmp(selector,"decodeBoolForKey:")) return (Method)coder_decode_bool;
        if (!strcmp(selector,"decodeIntForKey:") || !strcmp(selector,"decodeInt32ForKey:") || !strcmp(selector,"decodeInt64ForKey:") || !strcmp(selector,"decodeIntegerForKey:")) return (Method)coder_decode_integer;
        if (!strcmp(selector,"decodeDoubleForKey:")) return (Method)coder_decode_double;
        if (!strcmp(selector,"decodeFloatForKey:")) return (Method)coder_decode_float;
        if (!strcmp(selector,"decodeBytesForKey:returnedLength:")) return (Method)coder_decode_bytes;
        if (!strcmp(selector,"finishDecoding")) return (Method)coder_finish_decoding;
    }
    return NULL;
}
