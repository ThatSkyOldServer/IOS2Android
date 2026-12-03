static int bar_background_class(Word cls) { return class_inherits(cls,external_class("_OBJC_CLASS_$_UINavigationBar")); }
static struct BarBackgroundState *bar_background_state(Word object) {
    struct ViewState *view=view_state(object);
    if(!view->bar_background){view->bar_background=calloc(1,sizeof(struct BarBackgroundState));if(!view->bar_background)stop("Allocation failed","Bar background");}
    return view->bar_background;
}
static struct AppearanceImage *appearance_image_find(struct AppearanceImage *head,Word metrics) {
    for(struct AppearanceImage *entry=head;entry;entry=entry->next)if(entry->metrics==metrics)return entry;return NULL;
}
static void bar_image_validate(Word image,Word metrics,const char *selector) {
    if(image && !class_inherits(read_word(image),external_class("_OBJC_CLASS_$_UIImage")))stop("Invalid bar image",selector);
    if(metrics!=0 && metrics!=1 && metrics!=101 && metrics!=102)stop("Invalid bar metrics",selector);
}
static void appearance_image_set(struct AppearanceImage **head,Word image,Word metrics,const char *selector) {
    bar_image_validate(image,metrics,selector);metal_object_retain(image);
    pthread_mutex_lock(&appearance_mutex);struct AppearanceImage *entry=appearance_image_find(*head,metrics);
    if(!entry){entry=calloc(1,sizeof(*entry));if(!entry){pthread_mutex_unlock(&appearance_mutex);metal_object_release(image);stop("Allocation failed",selector);}entry->metrics=metrics;entry->next=*head;*head=entry;}
    Word previous=entry->image;entry->image=image;pthread_mutex_unlock(&appearance_mutex);metal_object_release(previous);
}
static Word bar_background_value(Word object,Word metrics,unsigned *specified) {
    struct BarBackgroundState *state=bar_background_state(object);Word result=0;*specified=0;
    pthread_mutex_lock(&appearance_mutex);struct AppearanceImage *entry=appearance_image_find(state->images,metrics);
    Word cls=read_word(object);
    for(unsigned depth=0;!entry && cls && depth<128;++depth){
        struct AppearanceProxy *proxy=appearance_proxies;while(proxy && proxy->target!=cls)proxy=proxy->next;
        if(proxy)entry=appearance_image_find(proxy->images,metrics);
        cls=(in_image(cls) || dynamic_class(cls)) ? read_word(cls+8) : host_superclass(cls);
    }
    if(entry){result=entry->image;*specified=1;}pthread_mutex_unlock(&appearance_mutex);return result;
}
static Word bar_shadow_value(Word object) {
    struct BarBackgroundState *state=bar_background_state(object);Word result=0;
    pthread_mutex_lock(&appearance_mutex);
    if(state->has_shadow)result=state->shadow;
    else for(Word cls=read_word(object),depth=0;cls && depth<128;++depth,cls=(in_image(cls) || dynamic_class(cls)) ? read_word(cls+8) : host_superclass(cls)){
        struct AppearanceProxy *proxy=appearance_proxies;while(proxy && proxy->target!=cls)proxy=proxy->next;
        if(proxy && proxy->has_shadow){result=proxy->shadow;break;}
    }
    pthread_mutex_unlock(&appearance_mutex);return result;
}
static void bar_background_redraw(Word cls) {
    for(struct ViewState *view=view_states;view;view=view->next)if(bar_background_class(read_word(view->object)) && class_inherits(read_word(view->object),cls)){
        if(view->bar_background)((struct BarBackgroundState *)view->bar_background)->valid=0;view_sync_subtree(view->object);
    }
}
static void appearance_set_bar_background(struct AppearanceProxy *proxy,const char *selector,Word image,Word metrics) {
    if(!bar_background_class(proxy->target))stop("Unsupported bar appearance",selector);
    appearance_image_set(&proxy->images,image,metrics,selector);bar_background_redraw(proxy->target);
}
static void appearance_set_bar_shadow(struct AppearanceProxy *proxy,const char *selector,Word image) {
    if(!bar_background_class(proxy->target))stop("Unsupported bar appearance",selector);bar_image_validate(image,0,selector);metal_object_retain(image);
    pthread_mutex_lock(&appearance_mutex);Word previous=proxy->shadow;proxy->shadow=image;proxy->has_shadow=1;pthread_mutex_unlock(&appearance_mutex);metal_object_release(previous);bar_background_redraw(proxy->target);
}
static void bar_set_background(Word object,const char *selector,Word image,Word metrics) {
    struct BarBackgroundState *state=bar_background_state(object);appearance_image_set(&state->images,image,metrics,selector);state->valid=0;view_sync_subtree(object);
}
static Word bar_get_background(Word object,const char *selector,Word metrics) { bar_image_validate(0,metrics,selector);unsigned specified;return bar_background_value(object,metrics,&specified); }
static void bar_set_shadow(Word object,const char *selector,Word image) {
    bar_image_validate(image,0,selector);struct BarBackgroundState *state=bar_background_state(object);metal_object_retain(image);
    pthread_mutex_lock(&appearance_mutex);Word previous=state->shadow;state->shadow=image;state->has_shadow=1;pthread_mutex_unlock(&appearance_mutex);metal_object_release(previous);state->valid=0;view_sync_subtree(object);
}
static Word bar_get_shadow(Word object) { return bar_shadow_value(object); }
static Word bar_indicator_value(Word object,unsigned mask) {
    struct BarBackgroundState *state=bar_background_state(object);Word value=0;
    pthread_mutex_lock(&appearance_mutex);
    unsigned specified=mask ? state->has_transition_mask : state->has_indicator;
    if(specified)value=mask ? state->transition_mask : state->indicator;
    else for(Word cls=read_word(object),depth=0;cls && depth<128;++depth,cls=(in_image(cls) || dynamic_class(cls)) ? read_word(cls+8) : host_superclass(cls)){
        struct AppearanceProxy *proxy=appearance_proxies;while(proxy && proxy->target!=cls)proxy=proxy->next;
        if(proxy && (mask ? proxy->has_transition_mask : proxy->has_indicator)){value=mask ? proxy->transition_mask : proxy->indicator;break;}
    }
    pthread_mutex_unlock(&appearance_mutex);return value;
}
static void appearance_set_bar_indicator(struct AppearanceProxy *proxy,const char *selector,Word image) {
    if(!bar_background_class(proxy->target))stop("Unsupported bar appearance",selector);bar_image_validate(image,0,selector);metal_object_retain(image);
    unsigned mask=!strcmp(selector,"setBackIndicatorTransitionMaskImage:");
    pthread_mutex_lock(&appearance_mutex);Word *slot=mask ? &proxy->transition_mask : &proxy->indicator,previous=*slot;*slot=image;
    if(mask)proxy->has_transition_mask=1;else proxy->has_indicator=1;
    pthread_mutex_unlock(&appearance_mutex);metal_object_release(previous);bar_background_redraw(proxy->target);
}
static void bar_set_indicator(Word object,const char *selector,Word image) {
    bar_image_validate(image,0,selector);struct BarBackgroundState *state=bar_background_state(object);metal_object_retain(image);
    unsigned mask=!strcmp(selector,"setBackIndicatorTransitionMaskImage:");
    pthread_mutex_lock(&appearance_mutex);Word *slot=mask ? &state->transition_mask : &state->indicator,previous=*slot;*slot=image;
    if(mask)state->has_transition_mask=1;else state->has_indicator=1;
    pthread_mutex_unlock(&appearance_mutex);metal_object_release(previous);view_sync_subtree(object);
}
static Word bar_get_indicator(Word object,const char *selector) { return bar_indicator_value(object,!strcmp(selector,"backIndicatorTransitionMaskImage")); }
static void appearance_set_navigation_title(struct AppearanceProxy *proxy,const char *selector,Word attributes) {
    if(!bar_background_class(proxy->target))stop("Unsupported navigation title appearance",selector);
    appearance_text_set(&proxy->text,selector,attributes,0);bar_background_redraw(proxy->target);
}
static void bar_set_title_attributes(Word object,const char *selector,Word attributes) {
    Word copied=ui_attributes_copy(attributes,selector);struct BarBackgroundState *state=bar_background_state(object);
    Word previous=state->title_attributes;state->title_attributes=copied;state->has_title_attributes=1;map_destroy((void *)previous);view_sync_subtree(object);
}
static Word bar_title_attributes(Word object,const char *selector) {
    struct BarBackgroundState *state=bar_background_state(object);return state->has_title_attributes ? state->title_attributes : appearance_title_attributes(read_word(object),0);
}
static Word bar_title_attributes_snapshot(Word object,const char *selector) { return ui_attributes_copy(bar_title_attributes(object,selector),selector); }
static void bar_background_view(Word object,Word *slot,Word image,struct GuestRect frame,size_t index) {
    if(!image){if(*slot && view_state(*slot)->parent==object)view_remove(*slot);return;}
    if(!*slot){*slot=host_allocate(external_class("_OBJC_CLASS_$_UIImageView"));image_view_init(*slot,"Bar image",image);}
    image_view_set_image(*slot,"Bar image",image);view_set_frame(*slot,"Bar image layout",frame);
    struct Sequence *children=(void *)view_state(object)->children;if(index>children->count)index=children->count;
    if(view_state(*slot)->parent!=object || index>=children->count || children->items[index]!=*slot)view_insert_index(object,"Bar image order",*slot,index);
}
static void ui_bar_background_sync(Word object) {
    if(!bar_background_class(read_word(object)))return;
    struct ViewState *view=view_state(object);struct BarBackgroundState *state=bar_background_state(object);unsigned specified;
    Word metrics=view->bounds.height>0 && view->bounds.height<40 ? 1 : 0;
    if(view->prompt && *string_bytes(view->prompt,"Bar metrics"))metrics+=101;
    Word image=bar_background_value(object,metrics,&specified);if(!specified && metrics)image=bar_background_value(object,0,&specified);
    Word shadow=image ? bar_shadow_value(object) : 0;
    if(state->valid && state->background_value==image && state->shadow_value==shadow && state->x==view->bounds.x && state->y==view->bounds.y && state->width==view->bounds.width && state->height==view->bounds.height)return;
    state->valid=1;state->background_value=image;state->shadow_value=shadow;state->x=view->bounds.x;state->y=view->bounds.y;state->width=view->bounds.width;state->height=view->bounds.height;
    struct GuestRect frame={view->bounds.x,view->bounds.y,view->bounds.width,view->bounds.height};bar_background_view(object,&state->background_view,image,frame,0);
    double height=shadow ? ui_image_size(shadow).height : 0;frame.y+=frame.height-height;frame.height=height;
    bar_background_view(object,&state->shadow_view,shadow,frame,image ? 1 : 0);
}
