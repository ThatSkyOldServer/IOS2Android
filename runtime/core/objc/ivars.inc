/* Host payloads and runtime-created classes have no guest ivar list. */
struct GuestIvar { int32_t *offset; const char *name,*type; uint32_t alignment,size; };
struct GuestIvarList { uint32_t stride,count; struct GuestIvar values[]; };
_Static_assert(sizeof(struct GuestIvar)==32,"Objective-C ivar ABI");

static int ivar_metadata_readable(Word address,size_t bytes) {
    const struct I2AImageSegment *segment=image_segment_for(address,bytes);
    return segment && (segment->initial&PROT_READ);
}
static const char *ivar_metadata_string(const char *value) {
    if (!value) return NULL;
    const struct I2AImageSegment *segment=image_segment_for((Word)value,1);
    if (!segment || !(segment->initial&PROT_READ)) stop("Invalid ivar string","Objective-C reflection");
    size_t available=segment->memory_size-((Word)value-aslr-segment->offset);
    if (!memchr(value,0,available)) stop("Unterminated ivar string","Objective-C reflection");
    return value;
}
static const struct GuestIvarList *ivar_list_from_metadata(Word ro) {
    const struct GuestIvarList *list=(void *)read_word(ro+48);
    if (list && !ivar_metadata_readable((Word)list,8)) stop("Truncated ivar list","Objective-C reflection");
    if (list && (list->stride!=sizeof(struct GuestIvar) || list->count>4096 ||
        !ivar_metadata_readable((Word)list,8+(size_t)list->count*sizeof(struct GuestIvar))))
        stop("Invalid ivar list","Objective-C reflection");
    for (uint32_t i=0;list && i<list->count;++i) {
        const struct GuestIvar *ivar=list->values+i;
        if (ivar->offset && (!ivar_metadata_readable((Word)ivar->offset,4) || ((Word)ivar->offset&3)))
            stop("Invalid ivar offset storage","Objective-C reflection");
        ivar_metadata_string(ivar->name); ivar_metadata_string(ivar->type);
    }
    return list;
}
static const struct GuestIvarList *class_own_ivars(Word cls) {
    if (!cls || host_symbol(cls) || dynamic_class(cls)) return NULL;
    if (!ivar_metadata_readable(cls,40)) stop("Unknown ivar class","Objective-C reflection");
    Word ro=read_word(cls+32)&~(Word)7;
    if (!class_ro_valid(cls,ro)) stop("Invalid ivar class metadata","Objective-C reflection");
    const struct GuestIvarList *list=ivar_list_from_metadata(ro);
    uint32_t flags; memcpy(&flags,(void *)ro,sizeof(flags));
    if (!(flags&1)) {
        if (!class_layouts_ready) stop("Class layouts are not ready","Objective-C reflection");
        realize_class_layout(cls,0);
        ro=read_word(cls+32)&~(Word)7;
        if (!class_ro_valid(cls,ro)) stop("Invalid realized ivar metadata","Objective-C reflection");
        list=ivar_list_from_metadata(ro);
    }
    return list;
}
static struct GuestIvar **copy_ivar_list(Word cls,unsigned *count) {
    if (count) *count=0;
    const struct GuestIvarList *list=class_own_ivars(cls);
    if (!list || !list->count) return NULL;
    struct GuestIvar **result=malloc(((size_t)list->count+1)*sizeof(*result));
    if (!result) stop("Allocation failed","class_copyIvarList");
    unsigned used=0;
    for (uint32_t i=0;i<list->count;++i)
        if (list->values[i].offset) result[used++]=(struct GuestIvar *)(list->values+i);
    result[used]=NULL;
    if (count) *count=used;
    return result;
}
static const char *ivar_name(const struct GuestIvar *ivar) { return ivar ? ivar->name : NULL; }
static const char *ivar_type(const struct GuestIvar *ivar) { return ivar ? ivar->type : NULL; }
static intptr_t ivar_offset(const struct GuestIvar *ivar) {
    if (!ivar) return 0;
    if (!ivar->offset) stop("Anonymous ivar has no offset","ivar_getOffset");
    return __atomic_load_n(ivar->offset,__ATOMIC_ACQUIRE);
}
static struct GuestIvar *class_instance_ivar(Word cls,const char *name) {
    if (!name) return NULL;
    for (unsigned depth=0;cls && depth<128;++depth) {
        const struct GuestIvarList *list=class_own_ivars(cls);
        if (list) for (uint32_t i=0;i<list->count;++i)
            if (list->values[i].offset && list->values[i].name && !strcmp(list->values[i].name,name))
                return (struct GuestIvar *)(list->values+i);
        if (host_symbol(cls)) pthread_once(&host_class_once,host_class_index_init);
        cls=read_word(cls+8);
    }
    if (cls) stop("Invalid ivar inheritance depth","class_getInstanceVariable");
    return NULL;
}
static struct GuestIvar *class_class_ivar(Word cls,const char *name) {
    if (!cls || !name) return NULL;
    if (host_symbol(cls)) pthread_once(&host_class_once,host_class_index_init);
    return class_instance_ivar(read_word(cls),name);
}
enum { IVAR_UNKNOWN,IVAR_STRONG,IVAR_WEAK,IVAR_UNRETAINED };
struct IvarAccess { Word cls;const struct GuestIvar *ivar;size_t offset,size;unsigned memory;struct IvarAccess *next; };
static struct IvarAccess *ivar_accesses[256];
static pthread_mutex_t ivar_access_mutex=PTHREAD_MUTEX_INITIALIZER;
static int ivar_layout_contains(Word layout,size_t offset,size_t bytes) {
    if(!layout)return 0;
    size_t index=0,wanted=offset/sizeof(Word),limit=(bytes+sizeof(Word)-1)/sizeof(Word);
    for(size_t i=0;i<=limit;++i){
        if(!ivar_metadata_readable(layout+i,1))stop("Invalid ivar ownership bitmap","Objective-C field access");
        unsigned byte=*(const unsigned char *)(layout+i);if(!byte)return 0;
        index+=byte>>4;if(index>wanted)return 0;
        index+=byte&15;if(index>wanted)return 1;
    }
    stop("Unterminated ivar ownership bitmap","Objective-C field access");
}
static struct IvarAccess *ivar_access(Word object,const struct GuestIvar *ivar) {
    Word cls=read_word(object);unsigned bucket=(unsigned)((cls>>4)^((Word)ivar>>5))&255;
    pthread_mutex_lock(&ivar_access_mutex);
    struct IvarAccess *found=ivar_accesses[bucket];
    while(found && (found->cls!=cls || found->ivar!=ivar))found=found->next;
    pthread_mutex_unlock(&ivar_access_mutex);if(found)return found;
    Word owner=cls;const struct GuestIvar *declared=NULL;
    for(unsigned depth=0;owner && depth<128;++depth){
        const struct GuestIvarList *list=class_own_ivars(owner);
        if(list)for(uint32_t i=0;i<list->count;++i)if(list->values+i==ivar){declared=ivar;break;}
        if(declared || host_symbol(owner))break;
        owner=read_word(owner+8);
    }
    if(!declared)stop("Ivar does not belong to object","Objective-C field access");
    intptr_t offset=ivar_offset(ivar);size_t bytes=instance_size(cls);
    if(offset<(intptr_t)sizeof(Word) || (size_t)offset>bytes || ivar->size>bytes-(size_t)offset)
        stop("Ivar outside object layout","Objective-C field access");
    Word ro=read_word(owner+32)&~(Word)7;uint32_t flags,start;
    memcpy(&flags,(void *)ro,4);memcpy(&start,(void *)(ro+4),4);
    unsigned memory=IVAR_UNKNOWN;
    const char *type=ivar->type;while(type && *type && strchr("rnNoORV",*type))++type;
    if(type && (*type=='@' || *type=='#')){
        if(ivar->size!=sizeof(Word) || ((size_t)offset&(sizeof(Word)-1)))stop("Invalid object ivar layout","Objective-C field access");
        size_t aligned=((size_t)start+sizeof(Word)-1)&~(sizeof(Word)-1);
        if(flags&((1U<<7)|(1U<<9))){
            if((size_t)offset<aligned)stop("Ivar precedes ownership bitmap","Objective-C field access");
            size_t local=(size_t)offset-aligned;
            if(ivar_layout_contains(read_word(ro+16),local,bytes-aligned))memory=IVAR_STRONG;
            else if(ivar_layout_contains(read_word(ro+56),local,bytes-aligned))memory=IVAR_WEAK;
            else if(flags&(1U<<7))memory=IVAR_UNRETAINED;
        }
    }
    struct IvarAccess *entry=malloc(sizeof(*entry));if(!entry)stop("Allocation failed","Ivar access cache");
    *entry=(struct IvarAccess){cls,ivar,(size_t)offset,ivar->size,memory,NULL};
    pthread_mutex_lock(&ivar_access_mutex);found=ivar_accesses[bucket];
    while(found && (found->cls!=cls || found->ivar!=ivar))found=found->next;
    if(!found){entry->next=ivar_accesses[bucket];ivar_accesses[bucket]=entry;found=entry;entry=NULL;}
    pthread_mutex_unlock(&ivar_access_mutex);free(entry);return found;
}
static struct IvarAccess *object_ivar_access(Word object,const struct GuestIvar *ivar) {
    struct IvarAccess *access=ivar_access(object,ivar);
    const char *type=ivar->type;while(type && *type && strchr("rnNoORV",*type))++type;
    if(!type || (*type!='@' && *type!='#'))stop("Ivar is not an object field","object_getIvar/object_setIvar");
    return access;
}
static Word object_get_ivar(Word object,const struct GuestIvar *ivar) {
    if(!object || !ivar)return 0;
    struct IvarAccess *access=object_ivar_access(object,ivar);Word *slot=(void *)(object+access->offset);
    return access->memory==IVAR_WEAK ? load_weak(slot) : *slot;
}
static void object_set_ivar_policy(Word object,const struct GuestIvar *ivar,Word value,int strong_default) {
    if(!object || !ivar)return;
    struct IvarAccess *access=object_ivar_access(object,ivar);Word *slot=(void *)(object+access->offset);
    if(access->memory==IVAR_WEAK){store_weak(slot,value);return;}
    if(access->memory==IVAR_STRONG || (access->memory==IVAR_UNKNOWN && strong_default)){
        if(*slot==value)return;
        Word held=dictionary_reference(value,"retain"),old=*slot;*slot=held;dictionary_reference(old,"release");
    }else *slot=value;
}
static void object_set_ivar(Word object,const struct GuestIvar *ivar,Word value) { object_set_ivar_policy(object,ivar,value,0); }
static void object_set_ivar_strong(Word object,const struct GuestIvar *ivar,Word value) { object_set_ivar_policy(object,ivar,value,1); }
static const uint8_t *class_ivar_layout(Word cls) { return class_own_ivars(cls) ? (void *)read_word((read_word(cls+32)&~(Word)7)+16) : NULL; }
static const uint8_t *class_weak_ivar_layout(Word cls) { return class_own_ivars(cls) ? (void *)read_word((read_word(cls+32)&~(Word)7)+56) : NULL; }
static Word ivar_export(const char *name) {
    if (!strcmp(name,"_object_getIvar")) return (Word)object_get_ivar;
    if (!strcmp(name,"_object_setIvar")) return (Word)object_set_ivar;
    if (!strcmp(name,"_object_setIvarWithStrongDefault")) return (Word)object_set_ivar_strong;
    if (!strcmp(name,"_class_getIvarLayout")) return (Word)class_ivar_layout;
    if (!strcmp(name,"_class_getWeakIvarLayout")) return (Word)class_weak_ivar_layout;
    if (!strcmp(name,"_class_copyIvarList")) return (Word)copy_ivar_list;
    if (!strcmp(name,"_ivar_getName")) return (Word)ivar_name;
    if (!strcmp(name,"_ivar_getTypeEncoding")) return (Word)ivar_type;
    if (!strcmp(name,"_ivar_getOffset")) return (Word)ivar_offset;
    if (!strcmp(name,"_class_getInstanceVariable")) return (Word)class_instance_ivar;
    if (!strcmp(name,"_class_getClassVariable")) return (Word)class_class_ivar;
    return 0;
}
