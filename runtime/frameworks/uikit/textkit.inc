/* Storage owns managers and containers; clear borrowed reverse links before destruction. */
struct TextStorage { struct HostObject object;Word managers,delegate;unsigned editing,processing,mask,delivering_mask;struct GuestRange edited,delivering_range;int64_t delta,delivering_delta; };
struct TextLayout { struct HostObject object;Word storage,containers,delegate;unsigned revision; };
struct TextLayoutCache { Word container,traits;unsigned revision;double scale,width,height,padding;jobject layout;size_t start,end;struct GuestRect used;struct TextLayoutCache *next; };
static struct TextLayoutCache *text_layout_caches;
static void textkit_sync_storage(Word);
static struct TextStorage *text_storage(Word object,const char *selector) {
    if(!object || read_word(object)!=external_class("_OBJC_CLASS_$_NSTextStorage"))stop("Native text storage subclass primitives unavailable",selector);return (void *)object;
}
static struct TextLayout *text_layout(Word object,const char *selector) {
    if(!object || read_word(object)!=external_class("_OBJC_CLASS_$_NSLayoutManager"))stop("Native layout manager subclasses unavailable",selector);return (void *)object;
}
static struct TextContainer *textkit_container(Word object,const char *selector) {
    if(!object || read_word(object)!=external_class("_OBJC_CLASS_$_NSTextContainer"))stop("Native text container subclasses unavailable",selector);return (void *)object;
}
static void textkit_cache_remove(Word container) {
    struct TextLayoutCache **slot=&text_layout_caches;
    while(*slot){struct TextLayoutCache *cache=*slot;if(cache->container==container){*slot=cache->next;if(cache->layout){JNIEnv *env=attached_environment("Text layout release");(*env)->DeleteGlobalRef(env,cache->layout);}free(cache);return;}slot=&cache->next;}
}
static void textkit_invalidate(struct TextLayout *manager) {
    ++manager->revision;struct Sequence *containers=(void *)manager->containers;
    for(size_t i=0;i<containers->count;++i)textkit_cache_remove(containers->items[i]);
}
static void text_storage_destroy(Word object) {
    key_observers_remove_object(object);
    struct TextStorage *storage=(void *)object;destroy_weak(&storage->delegate);
    struct Sequence *managers=(void *)storage->managers;
    for(size_t i=0;i<managers->count;++i){struct TextLayout *manager=(void *)managers->items[i];manager->storage=0;textkit_invalidate(manager);}
    sequence_destroy(managers);
    struct AttributedState **slot=&attributed_states;while(*slot && (*slot)->object!=object)slot=&(*slot)->next;
    struct AttributedState *state=*slot;if(state){*slot=state->next;attributed_clear(state);free(state->runs);free(state);}free(storage);
}
static void text_layout_destroy(Word object) {
    key_observers_remove_object(object);
    struct TextLayout *manager=(void *)object;destroy_weak(&manager->delegate);struct Sequence *containers=(void *)manager->containers;
    for(size_t i=0;i<containers->count;++i){struct TextContainer *container=(void *)containers->items[i];container->manager=0;textkit_cache_remove((Word)container);}
    sequence_destroy(containers);free(manager);
}
static Word text_storage_allocate(Word cls) {
    struct TextStorage *storage=calloc(1,sizeof(*storage));if(!storage)stop("Allocation failed","NSTextStorage");storage->object.isa=cls;
    storage->managers=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));storage->edited=(struct GuestRange){INT64_MAX,0};allocation_lifetime_init((Word)storage,text_storage_destroy,0);return (Word)storage;
}
static Word text_layout_allocate(Word cls) {
    struct TextLayout *manager=calloc(1,sizeof(*manager));if(!manager)stop("Allocation failed","NSLayoutManager");manager->object.isa=cls;
    manager->containers=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));manager->revision=1;allocation_lifetime_init((Word)manager,text_layout_destroy,0);return (Word)manager;
}
static void text_storage_remove_manager(Word object,const char *selector,Word value) {
    struct TextStorage *storage=text_storage(object,selector);struct TextLayout *manager=text_layout(value,selector);
    if(manager->storage!=object)return;
    struct Sequence *containers=(void *)manager->containers;for(size_t i=0;i<containers->count;++i)if(((struct TextContainer *)containers->items[i])->owner)stop("Cannot detach storage from an attached text view",selector);
    manager->storage=0;textkit_invalidate(manager);sequence_remove((void *)storage->managers,selector,value);
}
static void text_storage_add_manager(Word object,const char *selector,Word value) {
    struct TextStorage *storage=text_storage(object,selector);struct TextLayout *manager=text_layout(value,selector);
    if(manager->storage==object)return;if(manager->storage)stop("Layout manager already belongs to text storage",selector);
    sequence_add((void *)storage->managers,selector,value);manager->storage=object;textkit_invalidate(manager);
}
static void text_layout_insert_container(Word object,const char *selector,Word value,Word index) {
    struct TextLayout *manager=text_layout(object,selector);struct TextContainer *container=textkit_container(value,selector);
    if(container->manager)stop("Text container already belongs to a layout manager",selector);
    if(container->owner)stop("Attached text container cannot be moved",selector);
    struct Sequence *existing=(void *)manager->containers;
    for(size_t i=0;i<existing->count;++i)if(((struct TextContainer *)existing->items[i])->owner)stop("Multiple containers in a native text editor are unavailable",selector);
    sequence_insert((void *)manager->containers,selector,value,index);container->manager=object;textkit_invalidate(manager);
}
static void text_layout_add_container(Word object,const char *selector,Word value) { struct TextLayout *manager=text_layout(object,selector);text_layout_insert_container(object,selector,value,((struct Sequence *)manager->containers)->count); }
static void text_layout_remove_container(Word object,const char *selector,Word index) {
    struct TextLayout *manager=text_layout(object,selector);struct Sequence *containers=(void *)manager->containers;
    if(index>=containers->count)stop("Text container index out of range",selector);struct TextContainer *container=(void *)containers->items[index];
    if(container->owner)stop("Cannot remove an attached text container",selector);container->manager=0;textkit_invalidate(manager);sequence_remove_at(containers,selector,index);
}
static Word text_storage_managers(Word object,const char *selector) { return metal_object_autorelease(sequence_copy((void *)text_storage(object,selector)->managers,"copy")); }
static Word text_layout_containers(Word object,const char *selector) { return metal_object_autorelease(sequence_copy((void *)text_layout(object,selector)->containers,"copy")); }
static Word text_layout_storage(Word object,const char *selector) { return text_layout(object,selector)->storage; }
static void textkit_delegate_set(Word object,const char *selector,Word delegate) {
    Word *slot=read_word(object)==external_class("_OBJC_CLASS_$_NSTextStorage") ? &text_storage(object,selector)->delegate : &text_layout(object,selector)->delegate;store_weak(slot,delegate);
}
static Word textkit_delegate(Word object,const char *selector) {
    Word *slot=read_word(object)==external_class("_OBJC_CLASS_$_NSTextStorage") ? &text_storage(object,selector)->delegate : &text_layout(object,selector)->delegate;return load_weak(slot);
}
static void text_storage_notify(struct TextStorage *storage,const char *selector,unsigned mask,struct GuestRange range,int64_t delta) {
    Word delegate=load_weak_retained(&storage->delegate);if(!delegate)return;
    if(!metal_object_lifetime(delegate))dictionary_reference(delegate,"retain");
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)delegate};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){Method method=find_implementation(delegate,selector);if(method)((void (*)(Word,const char *,Word,Word,struct GuestRange,int64_t))method)(delegate,selector,(Word)storage,mask,range,delta);}
    active_guest_call_boundary=call.previous;metal_object_release(delegate);if(failed)propagate_guest_failure();
}
static void text_storage_process_leave(void *pointer) { struct TextStorage *storage=pointer;storage->processing=storage->delivering_mask=0;storage->delivering_range=(struct GuestRange){INT64_MAX,0};storage->delivering_delta=0;metal_object_release((Word)storage); }
static void text_storage_process(Word object,const char *selector) {
    struct TextStorage *storage=text_storage(object,selector);if(storage->editing || storage->processing || !storage->mask)return;
    metal_object_retain(object);storage->processing=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=text_storage_process_leave,.unwind_state=storage};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)for(unsigned pass=0;storage->mask && !storage->editing;++pass){if(pass>=128)stop("Text storage editing did not converge",selector);
        unsigned mask=storage->mask;struct GuestRange range=storage->edited;int64_t delta=storage->delta;storage->mask=0;storage->delta=0;storage->edited=(struct GuestRange){INT64_MAX,0};
        storage->delivering_mask=mask;storage->delivering_range=range;storage->delivering_delta=delta;
        text_storage_notify(storage,"textStorage:willProcessEditing:range:changeInLength:",mask,range,delta);
        platform_notification("NSTextStorageWillProcessEditingNotification",object,0);
        textkit_sync_storage(object);
        text_storage_notify(storage,"textStorage:didProcessEditing:range:changeInLength:",mask,range,delta);
        platform_notification("NSTextStorageDidProcessEditingNotification",object,0);
    }
    active_guest_call_boundary=call.previous;text_storage_process_leave(storage);if(failed)propagate_guest_failure();
}
static void textkit_edited(Word object,unsigned mask,struct GuestRange range,int64_t delta) {
    if(read_word(object)!=external_class("_OBJC_CLASS_$_NSTextStorage"))return;
    if(!mask)return;
    struct TextStorage *storage=(void *)object;
    if(storage->mask){size_t start=storage->edited.location,end=start+storage->edited.length;
        size_t replaced=(size_t)((int64_t)range.length-delta),old_end=range.location+replaced;
        if(end>=old_end)end=(size_t)((int64_t)end+delta);else if(end>range.location)end=range.location+range.length;
        if(start>range.location)start=range.location;if(end<range.location+range.length)end=range.location+range.length;storage->edited=(struct GuestRange){start,end-start};
    }else storage->edited=range;
    if((delta>0 && storage->delta>INT64_MAX-delta) || (delta<0 && storage->delta<INT64_MIN-delta))stop("Text edit delta overflow","NSTextStorage");
    storage->mask|=mask;storage->delta+=delta;struct Sequence *managers=(void *)storage->managers;
    for(size_t i=0;i<managers->count;++i)textkit_invalidate((void *)managers->items[i]);
    if(!storage->editing && !storage->processing)text_storage_process(object,"processEditing");
}
static void text_storage_editing(Word object,const char *selector) {
    struct TextStorage *storage=text_storage(object,selector);
    if(!strcmp(selector,"beginEditing")){if(storage->editing==UINT_MAX)stop("Text editing nesting overflow",selector);++storage->editing;}
    else {if(!storage->editing)stop("Unbalanced text editing",selector);if(!--storage->editing)text_storage_process(object,selector);}
}
static void text_storage_edited(Word object,const char *selector,Word mask,struct GuestRange range,int64_t delta) {
    if(mask&~3UL || range.length>INT64_MAX || delta<-(int64_t)range.length || (delta>0 && range.length>(Word)(INT64_MAX-delta)) || (!(mask&2) && delta))stop("Invalid text edit",selector);
    /* Public ranges precede edits; aggregated notification ranges refer to current text. */
    range.length=(size_t)((int64_t)range.length+delta);
    check_range(range,attributed_length(object,selector),selector);textkit_edited(object,(unsigned)mask,range,delta);
}
static Word text_storage_mask(Word object,const char *selector) { struct TextStorage *storage=text_storage(object,selector);return storage->processing ? storage->delivering_mask : storage->mask; }
static struct GuestRange text_storage_range(Word object,const char *selector) { struct TextStorage *storage=text_storage(object,selector);return storage->processing ? storage->delivering_range : storage->edited; }
static int64_t text_storage_delta(Word object,const char *selector) { struct TextStorage *storage=text_storage(object,selector);return storage->processing ? storage->delivering_delta : storage->delta; }
static void textkit_editor_disconnect(struct TextFieldState *field) {
    if(field->container){field->container->owner=0;metal_object_release((Word)field->container);field->container=NULL;}
    Word storage=field->storage;field->storage=0;field->attributed=0;field->properties[0]=copy_string("");metal_object_release(storage);
}
static void textkit_editor_connect(Word object,Word supplied) {
    struct TextFieldState *field=text_field_state(object);if(field->container){if(supplied && supplied!=(Word)field->container)stop("Text view already has a container","UITextView");return;}
    struct TextContainer *container=supplied ? textkit_container(supplied,"UITextView") : (void *)text_container_allocate(external_class("_OBJC_CLASS_$_NSTextContainer"));
    if(container->owner && container->owner!=object)stop("Text container already attached to another view","UITextView");
    struct TextLayout *manager=container->manager ? text_layout(container->manager,"UITextView") : (void *)text_layout_allocate(external_class("_OBJC_CLASS_$_NSLayoutManager"));
    if(container->manager && ((struct Sequence *)manager->containers)->count!=1)stop("Multiple containers in a native text editor are unavailable","UITextView");
    int new_manager=!container->manager;if(new_manager)text_layout_add_container((Word)manager,"addTextContainer:",(Word)container);
    Word storage=manager->storage;int new_storage=!storage;if(new_storage){storage=text_storage_allocate(external_class("_OBJC_CLASS_$_NSTextStorage"));attributed_init(storage,"initWithString:",field->properties[0],0);text_storage_add_manager(storage,"addLayoutManager:",(Word)manager);}
    field->storage=new_storage ? storage : metal_object_retain(storage);field->container=container;if(supplied)metal_object_retain((Word)container);
    if(!supplied){container->width_tracks=1;container->size=(struct GuestSize){fmax(0,view_state(object)->bounds.width-field->insets.left-field->insets.right),INFINITY};}
    container->owner=object;if(new_manager)metal_object_release((Word)manager);
    field->attributed=storage;field->properties[0]=attributed_string(storage);++field->revision;
}
static Word textkit_editor_storage(Word object) { textkit_editor_connect(object,0);return text_field_state(object)->storage; }
static Word textkit_editor_manager(Word object) { textkit_editor_connect(object,0);return text_field_state(object)->container->manager; }
static void textkit_editor_plain(Word object,const char *selector,Word value) { Word storage=textkit_editor_storage(object);text_field_state(object)->selection=(struct GuestRange){0};attributed_init(storage,selector,value ? value : copy_string(""),0); }
static void textkit_editor_attributed(Word object,const char *selector,Word value) { Word storage=textkit_editor_storage(object);text_field_state(object)->selection=(struct GuestRange){0};if(value)attributed_set(storage,selector,value);else attributed_init(storage,selector,copy_string(""),0); }
static void textkit_editor_edit(Word object,struct GuestRange range,Word value) {
    Word storage=textkit_editor_storage(object);text_field_state(object)->selection=(struct GuestRange){range.location+string_length(value,"Text editor edit"),0};
    attributed_replace(storage,"replaceCharactersInRange:withString:",range,value);
}
static void textkit_editor_style(struct TextFieldState *field,int index,const char *selector) {
    Word object=textkit_editor_storage(field->object);size_t length=attributed_length(object,selector);Word value=field->properties[index],key=0;
    if(index==2)key=copy_string("NSColor");else if(index==3)key=copy_string("NSFont");
    else {
        key=copy_string("NSParagraphStyle");
        for(size_t at=0;at<length;){struct GuestRange range;Word attrs=attributed_attributes(object,selector,at,&range),old=map_get((void *)attrs,selector,key);
            Word paragraph=old ? paragraph_copy(old,"mutableCopy") : host_allocate(external_class("_OBJC_CLASS_$_NSMutableParagraphStyle"));paragraph_set_integer(paragraph,"setAlignment:",(long)value);
            struct GuestMap *replacement=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));map_set(replacement,selector,paragraph,key);
            attributed_run_add(attributed_state(object),(Word)replacement,range,0,selector);map_destroy(replacement);metal_object_release(attrs);at=range.location+range.length;
        }
        if(length){textkit_edited(object,1,(struct GuestRange){0,length},0);return;}value=0;
    }
    if(value && length)attributed_add_attribute(object,"addAttribute:value:range:",key,value,(struct GuestRange){0,length});
    else if(length)attributed_remove_attribute(object,"removeAttribute:range:",key,(struct GuestRange){0,length});
    else {struct Sequence *managers=(void *)text_storage(object,selector)->managers;for(size_t i=0;i<managers->count;++i)textkit_invalidate((void *)managers->items[i]);}
}
struct TextKitSync { struct Sequence *managers,*containers; };
static void textkit_sync_release(void *pointer) { struct TextKitSync *held=pointer;sequence_destroy(held->containers);sequence_destroy(held->managers);free(held); }
static void textkit_sync_storage(Word object) {
    struct TextKitSync *held=calloc(1,sizeof(*held));if(!held)stop("Allocation failed","Text storage update");held->managers=(void *)sequence_copy((void *)text_storage(object,"Text storage update")->managers,"copy");
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=textkit_sync_release,.unwind_state=held};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)for(size_t i=0;i<held->managers->count;++i){struct TextLayout *manager=(void *)held->managers->items[i];held->containers=(void *)sequence_copy((void *)manager->containers,"copy");
        for(size_t j=0;j<held->containers->count;++j){struct TextContainer *container=(void *)held->containers->items[j];if(!container->owner)continue;
            struct TextFieldState *field=text_field_state(container->owner);field->properties[0]=attributed_string(object);field->attributed=object;++field->revision;
            size_t length=attributed_length(object,"Text storage update");if(field->selection.location>length)field->selection=(struct GuestRange){length,0};else if(field->selection.length>length-field->selection.location)field->selection.length=length-field->selection.location;
            struct LabelState *label=label_state(field->object);label_content_changed(label);view_invalidate_intrinsic(field->object,"Text storage update");ui_input_sync(field->object);
        }sequence_destroy(held->containers);held->containers=NULL;
    }
    active_guest_call_boundary=call.previous;textkit_sync_release(held);if(failed)propagate_guest_failure();
}
static void textkit_container_changed(struct TextContainer *container,const char *selector) {
    if(container->manager)textkit_invalidate((void *)container->manager);
    if(container->owner){struct TextFieldState *field=text_field_state(container->owner);++field->revision;label_content_changed(label_state(container->owner));view_invalidate_intrinsic(container->owner,selector);ui_input_sync(container->owner);}
}
static Word text_container_init_size(struct TextContainer *container,const char *selector,struct GuestSize size) {
    if(isnan(size.width) || isnan(size.height) || size.width<0 || size.height<0)stop("Invalid text container size",selector);container->size=size;textkit_container_changed(container,selector);return (Word)container;
}
static struct GuestSize text_container_size(struct TextContainer *container) {
    struct GuestSize size=container->size;if(container->owner){struct TextFieldState *field=text_field_state(container->owner);struct GuestRect bounds=view_state(container->owner)->bounds;
        if(container->width_tracks)size.width=fmax(0,bounds.width-field->insets.left-field->insets.right);if(container->height_tracks)size.height=fmax(0,bounds.height-field->insets.top-field->insets.bottom);}
    return size;
}
static void textkit_editor_geometry(struct TextFieldState *field,const char *selector) {
    if(!field->container)textkit_editor_connect(field->object,0);
    struct TextContainer *container=field->container;struct GuestSize size=text_container_size(container);
    if(memcmp(&size,&container->size,sizeof(size))){container->size=size;if(container->manager)textkit_invalidate((void *)container->manager);}
}
static Word text_container_property(struct TextContainer *container,const char *selector) {
    if(!strcmp(selector,"layoutManager"))return container->manager;if(!strcmp(selector,"maximumNumberOfLines"))return container->maximum_lines;if(!strcmp(selector,"lineBreakMode"))return container->line_break;
    return !strcmp(selector,"widthTracksTextView") ? container->width_tracks : container->height_tracks;
}
static void text_container_set_property(struct TextContainer *container,const char *selector,Word value) {
    if(!strcmp(selector,"setMaximumNumberOfLines:")){if(value>INT32_MAX || ((container->line_break==3 || container->line_break==5) && value!=1))stop("Unsupported text line count",selector);container->maximum_lines=value;}
    else if(!strcmp(selector,"setLineBreakMode:")){if(value>5 || value==1 || value==2 || ((value==3 || value==5) && container->maximum_lines!=1))stop("Unsupported text line break mode",selector);container->line_break=value;}
    else if(!strcmp(selector,"setWidthTracksTextView:"))container->width_tracks=value!=0;else container->height_tracks=value!=0;
    textkit_container_changed(container,selector);
}
static void text_container_exclusions(struct TextContainer *container,const char *selector,Word paths) { if(array_view(paths,selector).count)stop("Text exclusion paths are not implemented",selector); }
static Word text_container_no_exclusions(void) { return metal_object_autorelease(sequence_empty(external_class("_OBJC_CLASS_$_NSArray"))); }
struct TextKitBuild { struct LabelState label;JNIEnv *env;Word manager,container,storage,previous_traits; };
static void textkit_build_release(void *pointer) {
    struct TextKitBuild *build=pointer;current_color_traits=build->previous_traits;
    if(build->label.rich_text)(*build->env)->DeleteGlobalRef(build->env,build->label.rich_text);(*build->env)->PopLocalFrame(build->env,NULL);
    metal_object_release(build->storage);metal_object_release(build->container);metal_object_release(build->manager);free(build);
}
static struct TextLayoutCache *textkit_build_container(struct TextLayout *manager,struct TextContainer *container,size_t start) {
    const char *selector="TextKit layout";struct GuestSize size=text_container_size(container);double scale=screen_scale();
    Word traits=container->owner ? view_traits(container->owner,selector) : traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),selector);
    struct TextLayoutCache *cache=text_layout_caches;while(cache && cache->container!=(Word)container)cache=cache->next;
    if(cache && cache->traits==traits && cache->revision==manager->revision && cache->scale==scale && cache->width==size.width && cache->height==size.height && cache->padding==container->padding && cache->start==start)return cache;
    textkit_cache_remove((Word)container);Word storage=manager->storage;
    JNIEnv *env=attached_environment(selector);if((*env)->PushLocalFrame(env,16)<0){(*env)->ExceptionClear(env);stop("Allocation failed",selector);}
    struct TextKitBuild *build=calloc(1,sizeof(*build));if(!build){(*env)->PopLocalFrame(env,NULL);stop("Allocation failed",selector);}
    *build=(struct TextKitBuild){.env=env,.manager=metal_object_retain((Word)manager),.container=metal_object_retain((Word)container),.storage=metal_object_retain(storage),.previous_traits=current_color_traits,
        .label={.text=storage ? attributed_string(storage) : copy_string(""),.attributed=storage,.font=ui_font_system(external_class("_OBJC_CLASS_$_UIFont"),"systemFontOfSize:",12),.alignment=4}};
    if(container->owner){struct TextFieldState *field=text_field_state(container->owner);build->label.font=field->properties[3];build->label.color=field->properties[2];build->label.alignment=field->properties[11];build->label.link_attributes=field->link_attributes;}
    unsigned revision=manager->revision;current_color_traits=traits;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=textkit_build_release,.unwind_state=build};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
        if(start>INT32_MAX || string_length(build->label.text,selector)>INT32_MAX)stop("Text layout exceeds Android offset range",selector);
        jclass type=host_class_local(env);jobject rich=label_rich_text(env,type,&build->label);
        if(manager->revision!=revision || manager->storage!=storage || container->manager!=(Word)manager)stop("Text layout mutated during span construction",selector);
        jmethodID create=(*env)->GetMethodID(env,type,"createGuestTextLayout","(Ljava/lang/CharSequence;IFFFFII)Ljava/lang/Object;");
        jmethodID metrics=(*env)->GetMethodID(env,type,"guestTextLayoutMetrics","(Ljava/lang/Object;)[D");
        if(!create || !metrics || (*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);stop("Text layout bridge unavailable",selector);}
        struct UIKitFont *font=(void *)build->label.font;
        jobject layout=host_call_object(env,create,rich,(jint)start,(jfloat)((font ? font->size : 12)*scale),(jfloat)(size.width*scale),(jfloat)(size.height*scale),(jfloat)(container->padding*scale),(jint)container->maximum_lines,(jint)container->line_break);
        if(!layout || (*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);stop("Android text layout failed",selector);}
        jdoubleArray values=host_call_object(env,metrics,layout);jdouble data[6]={0};
        if(!values || (*env)->ExceptionCheck(env) || (*env)->GetArrayLength(env,values)!=6){(*env)->ExceptionClear(env);stop("Invalid text layout metrics",selector);}
        (*env)->GetDoubleArrayRegion(env,values,0,6,data);
        for(unsigned i=0;i<6;++i)if(!isfinite(data[i]))stop("Nonfinite text layout metrics",selector);
        if(data[0]<(double)start || data[0]>(double)string_length(build->label.text,selector))stop("Invalid text layout range",selector);
        cache=calloc(1,sizeof(*cache));if(!cache)stop("Allocation failed",selector);
        cache->layout=(*env)->NewGlobalRef(env,layout);if(!cache->layout){free(cache);cache=NULL;(*env)->ExceptionClear(env);stop("Allocation failed",selector);}
        cache->container=(Word)container;cache->traits=traits;cache->revision=manager->revision;cache->scale=scale;cache->width=size.width;cache->height=size.height;cache->padding=container->padding;cache->start=start;cache->end=(size_t)data[0];
        cache->used=(struct GuestRect){data[2]/scale,data[3]/scale,data[4]/scale,data[5]/scale};cache->next=text_layout_caches;text_layout_caches=cache;
    }
    active_guest_call_boundary=call.previous;textkit_build_release(build);if(failed)propagate_guest_failure();return cache;
}
static struct TextLayoutCache *textkit_ensure(struct TextLayout *manager,struct TextContainer *wanted) {
    if(wanted->manager!=(Word)manager)stop("Text container is not owned by this manager","TextKit layout");
    struct Sequence *containers=(void *)manager->containers;size_t start=0;struct TextLayoutCache *cache=NULL;
    for(size_t i=0;i<containers->count;++i){struct TextContainer *container=(void *)containers->items[i];cache=textkit_build_container(manager,container,start);start=cache->end;if(container==wanted)return cache;}
    stop("Text container missing from layout manager","TextKit layout");return NULL;
}
static void text_layout_ensure_container(Word object,const char *selector,Word value) { textkit_ensure(text_layout(object,selector),textkit_container(value,selector)); }
static void text_layout_ensure_range(Word object,const char *selector,struct GuestRange range) {
    struct TextLayout *manager=text_layout(object,selector);check_range(range,manager->storage ? attributed_length(manager->storage,selector) : 0,selector);
    struct Sequence *containers=(void *)manager->containers;for(size_t i=0;i<containers->count;++i)textkit_ensure(manager,(void *)containers->items[i]);
}
static struct GuestRect text_layout_used(Word object,const char *selector,Word value) { return textkit_ensure(text_layout(object,selector),textkit_container(value,selector))->used; }
static Word text_layout_hit(Word object,const char *selector,struct GuestPoint point,Word value,double *fraction) {
    if(!isfinite(point.x) || !isfinite(point.y))stop("Invalid text hit point",selector);
    struct TextLayoutCache *cache=textkit_ensure(text_layout(object,selector),textkit_container(value,selector));
    JNIEnv *env=attached_environment(selector);jclass type=host_class_local(env);jmethodID hit=(*env)->GetMethodID(env,type,"guestTextLayoutHit","(Ljava/lang/Object;FF)[D");
    if(!hit){(*env)->ExceptionClear(env);(*env)->DeleteLocalRef(env,type);stop("Text hit bridge unavailable",selector);}
    jdoubleArray result=host_call_object(env,hit,cache->layout,(jfloat)(point.x*cache->scale),(jfloat)(point.y*cache->scale));jdouble values[2]={0};
    int valid=!(*env)->ExceptionCheck(env) && result && (*env)->GetArrayLength(env,result)==2;if(valid)(*env)->GetDoubleArrayRegion(env,result,0,2,values);
    if(result)(*env)->DeleteLocalRef(env,result);(*env)->DeleteLocalRef(env,type);if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);valid=0;}
    if(!valid || !isfinite(values[0]) || values[0]<(double)cache->start || values[0]>(double)cache->end || !isfinite(values[1]))stop("Invalid text hit result",selector);
    if(fraction)*fraction=values[1];return (Word)values[0];
}
static void text_layout_invalidate_range(Word object,const char *selector,struct GuestRange range,struct GuestRange *actual) {
    struct TextLayout *manager=text_layout(object,selector);check_range(range,manager->storage ? attributed_length(manager->storage,selector) : 0,selector);textkit_invalidate(manager);if(actual)*actual=range;
}
static void text_layout_invalidate_display(Word object,const char *selector,struct GuestRange range) { text_layout_invalidate_range(object,selector,range,NULL); }
static void text_layout_geometry_changed(Word object,const char *selector,Word container) {
    struct TextLayout *manager=text_layout(object,selector);if(textkit_container(container,selector)->manager!=object)stop("Text container manager mismatch",selector);textkit_invalidate(manager);
}
static Method textkit_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(class_receiver)return NULL;
    if(!strcmp(receiver,"_OBJC_CLASS_$_NSTextStorage")){
        if(!strcmp(selector,"addLayoutManager:"))return (Method)text_storage_add_manager;if(!strcmp(selector,"removeLayoutManager:"))return (Method)text_storage_remove_manager;
        if(!strcmp(selector,"layoutManagers"))return (Method)text_storage_managers;
        if(!strcmp(selector,"beginEditing") || !strcmp(selector,"endEditing"))return (Method)text_storage_editing;
        if(!strcmp(selector,"processEditing"))return (Method)text_storage_process;
        if(!strcmp(selector,"edited:range:changeInLength:"))return (Method)text_storage_edited;
        if(!strcmp(selector,"editedMask"))return (Method)text_storage_mask;if(!strcmp(selector,"editedRange"))return (Method)text_storage_range;if(!strcmp(selector,"changeInLength"))return (Method)text_storage_delta;
    }
    if(!strcmp(receiver,"_OBJC_CLASS_$_NSLayoutManager")){
        if(!strcmp(selector,"textStorage"))return (Method)text_layout_storage;if(!strcmp(selector,"textContainers"))return (Method)text_layout_containers;
        if(!strcmp(selector,"addTextContainer:"))return (Method)text_layout_add_container;if(!strcmp(selector,"insertTextContainer:atIndex:"))return (Method)text_layout_insert_container;if(!strcmp(selector,"removeTextContainerAtIndex:"))return (Method)text_layout_remove_container;
        if(!strcmp(selector,"ensureLayoutForTextContainer:"))return (Method)text_layout_ensure_container;if(!strcmp(selector,"ensureLayoutForCharacterRange:"))return (Method)text_layout_ensure_range;
        if(!strcmp(selector,"usedRectForTextContainer:"))return (Method)text_layout_used;
        if(!strcmp(selector,"characterIndexForPoint:inTextContainer:fractionOfDistanceBetweenInsertionPoints:"))return (Method)text_layout_hit;
        if(!strcmp(selector,"invalidateLayoutForCharacterRange:actualCharacterRange:"))return (Method)text_layout_invalidate_range;
        if(!strcmp(selector,"invalidateDisplayForCharacterRange:"))return (Method)text_layout_invalidate_display;
        if(!strcmp(selector,"textContainerChangedGeometry:"))return (Method)text_layout_geometry_changed;
    }
    if(!strcmp(receiver,"_OBJC_CLASS_$_NSLayoutManager") || !strcmp(receiver,"_OBJC_CLASS_$_NSTextStorage")){
        if(!strcmp(selector,"delegate"))return (Method)textkit_delegate;if(!strcmp(selector,"setDelegate:"))return (Method)textkit_delegate_set;
    }
    if(!strcmp(receiver,"_OBJC_CLASS_$_NSTextContainer")){
        if(!strcmp(selector,"initWithSize:") || !strcmp(selector,"setSize:"))return (Method)text_container_init_size;if(!strcmp(selector,"size"))return (Method)text_container_size;
        if(!strcmp(selector,"layoutManager") || !strcmp(selector,"maximumNumberOfLines") || !strcmp(selector,"lineBreakMode") || !strcmp(selector,"widthTracksTextView") || !strcmp(selector,"heightTracksTextView"))return (Method)text_container_property;
        if(!strcmp(selector,"setMaximumNumberOfLines:") || !strcmp(selector,"setLineBreakMode:") || !strcmp(selector,"setWidthTracksTextView:") || !strcmp(selector,"setHeightTracksTextView:"))return (Method)text_container_set_property;
        if(!strcmp(selector,"exclusionPaths"))return (Method)text_container_no_exclusions;if(!strcmp(selector,"setExclusionPaths:"))return (Method)text_container_exclusions;
    }return NULL;
}
