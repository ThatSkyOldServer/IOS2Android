struct PointerArray { struct Sequence array; Word options; };
#include "enumerators.inc"
#include "pointer_map.inc"

static Word pointer_array_create(Word cls,const char *selector,Word options) {
    if (options&~0x207UL) stop("Unsupported pointer-array options",selector);
    struct PointerArray *array=calloc(1,sizeof(*array)); if (!array) stop("Allocation failed",selector);
    array->array.isa=cls; array->options=options; return (Word)array;
}
static Word pointer_array_standard(Word cls,const char *selector) { return pointer_array_create(cls,selector,!strcmp(selector,"weakObjectsPointerArray") ? 5 : 0); }
static Word pointer_array_init(Word object,const char *selector,Word options) { Word result=pointer_array_create(read_word(object),selector,options); free((void *)object); return result; }
static void pointer_array_add(struct Sequence *array,const char *selector,Word pointer) { sequence_reserve(array,array->count+1,selector); array->items[array->count++]=pointer; ++array->mutation; }
static void pointer_array_replace(struct Sequence *array,const char *selector,Word index,Word pointer) {
    if (index>=array->count) stop("Pointer-array index out of bounds",selector); array->items[index]=pointer; ++array->mutation;
}
static void pointer_array_compact(struct Sequence *array) {
    size_t used=0; for (size_t i=0;i<array->count;++i) if (array->items[i]) array->items[used++]=array->items[i];
    array->count=used; ++array->mutation;
}
static Word pointer_array_objects(struct Sequence *array,const char *selector) {
    Word result=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    for (size_t i=0;i<array->count;++i) if (array->items[i]) sequence_add((void *)result,selector,array->items[i]);
    return result;
}
static Method pointer_collections_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver) return NULL;
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSMapTable")) {
        if (class_receiver) {
            if (!strcmp(selector,"strongToWeakObjectsMapTable") || !strcmp(selector,"weakToStrongObjectsMapTable") || !strcmp(selector,"strongToStrongObjectsMapTable") || !strcmp(selector,"weakToWeakObjectsMapTable")) return (Method)pointer_map_standard;
            if (!strcmp(selector,"mapTableWithKeyOptions:valueOptions:")) return (Method)pointer_map_create;
        } else {
            if (!strcmp(selector,"init")) return (Method)pointer_map_init_default;
            if (!strcmp(selector,"initWithKeyOptions:valueOptions:capacity:")) return (Method)pointer_map_init;
            if (!strcmp(selector,"count")) return (Method)pointer_map_count;
            if (!strcmp(selector,"setObject:forKey:")) return (Method)pointer_map_set;
            if (!strcmp(selector,"objectForKey:")) return (Method)pointer_map_get;
            if (!strcmp(selector,"removeObjectForKey:")) return (Method)pointer_map_remove;
            if (!strcmp(selector,"removeAllObjects")) return (Method)pointer_map_clear;
            if (!strcmp(selector,"dictionaryRepresentation")) return (Method)pointer_map_dictionary;
            if (!strcmp(selector,"keyEnumerator") || !strcmp(selector,"objectEnumerator")) return (Method)pointer_map_enumerator;
        }
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSPointerArray")) {
        if (class_receiver && (!strcmp(selector,"weakObjectsPointerArray") || !strcmp(selector,"strongObjectsPointerArray"))) return (Method)pointer_array_standard;
        if (class_receiver && !strcmp(selector,"pointerArrayWithOptions:")) return (Method)pointer_array_create;
        if (!class_receiver) {
            if (!strcmp(selector,"initWithOptions:")) return (Method)pointer_array_init;
            if (!strcmp(selector,"addPointer:")) return (Method)pointer_array_add;
            if (!strcmp(selector,"pointerAtIndex:")) return (Method)array_at;
            if (!strcmp(selector,"replacePointerAtIndex:withPointer:")) return (Method)pointer_array_replace;
            if (!strcmp(selector,"removePointerAtIndex:")) return (Method)sequence_remove_at;
            if (!strcmp(selector,"compact")) return (Method)pointer_array_compact;
            if (!strcmp(selector,"allObjects")) return (Method)pointer_array_objects;
            if (!strcmp(selector,"count")) return (Method)array_count;
        }
    }
    if (!class_receiver && (!strcmp(receiver,"_OBJC_CLASS_$_NSArray") || !strcmp(receiver,"_OBJC_CLASS_$_NSMutableArray")) && (!strcmp(selector,"objectEnumerator") || !strcmp(selector,"reverseObjectEnumerator"))) return (Method)object_enumerator;
    if (!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_NSEnumerator")) {
        if (!strcmp(selector,"nextObject")) return (Method)enumerator_next;
        if (!strcmp(selector,"allObjects")) return (Method)enumerator_remaining;
        if (!strcmp(selector,"countByEnumeratingWithState:objects:count:")) return (Method)enumerator_enumerate;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSValue")) {
        if (class_receiver && !strcmp(selector,"valueWithNonretainedObject:")) return (Method)value_pointer;
        if (!class_receiver && !strcmp(selector,"nonretainedObjectValue")) return (Method)value_pointer_get;
    }
    return NULL;
}
