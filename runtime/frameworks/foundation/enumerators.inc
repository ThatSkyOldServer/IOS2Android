/* This layout belongs only to host enumerators. */
struct ObjectEnumerator {
    Word isa;
    struct Sequence *array;
    size_t position;
    Word mutation;
    unsigned reverse,owns_snapshot,object_items;
    struct MetalLifetime lifetime;
};
static void enumerator_destroy(Word object) {
    struct ObjectEnumerator *enumerator=(void *)object;
    if (enumerator->owns_snapshot && enumerator->array) {
        sequence_destroy(enumerator->array);
    } else dictionary_reference((Word)enumerator->array,"release");
    free(enumerator);
}
static Word object_enumerator_allocate(Word cls) {
    if (cls!=external_class("_OBJC_CLASS_$_NSEnumerator")) stop("Unsupported enumerator allocation","NSEnumerator");
    struct ObjectEnumerator *enumerator=calloc(1,sizeof(*enumerator));
    if (!enumerator) stop("Allocation failed","NSEnumerator");
    enumerator->isa=cls; enumerator->object_items=1;
    metal_lifetime_init((Word)enumerator,offsetof(struct ObjectEnumerator,lifetime),enumerator_destroy);
    return (Word)enumerator;
}
static Word object_enumerator(Word object,const char *selector) {
    struct ObjectEnumerator *enumerator=(void *)object_enumerator_allocate(external_class("_OBJC_CLASS_$_NSEnumerator"));
    enumerator->array=(void *)dictionary_reference(object,"retain");
    enumerator->reverse=!strcmp(selector,"reverseObjectEnumerator");
    enumerator->mutation=enumerator->array ? enumerator->array->mutation : 0;
    return metal_object_autorelease((Word)enumerator);
}
/* Adopts a private snapshot and, when object_items is set, its +1 members. */
static Word object_enumerator_snapshot(struct Sequence *array,unsigned object_items) {
    struct ObjectEnumerator *enumerator=(void *)object_enumerator_allocate(external_class("_OBJC_CLASS_$_NSEnumerator"));
    enumerator->array=array; enumerator->mutation=array->mutation;
    enumerator->owns_snapshot=1; enumerator->object_items=object_items;
    return metal_object_autorelease((Word)enumerator);
}
static Word enumerator_next(struct ObjectEnumerator *enumerator,const char *selector) {
    if (!enumerator->array) return 0;
    if (enumerator->mutation!=enumerator->array->mutation) stop("Collection changed during enumeration",selector);
    size_t count=enumerator->array->count,index=enumerator->position;
    if (index>=count) return 0;
    ++enumerator->position;
    return enumerator->array->items[enumerator->reverse ? count-index-1 : index];
}
static Word enumerator_remaining(struct ObjectEnumerator *enumerator,const char *selector) {
    if (!enumerator->object_items) stop("Opaque pointers cannot form an NSArray",selector);
    Word result=sequence_empty(external_class("_OBJC_CLASS_$_NSArray")),item;
    /* Returned arrays retain members independently of the private snapshot. */
    while ((item=enumerator_next(enumerator,selector)))
        sequence_add((void *)result,selector,item);
    return result;
}
static Word enumerator_enumerate(struct ObjectEnumerator *enumerator,const char *selector,struct Enumeration *state,Word *buffer,Word capacity) {
    if (capacity && !buffer) stop("Nil enumeration buffer",selector);
    size_t count=0; Word item;
    while (count<capacity && (item=enumerator_next(enumerator,selector))) buffer[count++]=item;
    state->items=buffer;
    state->mutations=enumerator->array ? &enumerator->array->mutation : &enumerator->mutation;
    state->cursor+=count; return count;
}
