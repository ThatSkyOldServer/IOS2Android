/* Registrations are owned by the environment; callbacks use a held snapshot. */
struct TraitRegistration { Word isa,owner,target,handler;char *action;unsigned mask,active; };
static void traits_registration_destroy(Word object) {
    struct TraitRegistration *record=(void *)object;destroy_weak(&record->owner);destroy_weak(&record->target);if(record->handler)_Block_release((void *)record->handler);free(record->action);free(record);
}
static unsigned traits_change_mask(Word previous,Word next) {
    struct HostObject *a=(void *)previous,*b=(void *)next;if(!a)return 0xfff;
    unsigned mask=(a->content[0]!=b->content[0]) | ((a->content[1]!=b->content[1])<<1);
    for(unsigned i=0;i<10;++i)if(((a->content[2]^b->content[2])>>(4*i))&15)mask|=1U<<(i+2);return mask;
}
static unsigned traits_registration_mask(Word classes,const char *selector) {
    const char *names[]={"UITraitUserInterfaceStyle","UITraitDisplayScale","UITraitUserInterfaceIdiom","UITraitHorizontalSizeClass","UITraitVerticalSizeClass","UITraitDisplayGamut","UITraitLayoutDirection","UITraitForceTouchCapability","UITraitAccessibilityContrast","UITraitUserInterfaceLevel","UITraitPreferredContentSizeCategory","UITraitLegibilityWeight"};
    struct ArrayView array=array_view(classes,selector);unsigned mask=0;
    for(size_t i=0;i<array.count;++i){Word cls=array_view_at(&array,i,selector);const char *name=class_name(cls);if(name && !strncmp(name,"_OBJC_CLASS_$_",14))name+=14;int found=0;
        for(unsigned j=0;name && j<COUNT(names);++j)if(!strcmp(name,names[j])){mask|=1U<<j;found=1;break;}
        if(!found)stop("Unsupported trait definition",name ? name : selector);
    }return mask;
}
static Word traits_register(Word object,const char *selector,Word classes,Word target,const char *action,Word handler) {
    if(gettid()!=getpid())stop("Trait registration must run on the UI thread",selector);
    if((handler && !runtime_block(handler)) || (!handler && !action))stop("Missing trait change callback",selector);
    unsigned mask=traits_registration_mask(classes,selector);if(!mask)stop("Empty trait registration",selector);
    struct TraitRegistration *record=calloc(1,sizeof(*record));if(!record)stop("Allocation failed",selector);
    record->isa=external_class("_OBJC_CLASS_$_I2ATraitRegistration");record->mask=mask;record->active=1;
    allocation_lifetime_init((Word)record,traits_registration_destroy,MANAGED_WEAK);
    store_weak(&record->owner,object);store_weak(&record->target,target ? target : object);
    if(handler)record->handler=(Word)_Block_copy((void *)handler);if(action){record->action=strdup(action);if(!record->action){metal_object_release((Word)record);stop("Allocation failed",selector);}}
    struct ViewState *state=view_state(object);if(!state->trait_registrations)state->trait_registrations=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));
    sequence_add((void *)state->trait_registrations,selector,(Word)record);return metal_object_autorelease((Word)record);
}
static Word traits_register_handler(Word object,const char *selector,Word classes,Word handler) { return traits_register(object,selector,classes,0,NULL,handler); }
static Word traits_register_target(Word object,const char *selector,Word classes,Word target,const char *action) { return traits_register(object,selector,classes,target,action,0); }
static Word traits_register_action(Word object,const char *selector,Word classes,const char *action) { return traits_register(object,selector,classes,object,action,0); }
static void traits_unregister(Word object,const char *selector,Word registration) {
    if(gettid()!=getpid())stop("Trait unregistration must run on the UI thread",selector);
    if(!registration || read_word(registration)!=external_class("_OBJC_CLASS_$_I2ATraitRegistration"))return;
    struct TraitRegistration *record=(void *)registration;if(record->owner!=object)return;record->active=0;
    Word list=view_state(object)->trait_registrations;if(list)sequence_remove((void *)list,selector,registration);
}
static void traits_notify(Word object,Word previous) {
    Word next=view_traits(object,"Trait change");unsigned mask=traits_change_mask(previous,next);if(!mask)return;
    ui_dynamic_text_changed(object);
    struct Sequence *snapshot=ui_array_snapshot(view_state(object)->trait_registrations,"Trait change registrations");
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=snapshot};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){Method changed=find_implementation(object,"traitCollectionDidChange:");if(changed)changed(object,"traitCollectionDidChange:",previous,0,0,0);
        for(size_t i=0;i<snapshot->count;++i){struct TraitRegistration *record=(void *)snapshot->items[i];if(!record->active || !(record->mask&mask))continue;
            if(record->handler)((void (*)(Word,Word,Word))read_word(record->handler+16))(record->handler,object,previous);
            else{Word target=load_weak_retained(&record->target);if(target){Method method=find_implementation(target,record->action);if(method)method(target,record->action,object,previous,0,0);metal_object_release(target);}}
        }
    }active_guest_call_boundary=call.previous;metal_object_release((Word)snapshot);if(failed)propagate_guest_failure();
}
static Word traits_get_child(Word object,const char *selector,Word child) { return child && view_state(child)->parent==object ? view_state(child)->trait_override : 0; }
static void traits_set_child(Word object,const char *selector,Word collection,Word child) {
    if(gettid()!=getpid())stop("Trait override must run on the UI thread",selector);
    if(!child || view_state(child)->parent!=object || (collection && read_word(collection)!=external_class("_OBJC_CLASS_$_UITraitCollection")))stop("Invalid child trait override",selector);
    if(view_state(child)->trait_override==collection)return;
    struct Sequence *objects=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    for(struct ViewState *state=view_states;state;state=state->next)if(class_inherits(read_word(state->object),external_class("_OBJC_CLASS_$_UIView")) || class_inherits(read_word(state->object),external_class("_OBJC_CLASS_$_UIViewController")))sequence_add(objects,selector,state->object);
    Word *old=calloc(objects->count,sizeof(Word));if(!old && objects->count){sequence_destroy(objects);stop("Allocation failed",selector);}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){for(size_t i=0;i<objects->count;++i)old[i]=view_traits(objects->items[i],selector);store_strong(&view_state(child)->trait_override,collection);
        for(size_t i=0;i<objects->count;++i){Word target=objects->items[i];if(traits_equal(old[i],"isEqual:",view_traits(target,selector)))continue;traits_notify(target,old[i]);view_state(target)->composition_synced=0;view_state(target)->needs_display=1;view_request_layout(target,selector);}
        Word view=controller_loaded_view(child);if(view)view_sync_subtree(view);
    }
    active_guest_call_boundary=call.previous;free(old);sequence_destroy(objects);if(failed)propagate_guest_failure();
}
