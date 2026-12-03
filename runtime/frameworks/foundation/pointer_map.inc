/* Stable entries keep weak-slot addresses valid when the table grows. */
struct PointerMapEntry { Word key,value; };
struct PointerMap {
    Word isa,key_options,value_options,mutation;
    size_t count,capacity;
    struct PointerMapEntry **entries;
    struct MetalLifetime lifetime;
};
struct PointerMapSnapshot { struct MapEntry *entries; size_t count; Word key_options,value_options; };
static unsigned pointer_memory(Word options) { return options&7; }
static void pointer_options_check(Word options,const char *selector) {
    unsigned memory=pointer_memory(options);
    if ((options&~0x207UL) || (memory!=0 && memory!=2 && memory!=5)) stop("Unsupported pointer-map options",selector);
}
static Word pointer_slot_peek(Word *slot,Word options) {
    return pointer_memory(options)==5 ? load_weak(slot) : *slot;
}
static int pointer_slot_alive(Word *slot,Word options) {
    if (pointer_memory(options)!=5) return *slot!=0;
    Word value=load_weak_retained(slot);
    int alive=value!=0;
    if (metal_object_lifetime(value)) metal_object_release(value);
    return alive;
}
static Word pointer_slot_hold(Word *slot,Word options) {
    if (pointer_memory(options)==2) return *slot;
    if (pointer_memory(options)==5) {
        Word value=load_weak_retained(slot);
        return value && !metal_object_lifetime(value) ? dictionary_reference(value,"retain") : value;
    }
    return dictionary_reference(*slot,"retain");
}
static void pointer_held_release(Word value,Word options) {
    if (pointer_memory(options)!=2) dictionary_reference(value,"release");
}
static void pointer_slot_dispose(Word *slot,Word options) {
    if (pointer_memory(options)==5) destroy_weak(slot);
    else { Word value=*slot; *slot=0; if (!pointer_memory(options)) dictionary_reference(value,"release"); }
}
static void pointer_entry_dispose(struct PointerMapEntry *entry,Word keys,Word values) {
    pointer_slot_dispose(&entry->key,keys); pointer_slot_dispose(&entry->value,values); free(entry);
}
static void pointer_map_clear(struct PointerMap *map) {
    struct PointerMapEntry **entries=map->entries; size_t count=map->count;
    Word keys=map->key_options,values=map->value_options;
    map->entries=NULL; map->count=map->capacity=0; ++map->mutation;
    for (size_t i=0;i<count;++i) pointer_entry_dispose(entries[i],keys,values);
    free(entries);
}
static void pointer_map_destroy(Word object) { pointer_map_clear((void *)object); free((void *)object); }
static Word pointer_map_allocate(Word cls) {
    if (cls!=external_class("_OBJC_CLASS_$_NSMapTable")) stop("Unsupported map-table allocation","NSMapTable");
    struct PointerMap *map=calloc(1,sizeof(*map)); if (!map) stop("Allocation failed","NSMapTable");
    map->isa=cls;
    metal_lifetime_init((Word)map,offsetof(struct PointerMap,lifetime),pointer_map_destroy);
    return (Word)map;
}
static void pointer_map_reserve(struct PointerMap *map,size_t capacity,const char *selector) {
    if (capacity<=map->capacity) return;
    if (capacity>SIZE_MAX/sizeof(*map->entries)) stop("Pointer map too large",selector);
    void *entries=realloc(map->entries,capacity*sizeof(*map->entries));
    if (!entries) stop("Allocation failed",selector);
    map->entries=entries; map->capacity=capacity;
}
static Word pointer_map_init(Word object,const char *selector,Word keys,Word values,Word capacity) {
    pointer_options_check(keys,selector); pointer_options_check(values,selector);
    if (read_word(object)!=external_class("_OBJC_CLASS_$_NSMapTable")) stop("Unsupported map-table subclass",selector);
    struct PointerMap *map=(void *)object;
    pointer_map_clear(map); map->key_options=keys; map->value_options=values;
    pointer_map_reserve(map,capacity,selector); return object;
}
static Word pointer_map_init_default(Word object,const char *selector) { return pointer_map_init(object,selector,0,0,0); }
static Word pointer_map_create(Word cls,const char *selector,Word keys,Word values) {
    Word object=pointer_map_allocate(cls);
    pointer_map_init(object,selector,keys,values,0); return metal_object_autorelease(object);
}
static Word pointer_map_standard(Word cls,const char *selector) {
    return pointer_map_create(cls,selector,!strncmp(selector,"weak",4) ? 5 : 0,strstr(selector,"Weak") ? 5 : 0);
}
static void pointer_map_remove_at(struct PointerMap *map,size_t index) {
    struct PointerMapEntry *entry=map->entries[index];
    memmove(map->entries+index,map->entries+index+1,(map->count-index-1)*sizeof(*map->entries));
    --map->count; ++map->mutation;
    pointer_entry_dispose(entry,map->key_options,map->value_options);
}
static void pointer_map_prune(struct PointerMap *map) {
    for (size_t i=0;i<map->count;) {
        struct PointerMapEntry *entry=map->entries[i];
        if (!pointer_slot_alive(&entry->key,map->key_options) || !pointer_slot_alive(&entry->value,map->value_options)) {
            Word mutation=map->mutation;
            pointer_map_remove_at(map,i);
            if (map->mutation!=mutation+1) stop("Map table changed during weak cleanup","NSMapTable");
        } else ++i;
    }
}
static size_t pointer_map_index(struct PointerMap *map,Word key,const char *selector) {
    pointer_map_prune(map); Word mutation=map->mutation,options=map->key_options;
    for (size_t i=0;i<map->count;++i) {
        Word stored=pointer_slot_hold(&map->entries[i]->key,options);
        if (map->mutation!=mutation) { pointer_held_release(stored,options); stop("Map table changed during key ownership",selector); }
        int equal=(options&0x200) ? stored==key : same_objects(stored,key);
        pointer_held_release(stored,options);
        if (map->mutation!=mutation) stop("Map table changed during key comparison",selector);
        if (equal) return i;
    }
    return map->count;
}
static Word pointer_map_get(struct PointerMap *map,const char *selector,Word key) {
    size_t i=pointer_map_index(map,key,selector);
    if (i==map->count) return 0;
    return pointer_slot_peek(&map->entries[i]->value,map->value_options);
}
static void pointer_map_set(struct PointerMap *map,const char *selector,Word value,Word key) {
    if (!key) stop("Nil map-table key",selector);
    size_t i=pointer_map_index(map,key,selector);
    if (!value) { if (i<map->count) pointer_map_remove_at(map,i); return; }
    Word mutation=map->mutation,keys=map->key_options,values=map->value_options;
    Word held_value=!pointer_memory(values) ? dictionary_reference(value,"retain") : value;
    if (!held_value || map->mutation!=mutation) {
        if (!pointer_memory(values)) dictionary_reference(held_value,"release");
        stop("Map table changed during value ownership",selector);
    }
    if (i<map->count) {
        struct PointerMapEntry *entry=map->entries[i]; Word previous=entry->value;
        if (pointer_memory(values)==5) store_weak(&entry->value,value); else entry->value=held_value;
        ++map->mutation;
        if (!pointer_memory(values)) dictionary_reference(previous,"release");
    } else {
        Word held_key=!pointer_memory(keys) ? dictionary_reference(key,"retain") : key;
        if (!held_key || map->mutation!=mutation) {
            if (!pointer_memory(keys)) dictionary_reference(held_key,"release");
            if (!pointer_memory(values)) dictionary_reference(held_value,"release");
            stop("Map table changed during key ownership",selector);
        }
        if (map->count==map->capacity) {
            size_t capacity=map->capacity ? map->capacity*2 : 8;
            if (capacity<map->capacity) stop("Pointer map too large",selector);
            pointer_map_reserve(map,capacity,selector);
        }
        struct PointerMapEntry *entry=calloc(1,sizeof(*entry)); if (!entry) stop("Allocation failed",selector);
        if (pointer_memory(keys)==5) store_weak(&entry->key,key); else entry->key=held_key;
        if (pointer_memory(values)==5) store_weak(&entry->value,value); else entry->value=held_value;
        map->entries[map->count++]=entry; ++map->mutation;
    }
}
static void pointer_map_remove(struct PointerMap *map,const char *selector,Word key) { pointer_map_set(map,selector,0,key); }
static Word pointer_map_count(struct PointerMap *map) { pointer_map_prune(map); return map->count; }
static void pointer_snapshot_dispose(struct PointerMapSnapshot snapshot) {
    for (size_t i=0;i<snapshot.count;++i) {
        pointer_held_release(snapshot.entries[i].key,snapshot.key_options);
        pointer_held_release(snapshot.entries[i].value,snapshot.value_options);
    }
    free(snapshot.entries);
}
static struct PointerMapSnapshot pointer_map_snapshot(struct PointerMap *map,const char *selector) {
    pointer_map_prune(map);
    struct PointerMapSnapshot snapshot={.key_options=map->key_options,.value_options=map->value_options};
    if (map->count>SIZE_MAX/sizeof(*snapshot.entries)) stop("Map table too large",selector);
    snapshot.entries=map->count ? calloc(map->count,sizeof(*snapshot.entries)) : NULL;
    if (map->count && !snapshot.entries) stop("Allocation failed",selector);
    size_t count=map->count; Word mutation=map->mutation;
    for (size_t i=0;i<count;++i) {
        struct PointerMapEntry *entry=map->entries[i];
        Word key=pointer_slot_hold(&entry->key,snapshot.key_options);
        if (map->mutation!=mutation) { pointer_held_release(key,snapshot.key_options); pointer_snapshot_dispose(snapshot); stop("Map table changed during snapshot",selector); }
        Word value=pointer_slot_hold(&entry->value,snapshot.value_options);
        if (map->mutation!=mutation) { pointer_held_release(key,snapshot.key_options); pointer_held_release(value,snapshot.value_options); pointer_snapshot_dispose(snapshot); stop("Map table changed during snapshot",selector); }
        if (key && value) snapshot.entries[snapshot.count++]=(struct MapEntry){key,value};
        else { pointer_held_release(key,snapshot.key_options); pointer_held_release(value,snapshot.value_options); }
    }
    return snapshot;
}
static Word pointer_map_dictionary(struct PointerMap *map) {
    if (pointer_memory(map->key_options)==2 || pointer_memory(map->value_options)==2) stop("Opaque pointers cannot form an NSDictionary","dictionaryRepresentation");
    struct PointerMapSnapshot snapshot=pointer_map_snapshot(map,"dictionaryRepresentation");
    struct GuestMap *result=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    for (size_t i=0;i<snapshot.count;++i) map_set(result,"dictionaryRepresentation",snapshot.entries[i].value,snapshot.entries[i].key);
    pointer_snapshot_dispose(snapshot); return (Word)result;
}
static Word pointer_map_enumerator(struct PointerMap *map,const char *selector) {
    struct PointerMapSnapshot snapshot=pointer_map_snapshot(map,selector);
    int keys=!strcmp(selector,"keyEnumerator");
    unsigned objects=pointer_memory(keys ? snapshot.key_options : snapshot.value_options)!=2;
    struct Sequence *array=(void *)new_array_storage(external_class("_OBJC_CLASS_$_NSArray"),selector,NULL,0,objects);
    for (size_t i=0;i<snapshot.count;++i) {
        Word *value=keys ? &snapshot.entries[i].key : &snapshot.entries[i].value;
        sequence_add(array,selector,*value);
        pointer_held_release(*value,keys ? snapshot.key_options : snapshot.value_options);
        *value=0;
    }
    pointer_snapshot_dispose(snapshot); return object_enumerator_snapshot(array,objects);
}
