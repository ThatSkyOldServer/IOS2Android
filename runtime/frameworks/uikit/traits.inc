struct DynamicColor { struct UIKitColor color; Word provider; struct MetalLifetime lifetime; };
static _Thread_local unsigned color_resolution_depth;
struct TraitCache { struct HostObject value;struct TraitCache *next; };
static struct TraitCache *trait_cache;
static pthread_mutex_t trait_cache_mutex=PTHREAD_MUTEX_INITIALIZER;
static Word traits_create_values(Word,const char *,Word,double);
static Word traits_create_full(Word,const char *,Word,double,Word);
static void traits_notify(Word,Word);
static void ui_dynamic_text_changed(Word);
static const char *const content_category_names[]={"UICTContentSizeCategoryXS","UICTContentSizeCategoryS","UICTContentSizeCategoryM","UICTContentSizeCategoryL","UICTContentSizeCategoryXL","UICTContentSizeCategoryXXL","UICTContentSizeCategoryXXXL","UICTContentSizeCategoryAccessibilityM","UICTContentSizeCategoryAccessibilityL","UICTContentSizeCategoryAccessibilityXL","UICTContentSizeCategoryAccessibilityXXL","UICTContentSizeCategoryAccessibilityXXXL"};
static const double content_category_scales[]={.82,.88,.94,1,1.12,1.23,1.35,1.65,1.94,2.35,2.76,3.12};
static unsigned traits_category_index(Word category) {
    if(!category)return 0;const char *value=string_bytes(category,"Content size category");
    if(!strcmp(value,"UICTContentSizeCategoryUnspecified"))return 0;
    for(unsigned i=0;i<COUNT(content_category_names);++i)if(!strcmp(value,content_category_names[i]))return i+1;
    stop("Unknown preferred content size category",value);return 0;
}
static Word traits_category(Word object,const char *selector) { unsigned index=(unsigned)((((struct HostObject *)object)->content[2]>>32)&15);return copy_string(index ? content_category_names[index-1] : "UICTContentSizeCategoryUnspecified"); }
static Word traits_create_category(Word cls,const char *selector,Word category) { return traits_create_full(cls,selector,0,0,(Word)traits_category_index(category)<<32); }
static double traits_font_scale(Word object) { if(!object)object=traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),"Font traits");unsigned index=(unsigned)((((struct HostObject *)object)->content[2]>>32)&15);return index ? content_category_scales[index-1] : 1; }
static Word traits_legibility(Word object) { return ((((struct HostObject *)object)->content[2]>>36)&15)-1; }
static Word traits_create_legibility(Word cls,const char *selector,long value) { if(value< -1 || value>1)stop("Invalid legibility weight",selector);return traits_create_full(cls,selector,0,0,(Word)(value+1)<<36); }
static Word traits_style(Word object) { return ((struct HostObject *)object)->content[0]; }
static double traits_scale(Word object) { double scale;memcpy(&scale,&((struct HostObject *)object)->content[1],sizeof(scale));return scale; }
static Word traits_create_style(Word cls,const char *selector,Word style) {
    return traits_create_values(cls,selector,style,0);
}
static Word traits_create_values(Word cls,const char *selector,Word style,double scale) {
    return traits_create_full(cls,selector,style,scale,0);
}
static Word traits_create_full(Word cls,const char *selector,Word style,double scale,Word dimensions) {
    if(style>2 || !isfinite(scale) || scale<0)stop("Invalid interface traits",selector);
    if(cls!=external_class("_OBJC_CLASS_$_UITraitCollection"))stop("Native trait subclass construction is unavailable",selector);
    Word bits;memcpy(&bits,&scale,sizeof(bits));pthread_mutex_lock(&trait_cache_mutex);
    struct TraitCache *entry=trait_cache;while(entry && (entry->value.content[0]!=style || entry->value.content[1]!=bits || entry->value.content[2]!=dimensions))entry=entry->next;
    if(!entry){entry=calloc(1,sizeof(*entry));if(!entry){pthread_mutex_unlock(&trait_cache_mutex);stop("Allocation failed",selector);}entry->value.isa=cls;entry->value.content[0]=style;entry->value.content[1]=bits;entry->next=trait_cache;trait_cache=entry;}
    entry->value.content[2]=dimensions;pthread_mutex_unlock(&trait_cache_mutex);return (Word)&entry->value;
}
static const char *const trait_names[]={"userInterfaceIdiom","horizontalSizeClass","verticalSizeClass","displayGamut","layoutDirection","forceTouchCapability","accessibilityContrast","userInterfaceLevel"};
static const char *const trait_factories[]={"traitCollectionWithUserInterfaceIdiom:","traitCollectionWithHorizontalSizeClass:","traitCollectionWithVerticalSizeClass:","traitCollectionWithDisplayGamut:","traitCollectionWithLayoutDirection:","traitCollectionWithForceTouchCapability:","traitCollectionWithAccessibilityContrast:","traitCollectionWithUserInterfaceLevel:"};
static int trait_negative_unspecified(unsigned i) { return i==0 || i==3 || i==4 || i==6 || i==7; }
static Word traits_dimension(Word object,const char *selector) {
    for(unsigned i=0;i<COUNT(trait_names);++i)if(!strcmp(selector,trait_names[i])){Word value=(((struct HostObject *)object)->content[2]>>(i*4))&15;return trait_negative_unspecified(i) ? value-1 : value;}return 0;
}
static Word traits_dimension_factory(Word cls,const char *selector,long value) {
    for(unsigned i=0;i<COUNT(trait_factories);++i)if(!strcmp(selector,trait_factories[i])){
        long encoded=trait_negative_unspecified(i) ? value+1 : value;long maximum=i==0 ? 7 : i==3 ? 3 : 2;
        if(encoded<0 || encoded>maximum || (i==3 && value==0))stop("Invalid trait dimension",selector);
        return traits_create_full(cls,selector,0,0,(Word)encoded<<(i*4));
    }
    return 0;
}
static int traits_contains_values(Word object,Word other) {
    struct HostObject *a=(void *)object,*b=(void *)other;
    if(!a || !b || b->isa!=external_class("_OBJC_CLASS_$_UITraitCollection"))return 0;
    if(b->content[0] && a->content[0]!=b->content[0])return 0;if(b->content[1] && a->content[1]!=b->content[1])return 0;
    for(unsigned i=0;i<10;++i){Word mask=(Word)15<<(i*4);if((b->content[2]&mask) && (a->content[2]&mask)!=(b->content[2]&mask))return 0;}return 1;
}
static Word traits_contains(Word object,const char *selector,Word other) { return traits_contains_values(object,other); }
static Word traits_equal(Word object,const char *selector,Word other) { return traits_contains_values(object,other) && traits_contains_values(other,object); }
static Word traits_color_different(Word object,const char *selector,Word other) {
    if(!other)return 1;struct HostObject *a=(void *)object,*b=(void *)other;
    Word mask=((Word)15<<12)|((Word)15<<24)|((Word)15<<28);return a->content[0]!=b->content[0] || (a->content[2]&mask)!=(b->content[2]&mask);
}
static Word traits_create_scale(Word cls,const char *selector,double scale) { return traits_create_values(cls,selector,0,scale); }
static Word traits_combine(Word cls,const char *selector,Word collections) {
    struct ArrayView array=array_view(collections,selector);Word style=0,dimensions=0;double scale=0;
    for(size_t i=0;i<array.count;++i){Word traits=array_view_at(&array,i,selector);
        if(!traits || read_word(traits)!=external_class("_OBJC_CLASS_$_UITraitCollection"))stop("Unsupported trait collection layout",selector);
        Word next_style=traits_style(traits);double next_scale=traits_scale(traits);
        if(next_style)style=next_style;if(next_scale)scale=next_scale;
        for(unsigned j=0;j<10;++j){Word mask=(Word)15<<(j*4),value=((struct HostObject *)traits)->content[2]&mask;if(value)dimensions=(dimensions&~mask)|value;}
    }
    return traits_create_full(cls,selector,style,scale,dimensions);
}
static Word system_trait_snapshot;
static Word traits_platform(Word cls,const char *selector) {
    JNIEnv *env=attached_environment(selector);jclass type=host_class_local(env);
    jmethodID method=(*env)->GetMethodID(env,type,"guestInterfaceTraits","()[I");
    jintArray array=method ? host_call_object(env,method) : NULL;jint values[9]={0};
    int failed=(*env)->ExceptionCheck(env);if(failed)(*env)->ExceptionClear(env);
    if(!failed && array && (*env)->GetArrayLength(env,array)==9)(*env)->GetIntArrayRegion(env,array,0,9,values);else failed=1;
    if(array)(*env)->DeleteLocalRef(env,array);(*env)->DeleteLocalRef(env,type);if(failed)stop("Unable to read interface traits",selector);
    Word dimensions=(values[1]+1)|((Word)values[2]<<4)|((Word)values[3]<<8)|((Word)(values[4]+1)<<12)|((Word)values[5]<<16)|(1UL<<20);
    double font_scale=values[6]/1000.0;unsigned category=0;while(category+1<COUNT(content_category_scales) && font_scale>(content_category_scales[category]+content_category_scales[category+1])*.5)++category;
    dimensions|=(Word)(category+1)<<32;dimensions|=(Word)(values[7]+1)<<24;dimensions|=(Word)(values[8]+1)<<36;
    return traits_create_full(cls,selector,values[0],screen_scale(),dimensions);
}
static Word traits_current(Word cls,const char *selector) {
    if(current_color_traits)return current_color_traits;if(current_system_traits)return current_system_traits;
    if(!system_trait_snapshot)system_trait_snapshot=traits_platform(cls,selector);return system_trait_snapshot;
}
static void traits_restore_current(void *pointer) { current_color_traits=*(Word *)pointer; }
static void traits_perform(Word object,const char *selector,Word block) {
    if(!block || !runtime_block(block))stop("Invalid trait action",selector);Word previous=current_color_traits;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=traits_restore_current,.unwind_state=&previous};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);if(!failed){current_color_traits=object;((void (*)(Word))read_word(block+16))(block);}
    active_guest_call_boundary=call.previous;current_color_traits=previous;if(failed)propagate_guest_failure();
}
static void dynamic_color_destroy(Word object) { struct DynamicColor *color=(void *)object;_Block_release((void *)color->provider);free(color); }
static Word dynamic_color_create(Word cls,const char *selector,Word provider) {
    if(!provider)stop("Missing dynamic color provider",selector);
    struct DynamicColor *color=calloc(1,sizeof(*color));if(!color)stop("Allocation failed",selector);
    color->color.isa=external_class("_OBJC_CLASS_$_I2ADynamicColor");color->provider=(Word)_Block_copy((void *)provider);
    if(!color->provider){free(color);stop("Allocation failed","Dynamic color Block");}
    metal_lifetime_init((Word)color,offsetof(struct DynamicColor,lifetime),dynamic_color_destroy);return (Word)color;
}
static Word dynamic_color_factory(Word cls,const char *selector,Word provider) { return metal_object_autorelease(dynamic_color_create(cls,selector,provider)); }
static Word dynamic_color_init(Word object,const char *selector,Word provider) { Word result=dynamic_color_create(read_word(object),selector,provider);free((void *)object);return result; }
static Word ui_color_resolved(Word object,Word traits) {
    if(!object || read_word(object)!=external_class("_OBJC_CLASS_$_I2ADynamicColor"))return object;
    if(color_resolution_depth>=32)stop("Cyclic dynamic color provider","UIColor");Word previous=current_color_traits;
    struct DynamicColor *color=(void *)metal_object_retain(object);++color_resolution_depth;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word result=0;
    if(!failed){
        current_color_traits=traits ? traits : traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),"Dynamic color");
        Word invoke=read_word(color->provider+16);
        if(invoke<4096 || (invoke&3))stop("Invalid dynamic color provider","UIColor Block");
        result=((Word (*)(Word,Word))invoke)(color->provider,current_color_traits);
        if(result<4096 || (result&(sizeof(Word)-1)))stop("Dynamic provider returned an invalid color","UIColor");
        if(!class_inherits(read_word(result),external_class("_OBJC_CLASS_$_UIColor")))stop("Dynamic provider returned an invalid color","UIColor");
        result=ui_color_resolved(result,current_color_traits);
    }
    active_guest_call_boundary=call.previous;current_color_traits=previous;--color_resolution_depth;metal_object_release(object);if(failed)propagate_guest_failure();return result;
}
static Word ui_color_resolve_method(Word object,const char *selector,Word traits) { return ui_color_resolved(object,traits); }
static Word ui_color_cg(Word object,const char *selector) { return ui_color_resolved(object,0); }
static unsigned view_interface_style(Word object) {
    for(unsigned depth=0;object && depth<128;++depth){
        struct ViewState *state=existing_view_state(object);if(!state)break;
        if(state->interface_style)return state->interface_style;
        int controller=class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController"));
        if(!controller && state->controller){struct ViewState *owner=existing_view_state(state->controller);if(owner && owner->interface_style)return owner->interface_style;}
        if(state->parent)object=state->parent;
        else if(controller && state->owner_window)object=state->owner_window;
        else if(state->view && !controller)object=state->view;
        else if(controller && state->view){struct ViewState *view=existing_view_state(state->view);object=view ? view->parent : 0;}
        else break;
    }
    if(current_system_traits)return (unsigned)traits_style(current_system_traits);
    Word previous=current_color_traits;current_color_traits=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word traits=0;
    if(!failed)traits=traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),"Interface style");
    active_guest_call_boundary=call.previous;current_color_traits=previous;if(failed)propagate_guest_failure();
    return (unsigned)traits_style(traits);
}
static Word view_traits(Word object,const char *selector) {
    Word base=current_system_traits ? current_system_traits : traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),selector);
    Word controller=0,chain[128],override_style=0;unsigned count=0;
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController")))controller=object;
    else for(Word view=object;view && !controller;view=view_state(view)->parent)controller=view_state(view)->controller;
    for(Word value=controller;value;value=view_state(value)->parent){if(count==COUNT(chain))stop("Cyclic trait hierarchy",selector);chain[count++]=value;}
    while(count){Word override=view_state(chain[--count])->trait_override;if(!override)continue;Word collections[]={base,override};Word array=new_array(external_class("_OBJC_CLASS_$_NSArray"),selector,collections,2);base=traits_combine(external_class("_OBJC_CLASS_$_UITraitCollection"),selector,array);metal_object_release(array);if(traits_style(override))override_style=traits_style(override);}
    Word style=view_interface_style(object);if(override_style && !view_state(object)->interface_style)style=override_style;
    return traits_create_full(external_class("_OBJC_CLASS_$_UITraitCollection"),selector,style,traits_scale(base),((struct HostObject *)base)->content[2]);
}
#include "trait_changes.inc"
static Word view_override_style(Word object) { return view_state(object)->interface_style; }
static void view_set_override_style(Word object,const char *selector,Word style) {
    if(style>2)stop("Invalid interface style",selector);
    struct ViewState *state=view_state(object);if(state->interface_style==style)return;
    struct Sequence *affected=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    for(struct ViewState *item=view_states;item;item=item->next){
        Word cls=read_word(item->object);
        if(!class_inherits(cls,external_class("_OBJC_CLASS_$_UIView")) && !class_inherits(cls,external_class("_OBJC_CLASS_$_UIViewController")))continue;
        sequence_add(affected,selector,item->object);
    }
    unsigned *before=calloc(affected->count,sizeof(*before));if(!before && affected->count){sequence_destroy(affected);stop("Allocation failed",selector);}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    for(size_t i=0;i<affected->count;++i)before[i]=view_interface_style(affected->items[i]);
    state->interface_style=(unsigned)style;
    for(size_t i=0;i<affected->count;++i){Word target=affected->items[i];if(before[i]==view_interface_style(target))continue;
        Word current=view_traits(target,selector);Word previous=traits_create_full(external_class("_OBJC_CLASS_$_UITraitCollection"),selector,before[i],traits_scale(current),((struct HostObject *)current)->content[2]);
        traits_notify(target,previous);
        struct ViewState *view=view_state(target);view->composition_synced=0;view->needs_display=1;
    }
    }
    active_guest_call_boundary=call.previous;free(before);sequence_destroy(affected);if(failed)propagate_guest_failure();
    Word root=state->view && class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController")) ? state->view : object;
    view_sync_subtree(root);
}
static unsigned traits_delivery_pending;
static void traits_deliver_change(void *context) {
    traits_delivery_pending=0;if(!application_ready)return;
    Word previous=system_trait_snapshot,next=traits_platform(external_class("_OBJC_CLASS_$_UITraitCollection"),"Trait update");
    if(!previous){system_trait_snapshot=next;return;}if(previous==next)return;
    struct Sequence *objects=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    for(struct ViewState *state=view_states;state;state=state->next)
        if(class_inherits(read_word(state->object),external_class("_OBJC_CLASS_$_UIView")) || class_inherits(read_word(state->object),external_class("_OBJC_CLASS_$_UIViewController")))sequence_add(objects,"Trait update",state->object);
    Word *old=calloc(objects->count,sizeof(Word));if(objects->count && !old){sequence_destroy(objects);stop("Allocation failed","Trait update");}
    Word saved=current_system_traits;current_system_traits=previous;
    for(size_t i=0;i<objects->count;++i)old[i]=view_traits(objects->items[i],"Trait update");
    system_trait_snapshot=next;current_system_traits=next;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
        for(size_t i=0;i<objects->count;++i){Word object=objects->items[i],traits=view_traits(object,"Trait update");if(traits_equal(old[i],"isEqual:",traits))continue;
            traits_notify(object,old[i]);
            struct ViewState *state=view_state(object);state->composition_synced=0;state->needs_display=1;view_request_layout(object,"Trait update");
        }
        for(size_t i=0;i<objects->count;++i){struct ViewState *state=view_state(objects->items[i]);if(!state->parent && class_inherits(read_word(state->object),external_class("_OBJC_CLASS_$_UIView")))view_sync_subtree(state->object);}
        if(traits_change_mask(previous,next)&(1U<<10)){Word info=empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));map_set((void *)info,"Content size change",traits_category(next,"Content size category"),copy_string("UIContentSizeCategoryNewValueKey"));notification_post_name(0,"Content size change",copy_string("UIContentSizeCategoryDidChangeNotification"),application_object,info);metal_object_release(info);}
    }
    active_guest_call_boundary=call.previous;current_system_traits=saved;free(old);sequence_destroy(objects);if(failed)propagate_guest_failure();
}
JNIEXPORT void JNICALL HOST_JNI(HostActivity_guestTraitsChanged)(JNIEnv *env,jobject instance) {
    if(application_ready && !traits_delivery_pending){traits_delivery_pending=1;schedule_main_function(traits_deliver_change,NULL);}
}
static Method traits_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver)return NULL;Word cls=class_receiver ? object : read_word(object);
    if(!class_receiver && cls==external_class("_OBJC_CLASS_$_I2ADynamicColor")){
        if(!strcmp(selector,"getRed:green:blue:alpha:"))return (Method)ui_color_get_rgba;
        if(!strcmp(selector,"colorWithAlphaComponent:"))return (Method)ui_color_alpha;
        if(!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:"))return (Method)metal_object_retain;
        if(!strcmp(selector,"set") || !strcmp(selector,"setFill") || !strcmp(selector,"setStroke"))return (Method)ui_color_set;
    }
    if(!strcmp(receiver,"_OBJC_CLASS_$_UITraitCollection")){
        if(class_receiver){if(!strcmp(selector,"currentTraitCollection"))return (Method)traits_current;
            if(!strcmp(selector,"traitCollectionWithPreferredContentSizeCategory:"))return (Method)traits_create_category;
            if(!strcmp(selector,"traitCollectionWithLegibilityWeight:"))return (Method)traits_create_legibility;
            for(unsigned i=0;i<COUNT(trait_factories);++i)if(!strcmp(selector,trait_factories[i]))return (Method)traits_dimension_factory;
            if(!strcmp(selector,"traitCollectionWithUserInterfaceStyle:"))return (Method)traits_create_style;
            if(!strcmp(selector,"traitCollectionWithDisplayScale:"))return (Method)traits_create_scale;
            if(!strcmp(selector,"traitCollectionWithTraitsFromCollections:"))return (Method)traits_combine;
        }else{if(!strcmp(selector,"userInterfaceStyle"))return (Method)traits_style;
            if(!strcmp(selector,"preferredContentSizeCategory"))return (Method)traits_category;
            if(!strcmp(selector,"legibilityWeight"))return (Method)traits_legibility;
            for(unsigned i=0;i<COUNT(trait_names);++i)if(!strcmp(selector,trait_names[i]))return (Method)traits_dimension;
            if(!strcmp(selector,"containsTraitsInCollection:"))return (Method)traits_contains;
            if(!strcmp(selector,"isEqual:"))return (Method)traits_equal;
            if(!strcmp(selector,"hasDifferentColorAppearanceComparedToTraitCollection:"))return (Method)traits_color_different;
            if(!strcmp(selector,"performAsCurrentTraitCollection:"))return (Method)traits_perform;
            if(!strcmp(selector,"displayScale"))return (Method)traits_scale;
            if(!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:"))return (Method)identity;}
    }
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIColor"))){if(class_receiver && !strcmp(selector,"colorWithDynamicProvider:"))return (Method)dynamic_color_factory;if(!class_receiver){if(!strcmp(selector,"initWithDynamicProvider:"))return (Method)dynamic_color_init;if(!strcmp(selector,"resolvedColorWithTraitCollection:"))return (Method)ui_color_resolve_method;if(!strcmp(selector,"CGColor"))return (Method)ui_color_cg;}}
    if(!class_receiver){int controller=class_inherits(cls,external_class("_OBJC_CLASS_$_UIViewController"));int view=class_inherits(cls,external_class("_OBJC_CLASS_$_UIView")) || controller;
        if(controller && !strcmp(selector,"setOverrideTraitCollection:forChildViewController:"))return (Method)traits_set_child;
        if(controller && !strcmp(selector,"overrideTraitCollectionForChildViewController:"))return (Method)traits_get_child;
        if(view && !strcmp(selector,"registerForTraitChanges:withHandler:"))return (Method)traits_register_handler;
        if(view && !strcmp(selector,"registerForTraitChanges:withTarget:action:"))return (Method)traits_register_target;
        if(view && !strcmp(selector,"registerForTraitChanges:withAction:"))return (Method)traits_register_action;
        if(view && !strcmp(selector,"unregisterForTraitChanges:"))return (Method)traits_unregister;
        if(view && !strcmp(selector,"overrideUserInterfaceStyle"))return (Method)view_override_style;
        if(view && !strcmp(selector,"setOverrideUserInterfaceStyle:"))return (Method)view_set_override_style;
        if(view && !strcmp(selector,"traitCollectionDidChange:"))return (Method)noop;
        if(!strcmp(selector,"traitCollection") && (view || class_inherits(cls,external_class("_OBJC_CLASS_$_UIScreen"))))return (Method)view_traits;}
    return NULL;
}
