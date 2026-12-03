/* KVC uses declared accessor types and original ivar metadata. */
static const char *key_accessor(Word object,Word key,int setter,const char *operation) {
    if (!key) stop("Nil key",operation);
    const char *name=string_bytes(key,operation);
    size_t length=strlen(name);
    if (!length) return NULL;
    if (length>SIZE_MAX-8) stop("Key too long",operation);
    char *buffer=malloc(length+8);
    if (!buffer) stop("Allocation failed",operation);
    const char *result=NULL;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) {
        const char *prefixes[]={setter ? "set" : "get",setter ? "_set" : "","is","_"};
        for (unsigned i=0;i<(setter ? 2U : 4U);++i) {
            char first=name[0];
            if ((setter || i==0 || i==2) && first>='a' && first<='z') first-=32;
            snprintf(buffer,length+8,"%s%c%s%s",prefixes[i],first,name+1,setter ? ":" : "");
            if (find_implementation(object,buffer)) { result=register_selector(buffer,1,1); break; }
        }
    }
    active_guest_call_boundary=call.previous; free(buffer);
    if (failed) propagate_guest_failure();
    return result;
}
static const char *key_accessor_encoding(Word object,const char *action,int setter) {
    struct MethodRecord *record=(void *)instance_method(read_word(object),action);
    if (record && record->types) return record->types;
    const char *encoding=signature_bridge_encoding(action);
    if (encoding) return encoding;
    (void)setter;
    stop("Missing declared key-value accessor type",action);
}
static Word key_box_value(struct InvocationType *type,const void *bytes,const char *operation) {
    if (type->code=='@' || type->code=='#') return read_word((Word)bytes);
    if (type->code=='B') return number_bool(external_class("_OBJC_CLASS_$_NSNumber"),operation,*(const unsigned char *)bytes!=0);
    if (strchr("cCsSiIlLqQ",type->code)) return number_integer(invocation_integer(type,bytes));
    if (type->code=='f') { float value; memcpy(&value,bytes,sizeof(value)); return real_number_factory(external_class("_OBJC_CLASS_$_NSNumber"),"numberWithDouble:",value); }
    if (type->code=='d') { double value; memcpy(&value,bytes,sizeof(value)); return real_number_factory(external_class("_OBJC_CLASS_$_NSNumber"),"numberWithDouble:",value); }
    if (!type->size) stop("Unsupported key-value return type",operation);
    return value_encoded(external_class("_OBJC_CLASS_$_NSValue"),operation,bytes,type->encoding);
}
static int key_unbox_value(Word object,Word key,Word value,struct InvocationType *type,void *bytes,const char *operation) {
    if (type->code=='@' || type->code=='#') { memcpy(bytes,&value,sizeof(value)); return 1; }
    if (!value) {
        Method nil=find_implementation(object,"setNilValueForKey:");
        if (!nil) stop("Nil key-value scalar",string_bytes(key,operation));
        nil(object,"setNilValueForKey:",key,0,0,0); return 0;
    }
    if (type->code=='f' || type->code=='d') {
        const char *selector=type->code=='f' ? "floatValue" : "doubleValue";
        Method convert=find_implementation(value,selector);
        if (!convert) stop("Missing key-value scalar conversion",selector);
        if (type->code=='f') { float number=((float (*)(Word,const char *))convert)(value,selector); memcpy(bytes,&number,sizeof(number)); }
        else { double number=((double (*)(Word,const char *))convert)(value,selector); memcpy(bytes,&number,sizeof(number)); }
        return 1;
    }
    const char *codes="cCsSiIlLqQB";
    const char *conversions[]={"charValue","unsignedCharValue","shortValue","unsignedShortValue","intValue","unsignedIntValue","longValue","unsignedLongValue","longLongValue","unsignedLongLongValue","boolValue"};
    const char *code=strchr(codes,type->code);
    if (code) {
        const char *selector=conversions[code-codes]; Method convert=find_implementation(value,selector);
        if (!convert) stop("Missing key-value scalar conversion",selector);
        Word number=convert(value,selector,0,0,0,0);
        if (type->code=='B') number=(number&255)!=0;
        memcpy(bytes,&number,type->size); return 1;
    }
    Method encoding=find_implementation(value,"objCType");
    if (!encoding) stop("Missing key-value boxed type",operation);
    const char *actual=(void *)encoding(value,"objCType",0,0,0,0);
    if (!actual || strcmp(actual,type->encoding)) stop("Incompatible key-value boxed type",type->encoding);
    Method get=find_implementation(value,"getValue:size:");
    if (get) get(value,"getValue:size:",(Word)bytes,type->size,0,0);
    else {
        get=find_implementation(value,"getValue:");
        if (!get) stop("Missing key-value boxed conversion",operation);
        get(value,"getValue:",(Word)bytes,0,0,0);
    }
    return 1;
}
struct KeyAccessorUnwind { Word invocation,signature; };
static void key_accessor_unwind(void *pointer) { struct KeyAccessorUnwind *state=pointer;metal_object_release(state->invocation);metal_object_release(state->signature); }
static Word key_invoke_accessor(Word object,const char *operation,const char *action,Word key,Word value,int setter) {
    Word signature=signature_create_owned(external_class("_OBJC_CLASS_$_NSMethodSignature"),operation,key_accessor_encoding(object,action,setter));
    struct SignatureState *type=signature_state(signature);
    if (type->count!=(setter ? 3U : 2U) || (setter ? type->result.code!='v' || !type->arguments[2].size : !type->result.size)) {
        metal_object_release(signature); stop("Invalid key-value accessor signature",action);
    }
    Word invocation=invocation_create_owned(external_class("_OBJC_CLASS_$_NSInvocation"),operation,signature),result=0;
    struct KeyAccessorUnwind unwind={invocation,signature};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=key_accessor_unwind,.unwind_state=&unwind}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed && (!setter || key_unbox_value(object,key,value,&type->arguments[2],invocation_state(invocation)->arguments[2],operation))) {
        invocation_target(invocation,operation,object); invocation_selector(invocation,operation,action); invocation_invoke(invocation);
        if (!setter) result=key_box_value(&type->result,invocation_state(invocation)->result,operation);
    }
    active_guest_call_boundary=call.previous;
    metal_object_release(invocation); metal_object_release(signature);
    if (failed) propagate_guest_failure();
    return result;
}
static const struct GuestIvar *key_direct_ivar(Word object,Word key,int setter,const char *operation) {
    Word cls=read_word(object);Method policy=find_implementation(cls,"accessInstanceVariablesDirectly");
    if(policy && !(policy(cls,"accessInstanceVariablesDirectly",0,0,0,0)&255))return NULL;
    const char *name=string_bytes(key,operation);size_t length=strlen(name);if(!length)return NULL;
    if(length>SIZE_MAX-32)stop("Key too long",operation);
    char *buffer=malloc(length+32);if(!buffer)stop("Allocation failed",operation);
    const struct GuestIvar *result=NULL;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        if(!setter){
            char first=name[0];if(first>='a' && first<='z')first-=32;
            snprintf(buffer,length+32,"countOf%c%s",first,name+1);
            if(find_implementation(object,buffer)){
                snprintf(buffer,length+32,"objectIn%c%sAtIndex:",first,name+1);int array=find_implementation(object,buffer)!=NULL;
                snprintf(buffer,length+32,"%sAtIndexes:",name);array|=find_implementation(object,buffer)!=NULL;
                snprintf(buffer,length+32,"enumeratorOf%c%s",first,name+1);int set=find_implementation(object,buffer)!=NULL;
                snprintf(buffer,length+32,"memberOf%c%s:",first,name+1);set&=find_implementation(object,buffer)!=NULL;
                if(array || set)stop("Key-value collection proxy is not implemented",name);
            }
        }
        const char *prefixes[]={"_","_is","","is"};
        for(unsigned i=0;i<COUNT(prefixes);++i){
            char first=name[0];if((i==1 || i==3) && first>='a' && first<='z')first-=32;
            snprintf(buffer,length+5,"%s%c%s",prefixes[i],first,name+1);
            result=class_instance_ivar(cls,buffer);if(result)break;
        }
    }
    active_guest_call_boundary=call.previous;free(buffer);if(failed)propagate_guest_failure();return result;
}
static Word key_access_ivar(Word object,Word key,Word value,const struct GuestIvar *ivar,int setter,const char *operation) {
    struct IvarAccess *access=ivar_access(object,ivar);
    const char *end=ivar->type;struct InvocationType type=invocation_type(&end,0);
    if(!type.size || type.size!=access->size || *end){free(type.encoding);stop("Unsupported key-value ivar type",operation);}
    void *bytes=malloc(type.size);if(!bytes){free(type.encoding);stop("Allocation failed",operation);}
    Word result=0;volatile Word held_value=0;struct KeyChange *volatile change=NULL;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if(!failed){
        if(setter){
            if(key_unbox_value(object,key,value,&type,bytes,operation)){
                if(automatic_key_interested(object,key)){
                    if(type.code=='@'){held_value=sequence_item_reference(read_word((Word)bytes),"retain");Word held=held_value;memcpy(bytes,&held,sizeof(held));}
                    change=key_change_begin(object,operation,key,1);
                }
                if(type.code=='@' || type.code=='#')object_set_ivar_strong(object,ivar,read_word((Word)bytes));
                else memcpy((void *)(object+access->offset),bytes,type.size);
                struct KeyChange *completed=change;change=NULL;automatic_key_end(completed,0);
            }
        }else if(type.code=='@' || type.code=='#')result=object_get_ivar(object,ivar);
        else {memcpy(bytes,(void *)(object+access->offset),type.size);result=key_box_value(&type,bytes,operation);}
    }
    active_guest_call_boundary=call.previous;if(change)automatic_key_end(change,1);sequence_item_reference(held_value,"release");free(bytes);free(type.encoding);
    if(failed)propagate_guest_failure();return result;
}
static Word key_value(Word object,const char *selector,Word key) {
    if (!object) return 0;
    if (host_dictionary_layout(object)) return map_get((void *)object,selector,key);
    const char *action=key_accessor(object,key,0,selector);
    if (action) return key_invoke_accessor(object,selector,action,key,0,0);
    const struct GuestIvar *ivar=key_direct_ivar(object,key,0,selector);
    if(ivar)return key_access_ivar(object,key,0,ivar,0,selector);
    Method undefined=find_implementation(object,"valueForUndefinedKey:");
    if (undefined) return undefined(object,"valueForUndefinedKey:",key,0,0,0);
    stop("Undefined key-value getter",string_bytes(key,selector));
}
static void key_set_value(Word object,const char *selector,Word value,Word key) {
    if (!object) return;
    const char *action=key_accessor(object,key,1,selector);
    if (action) { key_invoke_accessor(object,selector,action,key,value,1); return; }
    const struct GuestIvar *ivar=key_direct_ivar(object,key,1,selector);
    if(ivar){key_access_ivar(object,key,value,ivar,1,selector);return;}
    Method undefined=find_implementation(object,"setValue:forUndefinedKey:");
    if (undefined) { undefined(object,"setValue:forUndefinedKey:",value,key,0,0); return; }
    stop("Undefined key-value setter",string_bytes(key,selector));
}
static void key_set_values(Word object,const char *selector,Word values) {
    if (!object) return;
    if (!values || !class_inherits(read_word(values),external_class("_OBJC_CLASS_$_NSDictionary"))) stop("Invalid key-value dictionary",selector);
    Method set=find_implementation(object,"setValue:forKey:");
    if (!set) stop("Missing key-value setter",selector);
    struct GuestMap *snapshot=(void *)map_copy((void *)values,"copy");
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);
    if (!failed) for (size_t i=0;i<snapshot->count;++i) {
        Word key=snapshot->entries[i].key,value=snapshot->entries[i].value;
        if (!class_inherits(read_word(key),external_class("_OBJC_CLASS_$_NSString"))) stop("Invalid key-value dictionary key",selector);
        if (value && class_inherits(read_word(value),external_class("_OBJC_CLASS_$_NSNull"))) value=0;
        set(object,"setValue:forKey:",value,key,0,0);
    }
    active_guest_call_boundary=call.previous; map_destroy(snapshot);
    if (failed) propagate_guest_failure();
}
static Word key_path_access(Word object,const char *selector,Word path,Word value,int setter) {
    if (!path) stop("Nil key path",selector);
    struct Sequence *parts=(void *)split_string(path,selector,copy_string("."));
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary}; active_guest_call_boundary=&call;
    int failed=setjmp(call.environment); Word result=object;
    if (!failed) for (size_t i=0;i<parts->count && result;++i) {
        int write=setter && i+1==parts->count;
        const char *action=write ? "setValue:forKey:" : "valueForKey:";
        Method method=find_implementation(result,action);
        if (!method) stop("Missing key-path accessor",action);
        if (write) method(result,action,value,parts->items[i],0,0);
        else result=method(result,action,parts->items[i],0,0,0);
    }
    active_guest_call_boundary=call.previous; sequence_destroy(parts);
    if (failed) propagate_guest_failure();
    return result;
}
static Word key_path_value(Word object,const char *selector,Word path) { return key_path_access(object,selector,path,0,0); }
static void key_path_set_value(Word object,const char *selector,Word value,Word path) { key_path_access(object,selector,path,value,1); }
