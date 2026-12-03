/* Inherited NSArray operations use native primitives, never Sequence fields. */
static Method native_array_primitive(Word object,const char *selector) {
    Method method=lookup(read_word(object),selector);
    if(!method || method==(Method)array_count || method==(Method)array_at ||
       method==(Method)sequence_insert || method==(Method)sequence_remove_at || method==(Method)collection_replace)
        stop("Missing native mutable array primitive",selector);
    return method;
}
static Word native_array_enumerate(Word object,const char *selector,struct Enumeration *state,Word *buffer,size_t capacity) {
    struct ArrayView view=array_view(object,selector);
    if(!state->cursor){state->extra[0]=view.count;state->extra[1]=0;}
    if(view.count!=state->extra[0])stop("Array changed during enumeration",selector);
    if(state->cursor>view.count || (capacity && !buffer))stop("Invalid enumeration buffer",selector);
    size_t count=view.count-state->cursor;if(count>capacity)count=capacity;
    for(size_t i=0;i<count;++i)buffer[i]=array_view_at(&view,state->cursor+i,selector);
    state->cursor+=count;state->items=buffer;state->mutations=&state->extra[1];return count;
}
static int native_array_mutation(const char *selector) {
    const char *const names[]={"addObject:","addObjectsFromArray:","removeObject:","removeAllObjects",
        "removeObjectsInArray:","setArray:","filterUsingPredicate:","removeObjectsInRange:",
        "removeObjectsAtIndexes:","sortUsingComparator:","sortUsingSelector:","sortUsingDescriptors:","removeLastObject"};
    for(size_t i=0;i<COUNT(names);++i)if(!strcmp(selector,names[i]))return 1;
    return 0;
}
static Word native_array_operation(Word object,const char *selector,Word a,Word b,Word c,Word d) {
    if(!strcmp(selector,"objectAtIndexedSubscript:"))return array_view_at(&(struct ArrayView){.object=object,
        .count=array_view(object,selector).count,.at=native_array_primitive(object,"objectAtIndex:")},a,selector);
    struct Sequence *snapshot=(void *)sequence_from_array(external_class("_OBJC_CLASS_$_NSMutableArray"),selector,(void *)object);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=snapshot};active_guest_call_boundary=&call;
    volatile Word result=0;int failed=setjmp(call.environment);
    if(!failed){
        Method method=find_implementation((Word)snapshot,selector);
        if(!method)stop("Unsupported inherited array operation",selector);
        result=method((Word)snapshot,selector,a,b,c,d);
        if(native_array_mutation(selector)){
            Method remove=native_array_primitive(object,"removeObjectAtIndex:"),insert=native_array_primitive(object,"insertObject:atIndex:");
            size_t count=array_view(object,selector).count;
            while(count)remove(object,"removeObjectAtIndex:",--count,0,0,0);
            for(size_t i=0;i<snapshot->count;++i)insert(object,"insertObject:atIndex:",snapshot->items[i],i,0,0);
            result=0;
        }else if(!strcmp(selector,"firstObject") || !strcmp(selector,"lastObject") || !strcmp(selector,"anyObject"))
            result=reference_autorelease(dictionary_reference(result,"retain"));
    }
    active_guest_call_boundary=call.previous;sequence_destroy(snapshot);
    if(failed)propagate_guest_failure();return result;
}
static Word native_array_missing_primitive(Word object,const char *selector) {
    (void)object;stop("Native array must implement its primitive",selector);
}
static Method native_array_fallback(Word object,const char *selector) {
    Word cls=read_word(object);
    if(host_symbol(cls) || !class_inherits(cls,external_class("_OBJC_CLASS_$_NSArray")))return NULL;
    if(!strcmp(selector,"countByEnumeratingWithState:objects:count:"))return (Method)native_array_enumerate;
    const char *const primitives[]={"count","objectAtIndex:","insertObject:atIndex:","removeObjectAtIndex:","replaceObjectAtIndex:withObject:"};
    for(size_t i=0;i<COUNT(primitives);++i)if(!strcmp(selector,primitives[i]))return (Method)native_array_missing_primitive;
    const char *const reads[]={"copy","copyWithZone:","mutableCopy","mutableCopyWithZone:","hash",
        "firstObject","lastObject","anyObject","objectAtIndexedSubscript:","containsObject:","indexOfObject:","indexOfObjectIdenticalTo:",
        "arrayByAddingObject:","subarrayWithRange:","filteredArrayUsingPredicate:","enumerateObjectsUsingBlock:",
        "indexOfObjectPassingTest:","indexesOfObjectsPassingTest:","sortedArrayUsingComparator:","sortedArrayUsingSelector:",
        "sortedArrayUsingDescriptors:","objectEnumerator","reverseObjectEnumerator","makeObjectsPerformSelector:","makeObjectsPerformSelector:withObject:"};
    for(size_t i=0;i<COUNT(reads);++i)if(!strcmp(selector,reads[i]))return (Method)native_array_operation;
    return native_array_mutation(selector) ? (Method)native_array_operation : NULL;
}
