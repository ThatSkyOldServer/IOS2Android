static int key_indexes_equal(Word a,Word b) {
    if(a==b)return 1;if(!a || !b)return 0;
    Method af=find_implementation(a,"firstIndex"),bf=find_implementation(b,"firstIndex"),an=find_implementation(a,"indexGreaterThanIndex:"),bn=find_implementation(b,"indexGreaterThanIndex:");
    if(!af || !bf || !an || !bn)return 0;
    Word x=af(a,"firstIndex",0,0,0,0),y=bf(b,"firstIndex",0,0,0,0);
    for(;;){if(x!=y)return 0;if(x==INT64_MAX)return 1;Word old=x;x=an(a,"indexGreaterThanIndex:",x,0,0,0);y=bn(b,"indexGreaterThanIndex:",y,0,0,0);if(x!=INT64_MAX && x<=old)stop("Invalid KVO index enumeration","KVO");}
}
static Word key_indexed_values(Word array,Word indexes,const char *selector) {
    struct ArrayView view=array_view(array,selector);
    struct Sequence *result=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    Method first=find_implementation(indexes,"firstIndex"),next=find_implementation(indexes,"indexGreaterThanIndex:");
    if(!first || !next)stop("KVO indexes must be an NSIndexSet",selector);
    Word index=first(indexes,"firstIndex",0,0,0,0);
    while(index!=INT64_MAX){sequence_add(result,selector,array_view_at(&view,index,selector));
        Word following=next(indexes,"indexGreaterThanIndex:",index,0,0,0);
        if(following!=INT64_MAX && following<=index)stop("Invalid index enumeration",selector);index=following;}
    return (Word)result;
}
static Word key_set_snapshot(Word set,const char *selector) {
    if(!set || !class_inherits(read_word(set),external_class("_OBJC_CLASS_$_NSSet")))stop("KVO set value must be an NSSet",selector);
    Method all=find_implementation(set,"allObjects");if(!all)stop("Missing set primitive",selector);
    return sequence_from_array(external_class("_OBJC_CLASS_$_NSSet"),selector,(void *)all(set,"allObjects",0,0,0,0));
}
static Word key_set_difference(Word first,Word second,const char *selector) {
    struct Sequence *a=(void *)first,*b=(void *)second,*result=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSSet"));
    for(size_t i=0;i<a->count;++i)if(!sequence_contains(b,selector,a->items[i]))sequence_add(result,selector,a->items[i]);
    return (Word)result;
}
static void key_collection_capture(struct KeyChange *change,const char *selector) {
    Word value=key_value(change->object,selector,change->key.string);
    if(change->set_mutation){
        change->collection_before=key_set_snapshot(value,selector);
        Word old_objects=change->mutation_objects;change->mutation_objects=key_set_snapshot(old_objects,selector);dictionary_reference(old_objects,"release");
        change->kind=change->set_mutation==1 ? 2 : change->set_mutation==4 ? 1 : 3;
        if(change->set_mutation==4)change->old=metal_object_retain(change->collection_before);
        else if(change->set_mutation==2){
            struct Sequence *before=(void *)change->collection_before,*removed=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSSet"));
            for(size_t i=0;i<before->count;++i)if(sequence_contains((void *)change->mutation_objects,selector,before->items[i]))sequence_add(removed,selector,before->items[i]);
            change->old=(Word)removed;
        }else if(change->set_mutation==3)change->old=key_set_difference(change->collection_before,change->mutation_objects,selector);
    }else if(change->kind!=2)change->old=key_indexed_values(value,change->indexes,selector);
}
static Word key_collection_new(struct KeyChange *change,const char *selector) {
    if(!change->set_mutation)return change->kind==3 ? 0 : key_indexed_values(key_value(change->object,selector,change->key.string),change->indexes,selector);
    if(change->kind==3)return 0;
    Word after=key_set_snapshot(key_value(change->object,selector,change->key.string),selector);
    if(change->kind==1)return after;
    Word added=key_set_difference(after,change->collection_before,selector);metal_object_release(after);return added;
}
static void key_will_indexed(Word object,const char *selector,Word kind,Word indexes,Word key) {
    if(kind<2 || kind>4 || !indexes)stop("Invalid indexed KVO change",selector);
    key_change_release(key_change_begin_full(object,selector,key,0,(unsigned)kind,indexes,0,0));
}
static void key_will_set(Word object,const char *selector,Word key,Word mutation,Word objects) {
    if(mutation<1 || mutation>4 || !objects)stop("Invalid set KVO mutation",selector);
    key_change_release(key_change_begin_full(object,selector,key,0,0,0,(unsigned)mutation,objects));
}
