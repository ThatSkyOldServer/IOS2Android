/* Entries own copied keys and retained values. */
static int same_objects(Word,Word);
static Method find_implementation(Word,const char *);
static int dictionary_cf_object(Word);
static Word cf_retain(Word);
static void cf_release(Word);
static Word dictionary_reference(Word object,const char *selector) {
    if (!object) return 0;
    Word cls=read_word(object);
    if (cls==(Word)_NSConcreteStackBlock || cls==(Word)_NSConcreteMallocBlock || cls==(Word)_NSConcreteGlobalBlock) {
        if (!strcmp(selector,"retain") || !strcmp(selector,"copy")) return (Word)_Block_copy((void *)object);
        if (!strcmp(selector,"release")) { _Block_release((void *)object); return 0; }
        stop("Unsupported block ownership operation",selector);
    }
    if (dictionary_cf_object(object)) {
        if (!strcmp(selector,"retain")) return cf_retain(object);
        if (!strcmp(selector,"release")) { cf_release(object); return 0; }
        stop("CF object is not a copyable dictionary key",selector);
    }
    Method method=find_implementation(object,selector);
    if (!method) stop("Missing dictionary ownership method",selector);
    return method(object,selector,0,0,0,0);
}
static int host_dictionary_layout(Word object) {
    Word cls=read_word(object);
    return cls==external_class("_OBJC_CLASS_$_NSDictionary") || cls==external_class("_OBJC_CLASS_$_NSMutableDictionary");
}
static void map_free(Word);
static Word empty_map(Word cls) {
    struct GuestMap *map=calloc(1,sizeof(*map));
    if (!map) stop("Allocation failed","NSDictionary");
    map->isa=cls;
    allocation_lifetime_init((Word)map,map_free,0);
    return (Word)map;
}
static int dictionary_key_equal(Word first,Word second) {
    if (first==second) return 1;
    if (!first || !second) return 0;
    if (host_string_layout(first) && host_string_layout(second) && read_word(first+8)==0x7c8 && read_word(second+8)==0x7c8) {
        size_t length=read_word(first+24);
        return length==read_word(second+24) && (!length || !memcmp((void *)read_word(first+16),(void *)read_word(second+16),length));
    }
    Word string=external_class("_OBJC_CLASS_$_NSString");
    if (class_inherits(read_word(first),string) && class_inherits(read_word(second),string)) {
        struct TextView a=text_view(first,"Dictionary key"),b=text_view(second,"Dictionary key");
        int equal=a.length==b.length && (!a.length || !memcmp(a.units,b.units,a.length*sizeof(*a.units)));
        free(a.owned); free(b.owned); return equal;
    }
    return same_objects(first,second);
}
static size_t map_index(struct GuestMap *map,Word key) {
    Word mutation=map->mutation;
    for (size_t index=0;index<map->count;++index) {
        int equal=dictionary_key_equal(map->entries[index].key,key);
        if (map->mutation!=mutation) stop("Dictionary changed during key comparison","NSDictionary");
        if (equal) return index;
    }
    return map->count;
}
static Word map_get(struct GuestMap *map,const char *selector,Word key) {
    size_t index=map_index(map,key);
    return index<map->count ? map->entries[index].value : 0;
}
static void map_reserve(struct GuestMap *map,size_t count,const char *selector) {
    if (count<=map->capacity) return;
    size_t limit=SIZE_MAX/sizeof(*map->entries);
    if (count>limit) stop("Dictionary too large",selector);
    size_t capacity=map->capacity && map->capacity<=limit/2 ? map->capacity*2 : count;
    if (capacity<count) capacity=count;
    if (capacity<8) capacity=8;
    struct MapEntry *entries=realloc(map->entries,capacity*sizeof(*entries));
    if (!entries) stop("Allocation failed",selector);
    map->entries=entries; map->capacity=capacity;
}
static void map_set(struct GuestMap *map,const char *selector,Word value,Word key) {
    if (!key || !value) stop("Nil key/value",selector);
    size_t index=map_index(map,key);
    int insert=index==map->count;
    Word mutation=map->mutation,held_value=dictionary_reference(value,"retain");
    if (!held_value || map->mutation!=mutation) {
        dictionary_reference(held_value,"release"); stop("Dictionary changed during entry ownership",selector);
    }
    Word held_key=insert ? dictionary_reference(key,"copy") : 0;
    if (insert && !held_key) { dictionary_reference(held_value,"release"); stop("Nil copied dictionary key",selector); }
    if (map->mutation!=mutation) {
        dictionary_reference(held_key,"release"); dictionary_reference(held_value,"release");
        stop("Dictionary changed during entry ownership",selector);
    }
    Word previous=insert ? 0 : map->entries[index].value;
    if (insert) {
        map_reserve(map,map->count+1,selector);
        map->entries[index].key=held_key; ++map->count;
    }
    map->entries[index].value=held_value; ++map->mutation;
    dictionary_reference(previous,"release");
}
static void map_clear(struct GuestMap *map) {
    struct MapEntry *entries=map->entries; size_t count=map->count;
    map->entries=NULL; map->count=map->capacity=0; ++map->mutation;
    for (size_t i=0;i<count;++i) {
        dictionary_reference(entries[i].key,"release");
        dictionary_reference(entries[i].value,"release");
    }
    free(entries);
}
static void map_free(Word object) { struct GuestMap *map=(void *)object;map_clear(map);free(map); }
static void map_destroy(struct GuestMap *map) { metal_object_release((Word)map); }
static Word map_from_objects(Word cls,const char *selector,Word *values,Word *keys,size_t count) {
    if (count && (!keys || !values)) stop("Nil dictionary buffers",selector);
    struct GuestMap *map=(void *)empty_map(cls);
    map_reserve(map,count,selector);
    for (size_t i=0;i<count;++i) map_set(map,selector,values[i],keys[i]);
    return (Word)map;
}
static Word map_count(struct GuestMap *map) { return map->count; }
static Word map_copy(struct GuestMap *map,const char *selector) {
    int mutable=!strcmp(selector,"mutableCopy") || !strcmp(selector,"mutableCopyWithZone:");
    struct GuestMap *copy=(void *)empty_map(external_class(mutable ? "_OBJC_CLASS_$_NSMutableDictionary" : "_OBJC_CLASS_$_NSDictionary"));
    if (!map) return (Word)copy;
    if (!host_dictionary_layout((Word)map)) {
        Word cls=read_word((Word)map);
        if (!class_inherits(cls,external_class("_OBJC_CLASS_$_NSDictionary"))) stop("Expected NSDictionary",selector);
        Method count_method=lookup(cls,"count"),enumerate=lookup(cls,"keyEnumerator"),get=lookup(cls,"objectForKey:");
        if (!count_method || count_method==(Method)map_count || !enumerate || !get || get==(Method)map_get)
            stop("Missing native dictionary primitives",selector);
        size_t count=count_method((Word)map,"count",0,0,0,0);
        map_reserve(copy,count,selector);
        if (!count) return (Word)copy;
        Word enumerator=dictionary_reference(enumerate((Word)map,"keyEnumerator",0,0,0,0),"retain");
        Method next=enumerator ? find_implementation(enumerator,"nextObject") : NULL;
        if (!next) stop("Missing dictionary key enumerator",selector);
        for (size_t i=0;i<count;++i) {
            Word key=next(enumerator,"nextObject",0,0,0,0);
            if (!key) stop("Dictionary changed during copy",selector);
            Word value=get((Word)map,"objectForKey:",key,0,0,0);
            if (!value) stop("Dictionary changed during copy",selector);
            map_set(copy,selector,value,key);
        }
        if (next(enumerator,"nextObject",0,0,0,0) || copy->count!=count || count_method((Word)map,"count",0,0,0,0)!=count)
            stop("Dictionary changed during copy",selector);
        dictionary_reference(enumerator,"release");
    } else {
        Word mutation=map->mutation;
        size_t count=map->count;
        map_reserve(copy,count,selector);
        for (size_t i=0;i<count;++i) {
            struct MapEntry entry=map->entries[i];
            Word key=dictionary_reference(entry.key,"retain");
            if (map->mutation!=mutation) {
                dictionary_reference(key,"release"); map_destroy(copy); stop("Dictionary changed during copy",selector);
            }
            Word value=dictionary_reference(entry.value,"retain");
            if (!key || !value || map->mutation!=mutation) {
                dictionary_reference(key,"release"); dictionary_reference(value,"release");
                map_destroy(copy); stop("Dictionary changed during copy",selector);
            }
            copy->entries[copy->count++]=(struct MapEntry){key,value};
        }
    }
    return (Word)copy;
}
static Word map_enumerate(struct GuestMap *map,const char *selector,struct Enumeration *state,Word *buffer,size_t capacity) {
    if (state->cursor>map->count) stop("Invalid dictionary enumeration cursor",selector);
    size_t count=map->count-state->cursor;
    if (count>capacity) count=capacity;
    for (size_t i=0;i<count;++i) buffer[i]=map->entries[state->cursor+i].key;
    state->cursor+=count; state->items=buffer; state->mutations=&map->mutation;
    return count;
}
