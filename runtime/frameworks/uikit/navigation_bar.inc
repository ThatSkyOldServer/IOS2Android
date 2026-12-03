struct NavigationBarState {
    Word object,top_item,back_button,title_label,prompt_label,left_view,right_view,title_view,template_source,template_image;
    unsigned updating,attaching;
};
static struct NavigationBarState *navigation_bar_state(Word object) {
    struct ViewState *view=view_state(object);
    if(!view->navigation_bar_state){struct NavigationBarState *state=calloc(1,sizeof(*state));if(!state)stop("Allocation failed","UINavigationBar");state->object=object;view->navigation_bar_state=state;}
    return view->navigation_bar_state;
}
static Word navigation_bar_property(Word object,const char *selector) {
    if(!object)return 0;Method method=find_implementation(object,selector);
    return method ? method(object,selector,0,0,0,0) : 0;
}
static void navigation_bar_label(Word object,const char *selector,Word value) {
    Method method=find_implementation(object,selector);if(!method)stop("Missing navigation label property",selector);method(object,selector,value,0,0,0);
}
static Word navigation_bar_item(Word controller) { return navigation_bar_property(controller,"navigationItem"); }
static void navigation_bar_detach(Word object,Word view) { if(view && view_state(view)->parent==object)view_remove(view); }
static void navigation_bar_item_view(Word object,Word *slot,Word item,struct GuestRect frame,Word tint) {
    Word view=item ? bar_item_view(item) : 0;
    if(*slot!=view)navigation_bar_detach(object,*slot);*slot=view;if(!view)return;
    struct BarItemState *bar=bar_item_state(item);
    if(!bar->custom){control_set_content(view,"setTitle:forState:",bar->title,0);control_set_content(view,"setImage:forState:",bar->image,0);control_set_content(view,"setTitleColor:forState:",tint,0);control_set_property(view,"setEnabled:",bar->enabled);bar_item_title_style(item,view,tint);}
    if(view_state(view)->parent!=object)view_add(object,"Navigation item view",view);view_set_frame(view,"Navigation item layout",frame);
}
static void ui_navigation_bar_sync(Word object) {
    if(!bar_background_class(read_word(object)))return;
    struct ViewState *view=view_state(object);Word owner=view->controller;
    if(!owner || !class_inherits(read_word(owner),external_class("_OBJC_CLASS_$_UINavigationController")))return;
    struct NavigationBarState *state=navigation_bar_state(object);if(state->updating)return;state->updating=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    struct Sequence *stack=(void *)view_state(owner)->children;Word top=stack->count ? stack->items[stack->count-1] : 0;
    Word item=navigation_bar_item(top);state->top_item=item;
    Word tint=view_tint(object);if(!tint)tint=ui_interface_color(3);
    Word title=navigation_bar_property(item,"title"),prompt=navigation_bar_property(item,"prompt");
    view->prompt=prompt;double height=view->bounds.height,width=view->bounds.width,row=prompt && *string_bytes(prompt,"Navigation prompt") ? height/2 : height;
    Word left=navigation_bar_property(item,"leftBarButtonItem"),right=navigation_bar_property(item,"rightBarButtonItem");
    navigation_bar_item_view(object,&state->left_view,left,(struct GuestRect){8,0,44,row},tint);
    navigation_bar_item_view(object,&state->right_view,right,(struct GuestRect){fmax(0,width-52),0,44,row},tint);
    if(!left && stack->count>1){
        if(!state->back_button){state->back_button=control_factory(external_class("_OBJC_CLASS_$_UIButton"),"Navigation back button",1);control_add_target(state->back_button,"addTarget:action:forControlEvents:",navigation_driver_object(owner),"navigationBackPressed:",64);}
        Word image=bar_indicator_value(object,0),mask=bar_indicator_value(object,1);
        if(navigation_state(owner)->active && mask)image=mask;
        if(image!=state->template_source){store_strong(&state->template_source,image);store_strong(&state->template_image,image ? ui_image_rendering(image,"Navigation back glyph",2) : 0);}
        control_set_content(state->back_button,"setImage:forState:",state->template_image,0);
        static Word fallback;if(!fallback)fallback=copy_string("‹");control_set_content(state->back_button,"setTitle:forState:",image ? 0 : fallback,0);
        control_set_content(state->back_button,"setTitleColor:forState:",tint,0);
        if(view_state(state->back_button)->parent!=object)view_add(object,"Navigation back button",state->back_button);
        view_set_frame(state->back_button,"Navigation back layout",(struct GuestRect){4,0,44,row});
    }else navigation_bar_detach(object,state->back_button);
    Word custom=navigation_bar_property(item,"titleView");
    if(state->title_view!=custom)navigation_bar_detach(object,state->title_view);state->title_view=custom;
    if(custom){navigation_bar_detach(object,state->title_label);if(view_state(custom)->parent!=object)view_add(object,"Navigation title",custom);view_set_frame(custom,"Navigation title layout",(struct GuestRect){56,0,fmax(0,width-112),row});}
    else{
        if(!state->title_label)state->title_label=host_allocate(external_class("_OBJC_CLASS_$_UILabel"));
        Word attributes=bar_title_attributes(object,"Navigation title attributes"),color=label_attribute((void *)attributes,"NSColor"),font=label_attribute((void *)attributes,"NSFont");
        static Word default_font;if(!default_font){Word cls=external_class("_OBJC_CLASS_$_UIFont");Method factory=find_implementation(cls,"boldSystemFontOfSize:");if(!factory)stop("Missing navigation title font","UINavigationBar");default_font=((Word (*)(Word,const char *,double))factory)(cls,"boldSystemFontOfSize:",17);}
        navigation_bar_label(state->title_label,"setText:",title);navigation_bar_label(state->title_label,"setTextAlignment:",1);
        navigation_bar_label(state->title_label,"setTextColor:",color ? color : view->bar_style ? ui_color_white(external_class("_OBJC_CLASS_$_UIColor"),"Navigation title",1,1) : ui_interface_color(2));label_font(state->title_label,"setFont:",font ? font : default_font);
        if(view_state(state->title_label)->parent!=object)view_add(object,"Navigation title",state->title_label);
        view_set_frame(state->title_label,"Navigation title layout",(struct GuestRect){56,0,fmax(0,width-112),row});
    }
    if(prompt && *string_bytes(prompt,"Navigation prompt")){
        if(!state->prompt_label)state->prompt_label=host_allocate(external_class("_OBJC_CLASS_$_UILabel"));
        navigation_bar_label(state->prompt_label,"setText:",prompt);navigation_bar_label(state->prompt_label,"setTextAlignment:",1);
        if(view_state(state->prompt_label)->parent!=object)view_add(object,"Navigation prompt",state->prompt_label);
        view_set_frame(state->prompt_label,"Navigation prompt layout",(struct GuestRect){8,row,fmax(0,width-16),row});
    }else navigation_bar_detach(object,state->prompt_label);
    }
    active_guest_call_boundary=call.previous;state->updating=0;if(failed)propagate_guest_failure();
}
static void ui_navigation_bar_attach(Word object) {
    struct ViewState *container=view_state(object);if(!container->view || !class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UINavigationController")))return;
    Word bar=controller_navigation_bar(object);struct ViewState *view=view_state(bar);struct GuestRect bounds=view_state(container->view)->bounds;
    struct NavigationBarState *state=navigation_bar_state(bar);if(state->attaching)return;state->attaching=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    Word prompt=navigation_bar_property(navigation_bar_item(navigation_top(object)),"prompt");
    double height=device_idiom()==0 && bounds.width>bounds.height ? 32 : 44;if(prompt && *string_bytes(prompt,"Navigation prompt"))height*=2;
    if(!navigation_state(object)->active){Word top=navigation_top(object);if(top){Word content=controller_loaded_view(top);if(content){struct GuestRect frame=bounds;struct ViewState *controller=view_state(top);if(!view->hidden && !(controller->edges&1)){frame.y+=height;frame.height=fmax(0,frame.height-height);}view_set_frame(content,"Navigation content geometry",frame);}}}
    if(view_state(bar)->parent!=container->view)view_add(container->view,"Navigation bar",bar);
    view_set_frame(bar,"Navigation bar layout",(struct GuestRect){bounds.x,bounds.y,bounds.width,view->hidden ? 0 : height});view_reorder(container->view,"bringSubviewToFront:",bar);
    }
    active_guest_call_boundary=call.previous;state->attaching=0;if(failed)propagate_guest_failure();
}
static void ui_navigation_item_changed(Word object) {
    for(struct ViewState *view=view_states;view;view=view->next){
        if(!view->navigation_bar_state)continue;struct NavigationBarState *state=view->navigation_bar_state;
        if(state->top_item==object || (view->controller && navigation_top(view->controller)==object))ui_navigation_bar_attach(view->controller);
    }
}
