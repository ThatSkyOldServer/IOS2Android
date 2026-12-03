 
struct UIKitLegacyAlert;
struct UIKitAlert { Word isa,title,message,actions,presenter,present_completion,attributed_title,attributed_message,controller,fields; struct UIKitLegacyAlert *legacy; unsigned style,presented,submitting,external_modal,animated; struct I2AModal custom; };
struct UIKitLegacyAlert { Word isa,delegate; struct UIKitAlert *alert; intptr_t cancel,destructive,dismiss_index; unsigned sheet,dismissing; };
static struct UIKitAlert *storyboard_capability_alert(Word);
static void storyboard_capability_close(Word);
struct UIKitAlertAction { Word isa,title,handler; unsigned style,enabled; struct UIKitAlert *alert; };
static void ui_alert_present(struct UIKitAlert *,const char *);
static Word ui_alert_initialize(Word object,const char *selector) {
    struct UIKitAlert *alert=(void *)object;
    if (!alert->actions) alert->actions=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    return object;
}
static Word ui_alert_create(Word cls,const char *selector,Word title,Word message,Word style) {
    if (style>1) stop("Invalid alert style",selector);
    struct UIKitAlert *alert=(in_image(cls) || dynamic_class(cls)) ? (void *)guest_object(cls) : calloc(1,sizeof(*alert)); if (!alert) stop("Allocation failed",selector);
    alert->isa=cls; alert->title=title ? text_copy(title,"copy") : 0; alert->message=message ? text_copy(message,"copy") : 0;
    alert->style=style; alert->actions=sequence_empty(external_class("_OBJC_CLASS_$_NSArray")); return (Word)alert;
}
static Word ui_alert_action(Word cls,const char *selector,Word title,Word style,Word block) {
    if (style>2) stop("Invalid alert action style",selector);
    struct UIKitAlertAction *action=(in_image(cls) || dynamic_class(cls)) ? (void *)guest_object(cls) : calloc(1,sizeof(*action)); if (!action) stop("Allocation failed",selector);
    *action=(struct UIKitAlertAction){.isa=cls,.title=title ? text_copy(title,"copy") : 0,.handler=block ? (Word)_Block_copy((void *)block) : 0,.style=(unsigned)style,.enabled=1}; return (Word)action;
}
static void ui_alert_add(struct UIKitAlert *alert,const char *selector,struct UIKitAlertAction *action) {
    if (!action || !class_inherits(action->isa,external_class("_OBJC_CLASS_$_UIAlertAction")) || alert->presented) stop("Invalid alert action",selector);
    sequence_add((void *)alert->actions,selector,(Word)action);
    action->alert=alert;
}
static Word ui_alert_title(struct UIKitAlert *alert) { return alert->title; }
static Word ui_alert_message(struct UIKitAlert *alert) { return alert->message; }
static Word ui_alert_actions(struct UIKitAlert *alert) { return alert->actions; }
static void ui_alert_add_field(struct UIKitAlert *alert,const char *selector,Word block) {
    if (alert->style!=1 || alert->presented) stop("Invalid alert text field",selector);
    if (!alert->fields) alert->fields=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    Word field=host_allocate(external_class("_OBJC_CLASS_$_UITextField")); text_field_state(field)->alert_owner=(Word)alert;
    sequence_add((void *)alert->fields,selector,field);
    if (block) ((void (*)(Word,Word))read_word(block+16))(block,field);
}
static Word ui_alert_fields(struct UIKitAlert *alert) { return alert->fields; }
static void ui_alert_field_sync(Word object,int focus) {
    struct TextFieldState *field=text_field_state(object);struct UIKitAlert *alert=(void *)field->alert_owner;
    if(!alert || !alert->presented)return;
    struct GuestRect bounds=view_state(object)->bounds,content=text_content_rect(object,"textRectForBounds:",bounds);double scale=screen_scale();
    JNIEnv *env=attached_environment("Alert text field");static jmethodID sync;
    if(!sync){jclass cls=host_class_local(env);sync=(*env)->GetMethodID(env,cls,"syncGuestAlertField","(JJLjava/lang/String;FFZI)V");(*env)->DeleteLocalRef(env,cls);}
    jstring value=http_java_string(env,field->properties[0]);
    host_call_void(env,sync,(jlong)alert,(jlong)object,value,(jfloat)((content.x-bounds.x)*scale),(jfloat)((bounds.x+bounds.width-content.x-content.width)*scale),(jboolean)field->properties[16],(jint)focus);
    (*env)->DeleteLocalRef(env,value);
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_alertFieldEvent)(JNIEnv *env,jobject instance,jlong alert_token,jlong field_token,jint event,jint width,jint height) {
    struct UIKitAlert *alert=(void *)(Word)alert_token;Word object=(Word)field_token;
    may_unwind=1;int failed=setjmp(boundary);
    if(!failed && alert->presented){
        struct TextFieldState *field=text_field_state(object);if(field->alert_owner!=(Word)alert)stop("Invalid alert field owner","UITextField");
        if(event==0 && width>0 && height>0){
            struct ViewState *view=view_state(object);view->host_container=object;
            if(!view->parent)view_add(view_window(controller_view(alert->presenter)) ? view_window(controller_view(alert->presenter)) : (Word)&main_window,"Alert text field",object);
            double scale=screen_scale();view_set_frame(object,"Alert text field layout",(struct GuestRect){0,0,width/scale,height/scale});
            text_accessories_layout(field);view_sync_subtree(object);
        }else if(event==1)text_become(object);else if(event==2)text_resign(object);
    }
    may_unwind=0;return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_editAlertField)(JNIEnv *env,jobject instance,jlong alert_token,jint index,jstring value) {
    struct UIKitAlert *alert=(void *)(Word)alert_token;
    may_unwind=1; snprintf(stage,sizeof(stage),"Alert text input"); int failed=setjmp(boundary); Word accepted=0;
    if (!failed) {
        struct Sequence *fields=(void *)alert->fields;
        if (!alert->presented || !fields || index<0 || (size_t)index>=fields->count) stop("Invalid alert field", "UITextField");
        accepted=input_replace(fields->items[index],string_from_java(env,value,"UIAlertController input"));
    }
    may_unwind=0;
    if (failed) {
        jclass cls=(*env)->GetObjectClass(env,instance); jmethodID report=(*env)->GetMethodID(env,cls,"guestFailure","(Ljava/lang/String;)V");
        jstring error=(*env)->NewStringUTF(env,status); (*env)->CallVoidMethod(env,instance,report,error);
        (*env)->DeleteLocalRef(env,error); (*env)->DeleteLocalRef(env,cls); return NULL;
    }
    return accepted ? http_java_string(env,accepted) : NULL;
}
static Word ui_alert_style(struct UIKitAlert *alert) { return alert->style; }
static Word ui_action_title(struct UIKitAlertAction *action) { return action->title; }
static Word ui_action_style(struct UIKitAlertAction *action) { return action->style; }
static Word ui_action_enabled(struct UIKitAlertAction *action) { return action->enabled; }
static void ui_action_set_enabled(struct UIKitAlertAction *action,const char *selector,Word enabled) {
    action->enabled=enabled!=0;
    struct UIKitAlert *alert=action->alert;
    if (!alert || !alert->presented) return;
    struct Sequence *actions=(void *)alert->actions;
    for (size_t i=0;i<actions->count;++i) if (actions->items[i]==(Word)action) {
        JNIEnv *env=attached_environment(selector); jclass cls=host_class_local(env);
        jmethodID method=(*env)->GetMethodID(env,cls,"setGuestAlertActionEnabled","(JIZ)V");
        host_call_void(env,method,(jlong)alert,(jint)i,(jboolean)action->enabled); (*env)->DeleteLocalRef(env,cls);
        break;
    }
}
static void ui_alert_set_title(struct UIKitAlert *alert,const char *selector,Word value) { alert->title=value ? text_copy(value,"copy") : 0; }
static void ui_alert_set_message(struct UIKitAlert *alert,const char *selector,Word value) { alert->message=value ? text_copy(value,"copy") : 0; }
static void ui_alert_value(struct UIKitAlert *alert,const char *selector,Word value,Word key) {
    const char *name=string_bytes(key,selector);
    if (!strcmp(name,"attributedTitle")) { store_strong(&alert->attributed_title,value); alert->title=value ? attributed_string(value) : 0; }
    else if (!strcmp(name,"attributedMessage")) { store_strong(&alert->attributed_message,value); alert->message=value ? attributed_string(value) : 0; }
    else stop("Unsupported alert key",name);
}
static struct UIKitAlert *extension_modal(Word controller,const char *selector) {
    struct I2AModal description={0};
    if (!runtime_extension.describe_modal || !runtime_extension.describe_modal(controller,&description)) return NULL;
    if (!description.count || description.count>COUNT(description.actions) || !runtime_extension.complete_modal)
        stop("Invalid external modal description",selector);
    struct UIKitAlert *alert=(void *)ui_alert_create(external_class("_OBJC_CLASS_$_UIAlertController"),selector,description.title,description.message,description.style);
    for (unsigned i=0;i<description.count;++i) {
        Word action=ui_alert_action(external_class("_OBJC_CLASS_$_UIAlertAction"),selector,description.actions[i].title,description.actions[i].style,0);
        ui_alert_add(alert,selector,(void *)action);
    }
    alert->custom=description;
    return alert;
}
struct ControllerPresentation {
    Word token,controller,presenter,root,window,container,original_parent,original_owner,original_container,presenter_parent,present_completion,dismiss_completion,legacy;
    struct GuestRect presenter_frame;
    struct GuestRect original_frame;double width,height;
    unsigned style,animated,shown,closing,resizing,disappears,presenter_hidden,interactive,custom,custom_started,custom_done,cancelled,finishing;
    Word coordinator;
    struct ControllerPresentation *next;
};
static struct ControllerPresentation *controller_presentations;
static Word controller_presentation_sequence;
static struct ControllerPresentation *controller_presentation_for_token(Word token) { for(struct ControllerPresentation *p=controller_presentations;p;p=p->next)if(p->token==token)return p;return NULL; }
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_deliverControllerTouches)(JNIEnv *env,jobject instance,jlong token,jint action,jint changed,jlong millis,jintArray pointers,jfloatArray coordinates) { struct ControllerPresentation *p=controller_presentation_for_token((Word)token);return p && !p->closing ? touch_deliver_host(env,p->container,action,changed,millis,pointers,coordinates) : NULL; }
static void controller_appearance(Word object,const char *selector,unsigned animated) { Method method=find_implementation(object,selector);if(method)method(object,selector,animated,0,0,0); }
struct PresentationController { Word isa,presented,presenting,delegate; };
static struct PresentationController *presentation_controller_state(Word object) { struct ViewState *v=view_state(object);if(!v->presentation_state){v->presentation_state=calloc(1,sizeof(struct PresentationController));if(!v->presentation_state)stop("Allocation failed","Presentation controller state");}return v->presentation_state; }
static Word controller_presentation_controller(Word object) {
    struct ViewState *state=view_state(object);if(!state->presentation_controller){Word controller=host_allocate(external_class("_OBJC_CLASS_$_UIPresentationController"));struct PresentationController *p=presentation_controller_state(controller);p->presented=object;p->presenting=state->presenting;state->presentation_controller=controller;}return state->presentation_controller;
}
static Word presentation_controller_init(Word object,const char *selector,Word presented,Word presenting) { struct PresentationController *p=presentation_controller_state(object);p->presented=presented;p->presenting=presenting;return object; }
static Word presentation_controller_property(Word object,const char *selector) { struct PresentationController *p=presentation_controller_state(object);
    if(!strcmp(selector,"presentedViewController"))return p->presented;if(!strcmp(selector,"presentingViewController"))return p->presenting;if(!strcmp(selector,"delegate"))return load_weak(&p->delegate);
    if(!strcmp(selector,"presentedView"))return controller_loaded_view(p->presented);if(!strcmp(selector,"containerView")){struct ControllerPresentation *host=view_state(p->presented)->presentation_host;return host ? host->container : 0;}return view_state(p->presented)->modal_style;
}
static void presentation_controller_delegate(Word object,const char *selector,Word delegate) { store_weak(&presentation_controller_state(object)->delegate,delegate); }
static struct GuestRect presentation_controller_frame(Word object,const char *selector) { struct PresentationController *p=presentation_controller_state(object);Word view=controller_loaded_view(p->presented);return view ? view_state(view)->frame : (struct GuestRect){0}; }
static void presentation_controller_call(struct ControllerPresentation *p,const char *selector,Word result) { Word controller=controller_presentation_controller(p->controller);presentation_controller_state(controller)->presenting=p->presenter;Method method=find_implementation(controller,selector);if(method)method(controller,selector,result,0,0,0); }
static Word controller_transition_delegate(Word object) { return load_weak(&view_state(object)->transitioning_delegate); }
static void controller_set_transition_delegate(Word object,const char *selector,Word delegate) { store_weak(&view_state(object)->transitioning_delegate,delegate); }
static void controller_custom_complete(struct TransitionContext *,int);
static void controller_custom_prepare(struct ControllerPresentation *p) {
    struct TransitionContext *context=(void *)p->coordinator;Word delegate=load_weak_retained(&view_state(p->controller)->transitioning_delegate);p->custom=p->custom_started=p->custom_done=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)delegate};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && delegate){const char *selector=p->closing ? "animationControllerForDismissedController:" : "animationControllerForPresentedController:presentingController:sourceController:";Method method=find_implementation(delegate,selector);
        if(method)context->animator=metal_object_retain(method(delegate,selector,p->controller,p->presenter,p->presenter,0));
        if(!p->closing && p->style==4){method=find_implementation(delegate,"presentationControllerForPresentedViewController:presentingViewController:sourceViewController:");if(method){Word presentation=method(delegate,"presentationControllerForPresentedViewController:presentingViewController:sourceViewController:",p->controller,p->presenter,p->presenter,0);if(presentation){if(!class_inherits(read_word(presentation),external_class("_OBJC_CLASS_$_UIPresentationController")))stop("Invalid custom presentation controller","UIViewController");store_strong(&view_state(p->controller)->presentation_controller,presentation);presentation_controller_init(presentation,"Modal presentation",p->controller,p->presenter);}}}
        if(context->animator){Method duration=find_implementation(context->animator,"transitionDuration:");if(!duration)stop("Modal animator has no duration","UIViewController");context->duration=((double (*)(Word,const char *,Word))duration)(context->animator,"transitionDuration:",(Word)context);if(!isfinite(context->duration) || context->duration<0)stop("Invalid modal transition duration","UIViewController");selector=p->closing ? "interactionControllerForDismissal:" : "interactionControllerForPresentation:";method=find_implementation(delegate,selector);if(method)context->interactive_driver=metal_object_retain(method(delegate,selector,context->animator,0,0,0));context->interactive=context->initially_interactive=context->interactive_driver!=0;context->complete=controller_custom_complete;p->custom=1;}}
    active_guest_call_boundary=call.previous;metal_object_release(delegate);if(failed)propagate_guest_failure();
}
static void controller_custom_start(struct ControllerPresentation *p) {
    if(!p->custom || p->custom_started)return;p->custom_started=1;struct TransitionContext *context=(void *)p->coordinator;metal_object_retain((Word)context);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=context};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){if(context->interactive_driver){Method start=find_implementation(context->interactive_driver,"startInteractiveTransition:");if(!start)stop("Invalid modal interaction driver","UIViewController");start(context->interactive_driver,"startInteractiveTransition:",(Word)context,0,0,0);}else{Method interruptible=find_implementation(context->animator,"interruptibleAnimatorForTransition:");Word animator=interruptible ? interruptible(context->animator,"interruptibleAnimatorForTransition:",(Word)context,0,0,0) : 0;Method start=animator ? find_implementation(animator,"startAnimation") : find_implementation(context->animator,"animateTransition:");if(!start)stop("Modal animator has no implementation","UIViewController");if(animator)start(animator,"startAnimation",0,0,0,0);else start(context->animator,"animateTransition:",(Word)context,0,0,0);}}
    active_guest_call_boundary=call.previous;metal_object_release((Word)context);if(failed)propagate_guest_failure();
}
static void controller_host_dismiss(struct ControllerPresentation *p,unsigned animated) { JNIEnv *env=attached_environment("Controller dismissal");static jmethodID method;if(!method){jclass cls=host_class_local(env);method=(*env)->GetMethodID(env,cls,"dismissGuestController","(JZ)V");(*env)->DeleteLocalRef(env,cls);}host_call_void(env,method,(jlong)p->token,(jboolean)animated); }
static void controller_presentation_resize(Word object) {
    struct ControllerPresentation *p=view_state(object)->presentation_host;if(!p || p->closing || p->resizing)return;p->resizing=1;
    if(p->width>0 && p->height>0){view_set_frame(p->container,"Modal container geometry",(struct GuestRect){0,0,p->width,p->height});presentation_controller_call(p,"containerViewWillLayoutSubviews",0);struct GuestRect frame={0,0,p->width,p->height};Word presentation=controller_presentation_controller(object);Method custom_frame=find_implementation(presentation,"frameOfPresentedViewInContainerView");if(custom_frame && custom_frame!=(Method)presentation_controller_frame)frame=((struct GuestRect (*)(Word,const char *))custom_frame)(presentation,"frameOfPresentedViewInContainerView");if(!p->custom_started || p->custom_done)view_set_frame(p->root,"Presented controller geometry",frame);if(p->coordinator){struct TransitionContext *context=(void *)p->coordinator;if(p->closing)context->from_final=frame;else context->to_final=frame;}view_layout_if_needed(p->root,"Presented controller layout");ui_search_geometry(object);presentation_controller_call(p,"containerViewDidLayoutSubviews",0);}
    struct GuestSize size=view_state(object)->preferred_size;JNIEnv *env=attached_environment("Controller preferred size");static jmethodID method;if(!method){jclass cls=host_class_local(env);method=(*env)->GetMethodID(env,cls,"resizeGuestController","(JFFF)V");(*env)->DeleteLocalRef(env,cls);}host_call_void(env,method,(jlong)p->token,(jfloat)(size.width*screen_scale()),(jfloat)(size.height*screen_scale()),(jfloat)ui_search_dimming(object,p->style==1 || p->style==2 || p->style==7 ? .4 : 0));p->resizing=0;
}
static void controller_presentation_finish(struct ControllerPresentation *p,unsigned notify) {
    if(p->finishing)return;p->finishing=1;if(p->cancelled)notify=0;
    struct ViewState *controller=view_state(p->controller),*presenter=view_state(p->presenter);Word root=p->root;
    controller->presentation_host=NULL;controller->presenting=0;controller->presenting_transition=controller->dismissing_transition=0;controller->appeared=0;if(presenter->presented==p->controller)presenter->presented=0;
    view_remove(root);view_state(root)->host_container=p->original_container;controller->owner_window=p->original_owner;view_set_frame(root,"Controller presentation cleanup",p->original_frame);if(p->original_parent)view_add(p->original_parent,"Controller presentation cleanup",root);Word presenter_view=controller_loaded_view(p->presenter);if(presenter_view && view_state(presenter_view)->parent==p->container){view_remove(presenter_view);if(p->presenter_parent)view_add(p->presenter_parent,"Presenter restoration",presenter_view);view_set_frame(presenter_view,"Presenter restoration",p->presenter_frame);}view_remove(p->container);
    if(p->disappears){Word previous=controller_loaded_view(p->presenter);if(previous){view_state(previous)->hidden=p->presenter_hidden;view_sync_subtree(previous);}}
    if(notify){controller_appearance(p->controller,"viewDidDisappear:",p->animated);if(p->disappears)controller_appearance(p->presenter,"viewDidAppear:",p->animated);}
    presentation_controller_call(p,p->closing ? "dismissalTransitionDidEnd:" : "presentationTransitionDidEnd:",notify);
    if(p->coordinator){Word context=p->coordinator;p->coordinator=0;transition_finish(context,notify);}
    ui_search_modal_event(p->controller,notify ? 3 : 4);
    if(notify && p->interactive && p->legacy){struct HostObject *popover=(void *)p->legacy;Word delegate=load_weak_retained(&popover->content[1]);Method method=delegate ? find_implementation(delegate,"popoverControllerDidDismissPopover:") : NULL;if(method)method(delegate,"popoverControllerDidDismissPopover:",p->legacy,0,0,0);metal_object_release(delegate);}
    else if(notify && p->interactive && controller->popover){Word delegate=load_weak_retained(&view_state(controller->popover)->controller);Method method=delegate ? find_implementation(delegate,"popoverPresentationControllerDidDismissPopover:") : NULL;if(method)method(delegate,"popoverPresentationControllerDidDismissPopover:",controller->popover,0,0,0);metal_object_release(delegate);}
    struct ControllerPresentation **slot=&controller_presentations;while(*slot && *slot!=p)slot=&(*slot)->next;if(*slot)*slot=p->next;
    if(p->present_completion)_Block_release((void *)p->present_completion);if(p->dismiss_completion){Word block=p->dismiss_completion;p->dismiss_completion=0;if(notify)((void (*)(Word))read_word(block+16))(block);_Block_release((void *)block);}metal_object_release(p->container);metal_object_release(p->root);metal_object_release(p->presenter);metal_object_release(p->controller);free(p);
}
static void controller_presentation_abort(void *pointer) {
    struct ControllerPresentation *p=view_state((Word)pointer)->presentation_host;if(!p)return;
    struct ViewState *controller=view_state(p->controller),*presenter=view_state(p->presenter),*root=view_state(p->root);controller->presentation_host=NULL;controller->presenting=0;controller->presenting_transition=controller->dismissing_transition=0;controller->appeared=0;controller->owner_window=p->original_owner;if(presenter->presented==p->controller)presenter->presented=0;
    if(root->parent)sequence_remove((void *)view_state(root->parent)->children,"Modal rollback",p->root);root->parent=p->original_parent;if(root->parent)sequence_add((void *)view_state(root->parent)->children,"Modal rollback",p->root);root->frame=p->original_frame;root->host_container=p->original_container;
    Word previous=controller_loaded_view(p->presenter);if(previous){if(view_state(previous)->parent==p->container){sequence_remove((void *)view_state(p->container)->children,"Presenter rollback",previous);view_state(previous)->parent=p->presenter_parent;if(p->presenter_parent)sequence_add((void *)view_state(p->presenter_parent)->children,"Presenter rollback",previous);view_state(previous)->frame=p->presenter_frame;}view_state(previous)->hidden=p->presenter_hidden;view_state(previous)->needs_layout=1;}if(p->container){struct ViewState *container=view_state(p->container);if(container->parent)sequence_remove((void *)view_state(container->parent)->children,"Modal rollback",p->container);container->parent=0;container->hidden=1;}presenter->appeared=1;
    struct ControllerPresentation **slot=&controller_presentations;while(*slot && *slot!=p)slot=&(*slot)->next;if(*slot)*slot=p->next;
    transition_abandon(p->coordinator);if(p->present_completion)_Block_release((void *)p->present_completion);if(p->dismiss_completion)_Block_release((void *)p->dismiss_completion);
    controller_host_dismiss(p,0);metal_object_release(p->container);metal_object_release(p->root);metal_object_release(p->presenter);metal_object_release(p->controller);free(p);
}
static void controller_context_abort(Word owner) { controller_presentation_abort((void *)owner); }
static void controller_presentation_begin_impl(Word presenter,Word object,const char *selector,unsigned animated,Word completion) {
    struct ViewState *controller=view_state(object);Word root=controller_view(object),window=view_window(controller_loaded_view(presenter));if(!window)window=key_window;if(!root || !window)stop("Controller presentation requires an attached window",selector);
    if(controller->modal_style<0 || controller->modal_style>7)stop("Unsupported controller presentation style",selector);
    struct ControllerPresentation *p=calloc(1,sizeof(*p));if(!p)stop("Allocation failed",selector);p->token=++controller_presentation_sequence;p->controller=metal_object_retain(object);p->presenter=metal_object_retain(presenter);p->root=metal_object_retain(root);p->window=window;p->style=controller->modal_style;p->animated=animated;p->disappears=p->style==0;
    p->original_parent=view_state(root)->parent;p->original_frame=view_state(root)->frame;p->original_owner=controller->owner_window;p->original_container=view_state(root)->host_container;p->present_completion=completion ? (Word)_Block_copy((void *)completion) : 0;Word presenter_view=controller_loaded_view(presenter);if(presenter_view){p->presenter_parent=view_state(presenter_view)->parent;p->presenter_frame=view_state(presenter_view)->frame;p->presenter_hidden=view_state(presenter_view)->hidden;}
    p->next=controller_presentations;controller_presentations=p;controller->presentation_host=p;controller->owner_window=window;controller->presenting=presenter;controller->presenting_transition=1;view_state(presenter)->presented=object;
    p->container=view_init_frame(host_allocate(external_class("_OBJC_CLASS_$_UIView")),"Modal container",screen_bounds());view_state(p->container)->host_container=p->token;
    p->coordinator=transition_create(object,presenter,object,p->container,animated,0);((struct TransitionContext *)p->coordinator)->duration=animated ? .2 : 0;((struct TransitionContext *)p->coordinator)->abort=controller_context_abort;controller_custom_prepare(p);presentation_controller_call(p,"presentationTransitionWillBegin",0);
    ui_search_modal_event(object,0);ui_table_controller_appear(object);controller_appearance(object,"viewWillAppear:",animated);if(p->disappears){controller_appearance(presenter,"viewWillDisappear:",animated);Word previous=controller_loaded_view(presenter);if(previous)p->presenter_hidden=view_state(previous)->hidden;}
    if(p->closing)return;
    float anchor[4]={0};Word popover=controller->popover;if(popover){struct ViewState *source=view_state(popover);Word view=source->right_item ? bar_item_view(source->right_item) : source->view;struct GuestRect rect=source->right_item && view ? view_bounds(view) : source->frame;if(view){rect=view_convert_rect(view,"convertRect:toView:",rect,0);double scale=screen_scale();anchor[0]=rect.x*scale;anchor[1]=rect.y*scale;anchor[2]=rect.width*scale;anchor[3]=rect.height*scale;}}
    struct GuestSize size=controller->preferred_size;JNIEnv *env=attached_environment(selector);static jmethodID show;if(!show){jclass cls=host_class_local(env);show=(*env)->GetMethodID(env,cls,"showGuestController","(JIFF[FIZ)V");(*env)->DeleteLocalRef(env,cls);}jfloatArray point=(*env)->NewFloatArray(env,4);(*env)->SetFloatArrayRegion(env,point,0,4,anchor);host_call_void(env,show,(jlong)p->token,(jint)p->style,(jfloat)(size.width*screen_scale()),(jfloat)(size.height*screen_scale()),point,(jint)(popover ? view_state(popover)->tag : 0),(jboolean)(animated && !p->custom));(*env)->DeleteLocalRef(env,point);
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);controller_presentation_finish(p,0);stop("Android controller presentation failed",selector);}
    view_add(window,selector,p->container);view_state(root)->host_container=0;view_add(p->container,selector,root);
}
static void controller_presentation_begin(Word presenter,Word object,const char *selector,unsigned animated,Word completion) {
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=controller_presentation_abort,.unwind_state=(void *)object};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)controller_presentation_begin_impl(presenter,object,selector,animated,completion);active_guest_call_boundary=call.previous;if(failed){controller_presentation_abort((void *)object);propagate_guest_failure();}
}
static void controller_presentation_dismiss(Word object,const char *selector,unsigned animated,Word copied) {
    struct ControllerPresentation *p=view_state(object)->presentation_host;if(!p){if(copied)_Block_release((void *)copied);return;}if(p->closing){if(copied)_Block_release((void *)copied);return;}p->closing=1;p->animated=animated;p->dismiss_completion=copied;view_state(object)->dismissing_transition=1;
    if(p->coordinator){Word previous=p->coordinator;p->coordinator=0;transition_finish(previous,0);}p->coordinator=transition_create(object,object,p->presenter,p->container,animated,p->interactive);((struct TransitionContext *)p->coordinator)->duration=animated ? .15 : 0;((struct TransitionContext *)p->coordinator)->abort=controller_context_abort;controller_custom_prepare(p);presentation_controller_call(p,"dismissalTransitionWillBegin",0);
    ui_search_modal_event(object,2);controller_appearance(object,"viewWillDisappear:",animated);if(p->disappears)controller_appearance(p->presenter,"viewWillAppear:",animated);
    if(p->custom)controller_custom_start(p);else controller_host_dismiss(p,animated);
}
static void controller_presentation_shown(struct ControllerPresentation *p) {
    if(p->shown || p->closing)return;p->shown=1;view_state(p->controller)->presenting_transition=0;view_state(p->controller)->appeared=1;
    Word presenter_view=controller_loaded_view(p->presenter);if(presenter_view && view_state(presenter_view)->parent==p->container){view_remove(presenter_view);if(p->presenter_parent)view_add(p->presenter_parent,"Presenter restoration",presenter_view);view_set_frame(presenter_view,"Presenter restoration",p->presenter_frame);}
    if(p->disappears){Word previous=controller_loaded_view(p->presenter);if(previous){view_state(previous)->hidden=1;view_sync_subtree(previous);}controller_appearance(p->presenter,"viewDidDisappear:",p->animated);}
    controller_appearance(p->controller,"viewDidAppear:",p->animated);presentation_controller_call(p,"presentationTransitionDidEnd:",1);
    if(p->coordinator){Word context=p->coordinator;p->coordinator=0;transition_finish(context,1);}ui_search_modal_event(p->controller,1);
    Word block=p->present_completion;p->present_completion=0;if(block){GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=(void (*)(void *))_Block_release,.unwind_state=(void *)block};active_guest_call_boundary=&call;int failed=setjmp(call.environment);if(!failed)((void (*)(Word))read_word(block+16))(block);active_guest_call_boundary=call.previous;_Block_release((void *)block);if(failed)propagate_guest_failure();}
}
static void controller_custom_complete(struct TransitionContext *context,int complete) {
    struct ControllerPresentation *p=view_state(context->owner)->presentation_host;if(!p || p->coordinator!=(Word)context){transition_finish((Word)context,complete);return;}if(p->custom_done)return;p->custom_done=1;
    if(context->animator){Method ended=find_implementation(context->animator,"animationEnded:");if(ended)ended(context->animator,"animationEnded:",complete,0,0,0);}
    if(!p->closing){if(complete)controller_presentation_shown(p);else{p->cancelled=1;controller_host_dismiss(p,0);}}
    else if(complete)controller_host_dismiss(p,0);
    else{p->closing=0;view_state(p->controller)->dismissing_transition=0;view_set_frame(p->root,"Cancelled modal transition",context->from_initial);controller_appearance(p->controller,"viewWillAppear:",p->animated);if(p->disappears)controller_appearance(p->presenter,"viewWillDisappear:",p->animated);controller_appearance(p->controller,"viewDidAppear:",p->animated);if(p->disappears)controller_appearance(p->presenter,"viewDidDisappear:",p->animated);presentation_controller_call(p,"dismissalTransitionDidEnd:",0);p->coordinator=0;transition_finish((Word)context,0);if(p->dismiss_completion){_Block_release((void *)p->dismiss_completion);p->dismiss_completion=0;}}
}
JNIEXPORT jboolean JNICALL HOST_JNI(HostActivity_guestControllerCanDismiss)(JNIEnv *env,jobject instance,jlong token) {
    struct ControllerPresentation *p=controller_presentation_for_token(token);if(!p || p->closing)return JNI_FALSE;if(view_state(p->controller)->modal_in_popover)return JNI_FALSE;may_unwind=1;int failed=setjmp(boundary);Word allowed=1;
    if(!failed){Word delegate=0,object=0;const char *selector=NULL;if(p->legacy){object=p->legacy;delegate=load_weak_retained(&((struct HostObject *)object)->content[1]);selector="popoverControllerShouldDismissPopover:";}else if(view_state(p->controller)->popover){object=view_state(p->controller)->popover;delegate=load_weak_retained(&view_state(object)->controller);selector="popoverPresentationControllerShouldDismissPopover:";}Method method=delegate && selector ? find_implementation(delegate,selector) : NULL;if(method)allowed=method(delegate,selector,object,0,0,0)&255;metal_object_release(delegate);}
    may_unwind=0;return !failed && allowed ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_guestControllerEvent)(JNIEnv *env,jobject instance,jlong token,jint event,jint width,jint height) {
    struct ControllerPresentation *p=controller_presentation_for_token(token);if(!p)return NULL;may_unwind=1;snprintf(stage,sizeof(stage),"UIViewController presentation event");int failed=setjmp(boundary);Word block=0;
    if(!failed){if(event==0 && !p->closing && width>0 && height>0){p->width=width/screen_scale();p->height=height/screen_scale();controller_presentation_resize(p->controller);}
        else if(event==1 && !p->shown && !p->closing){if(p->custom)controller_custom_start(p);else controller_presentation_shown(p);}
        else if(event==2){p->interactive=1;controller_presentation_dismiss(p->controller,"System controller dismissal",1,0);}
        else if(event==3 || event==4){controller_presentation_finish(p,event==3);}}
    if(block)_Block_release((void *)block);if(failed){struct ControllerPresentation *active=controller_presentation_for_token(token);if(active)controller_presentation_abort((void *)active->controller);}may_unwind=0;return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
static void ui_controller_present(Word object,const char *selector,Word controller,Word animated,Word completion) {
    if (controller && (view_state(controller)->modal_style==3 || view_state(controller)->modal_style==6)) {
        Word context=object;
        while (view_state(context)->parent && !view_state(context)->defines_context) context=view_state(context)->parent;
        object=context;
    }
    if (!controller || view_state(object)->presented || view_state(controller)->presenting)
        stop("Unsupported or already presented controller",selector);
    if (read_word(controller)==external_class("_OBJC_CLASS_$_UIActivityViewController")) { ui_share_present(object,selector,controller,completion); return; }
    if(class_inherits(read_word(controller),external_class("_OBJC_CLASS_$_UIImagePickerController"))){photo_present(object,selector,controller,completion);return;}
    struct UIKitAlert *alert;
    unsigned external_modal=0;
    if (class_inherits(read_word(controller),external_class("_OBJC_CLASS_$_UIAlertController"))) alert=(void *)controller;
    else if (view_state(controller)->deferred_storyboard) alert=storyboard_capability_alert(controller);
    else { alert=extension_modal(controller,selector); if (!alert){controller_presentation_begin(object,controller,selector,animated!=0,completion);return;} external_modal=1; }
    alert->external_modal=external_modal;
    alert->animated=animated!=0;
    alert->controller=controller; alert->presented=1; alert->presenter=object;
    view_state(object)->presented=controller; view_state(controller)->presenting=object; view_state(controller)->modal_alert=(Word)alert;
    alert->present_completion=completion ? (Word)_Block_copy((void *)completion) : 0;
    ui_alert_present(alert,selector);
}
static jobject ui_modal_text(JNIEnv *env,jclass cls,Word plain,Word attributed,long alignment,unsigned tint) {
    struct UIKitColor color={external_class("_OBJC_CLASS_$_UIColor"),((tint>>16)&255)/255.0,((tint>>8)&255)/255.0,(tint&255)/255.0,1};
    struct LabelState state={.text=attributed ? attributed_string(attributed) : plain ? plain : copy_string(""),.attributed=attributed,.alignment=alignment,.color=(Word)&color};
    jobject text=(*env)->NewLocalRef(env,label_rich_text(env,cls,&state));
    (*env)->DeleteGlobalRef(env,state.rich_text); return text;
}
static void ui_custom_modal_present(struct UIKitAlert *alert,const char *selector) {
    struct I2AModal *description=&alert->custom;
    JNIEnv *env=attached_environment(selector); jclass cls=host_class_local(env),sequence=(*env)->FindClass(env,"java/lang/CharSequence");
    jmethodID show=(*env)->GetMethodID(env,cls,"showGuestModal","(JLjava/lang/String;Ljava/lang/CharSequence;Ljava/lang/CharSequence;[Ljava/lang/CharSequence;F[BZ)V");
    jobject title=ui_modal_text(env,cls,description->title,description->attributed_title,1,0),message=ui_modal_text(env,cls,description->message,description->attributed_message,0,0);
    jobjectArray actions=(*env)->NewObjectArray(env,description->count,sequence,NULL);
    for (unsigned i=0;i<description->count;++i) {
        jobject text=ui_modal_text(env,cls,description->actions[i].title,description->actions[i].attributed_title,1,0x007aff);
        (*env)->SetObjectArrayElement(env,actions,i,text); (*env)->DeleteLocalRef(env,text);
    }
    jbyteArray image=NULL;
    if (description->image_name) {
        Word original=ui_image_named(external_class("_OBJC_CLASS_$_UIImage"),"imageNamed:",copy_string(description->image_name));
        struct HostObject *png=original ? (void *)image_png((void *)original) : NULL;
        if (!png || png->content[0]>INT32_MAX) stop("Invalid external modal image",description->image_name);
        image=(*env)->NewByteArray(env,png->content[0]); (*env)->SetByteArrayRegion(env,image,0,png->content[0],(void *)data_buffer(png));
    }
    jstring name=(*env)->NewStringUTF(env,description->presentation);
    host_call_void(env,show,(jlong)alert,name,title,message,actions,(jfloat)screen_scale(),image,(jboolean)alert->animated);
    if (image) (*env)->DeleteLocalRef(env,image);
    (*env)->DeleteLocalRef(env,name); (*env)->DeleteLocalRef(env,title); (*env)->DeleteLocalRef(env,message); (*env)->DeleteLocalRef(env,actions); (*env)->DeleteLocalRef(env,sequence); (*env)->DeleteLocalRef(env,cls);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); stop("Android custom modal failed",selector); }
}
static void ui_alert_present(struct UIKitAlert *alert,const char *selector) {
    if (alert->custom.presentation) { ui_custom_modal_present(alert,selector); return; }
    JNIEnv *env=attached_environment(selector); jclass cls=host_class_local(env),string=(*env)->FindClass(env,"java/lang/String");
    jmethodID show=(*env)->GetMethodID(env,cls,"showGuestAlert","(JIILjava/lang/String;Ljava/lang/String;[Ljava/lang/String;[Z[I[Ljava/lang/String;[Ljava/lang/String;[I[J)V");
    struct Sequence *actions=(void *)alert->actions;
    jint cancel=-1;
    jobjectArray titles=(*env)->NewObjectArray(env,actions->count,string,NULL); jbooleanArray enabled=(*env)->NewBooleanArray(env,actions->count);
    jintArray styles=(*env)->NewIntArray(env,actions->count);
    for (size_t i=0;i<actions->count;++i) {
        struct UIKitAlertAction *action=(void *)actions->items[i]; jstring title=http_java_string(env,action->title);
        (*env)->SetObjectArrayElement(env,titles,i,title); jboolean value=action->enabled; (*env)->SetBooleanArrayRegion(env,enabled,i,1,&value);
        jint style=action->style; (*env)->SetIntArrayRegion(env,styles,i,1,&style);
        if (style==1) cancel=(jint)i;
        if (title) (*env)->DeleteLocalRef(env,title);
    }
    jstring title=http_java_string(env,alert->title),message=http_java_string(env,alert->message);
    struct Sequence *fields=(void *)alert->fields; size_t count=fields ? fields->count : 0;
    jobjectArray values=(*env)->NewObjectArray(env,count,string,NULL),hints=(*env)->NewObjectArray(env,count,string,NULL);
    jintArray options=(*env)->NewIntArray(env,count*5);
    jlongArray tokens=(*env)->NewLongArray(env,count);
    for (size_t i=0;i<count;++i) {
        struct TextFieldState *field=text_field_state(fields->items[i]);
        jlong token=field->object;(*env)->SetLongArrayRegion(env,tokens,i,1,&token);
        jstring value=http_java_string(env,field->properties[0]),hint=http_java_string(env,field->properties[1]);
        (*env)->SetObjectArrayElement(env,values,i,value); (*env)->SetObjectArrayElement(env,hints,i,hint);
        jint settings[]={field->properties[13],field->properties[6],field->properties[9],field->properties[15],field->properties[16]};
        (*env)->SetIntArrayRegion(env,options,i*5,5,settings);
        if (value) (*env)->DeleteLocalRef(env,value); if (hint) (*env)->DeleteLocalRef(env,hint);
    }
    host_call_void(env,show,(jlong)alert,(jint)alert->style,cancel,title,message,titles,enabled,styles,values,hints,options,tokens);
    (*env)->DeleteLocalRef(env,tokens);
    (*env)->DeleteLocalRef(env,styles);
    (*env)->DeleteLocalRef(env,values); (*env)->DeleteLocalRef(env,hints); (*env)->DeleteLocalRef(env,options);
    if (title) (*env)->DeleteLocalRef(env,title); if (message) (*env)->DeleteLocalRef(env,message);
    (*env)->DeleteLocalRef(env,titles); (*env)->DeleteLocalRef(env,enabled); (*env)->DeleteLocalRef(env,string); (*env)->DeleteLocalRef(env,cls);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); stop("Android alert presentation failed",selector); }
    LOG("Original UIKit alert queued: actions=%lu",actions->count);
}
static void ui_alert_clear(struct UIKitAlert *alert) {
    struct Sequence *fields=(void *)alert->fields;
    for(size_t i=0;fields && i<fields->count;++i){Word object=fields->items[i];touch_cancel_view(object);if(text_first_responder==object)text_resign(object);view_remove(object);view_state(object)->host_container=0;}
    if (alert->presenter) view_state(alert->presenter)->presented=0;
    view_state(alert->controller)->presenting=0; view_state(alert->controller)->modal_alert=0; alert->presenter=0; alert->presented=0;
}
static Word ui_legacy_initialize(Word object,const char *selector) {
    struct UIKitLegacyAlert *legacy=(void *)object;
    if (!legacy->alert) {
        legacy->sheet=class_inherits(legacy->isa,external_class("_OBJC_CLASS_$_UIActionSheet"));
        legacy->cancel=legacy->destructive=-1;
        legacy->alert=(void *)ui_alert_create(external_class("_OBJC_CLASS_$_UIAlertController"),selector,0,0,!legacy->sheet);
        legacy->alert->legacy=legacy;
    }
    return object;
}
static Word ui_legacy_add_button(Word object,const char *selector,Word title) {
    ui_legacy_initialize(object,selector); struct UIKitLegacyAlert *legacy=(void *)object;
    Word index=((struct Sequence *)legacy->alert->actions)->count;
    Word action=ui_alert_action(external_class("_OBJC_CLASS_$_UIAlertAction"),selector,title,0,0);
    ui_alert_add(legacy->alert,selector,(void *)action); return index;
}
__attribute__((used,noinline)) static Word ui_legacy_init_arguments(Word object,const char *selector,Word title,Word a,Word b,Word c,Word first,const Word *remaining) {
    ui_legacy_initialize(object,selector); struct UIKitLegacyAlert *legacy=(void *)object;
    ui_alert_set_title(legacy->alert,selector,title);
    legacy->delegate=legacy->sheet ? a : b;
    Word cancel=legacy->sheet ? b : c;
    if (!legacy->sheet) {
        ui_alert_set_message(legacy->alert,selector,a);
        if (cancel) legacy->cancel=ui_legacy_add_button(object,selector,cancel);
    } else if (c) legacy->destructive=ui_legacy_add_button(object,selector,c);
    size_t count=0;
    while (first) {
        if (++count>4096) stop("Unterminated alert button arguments",selector);
        ui_legacy_add_button(object,selector,first); first=*remaining++;
    }
    if (legacy->sheet && cancel) legacy->cancel=ui_legacy_add_button(object,selector,cancel);
    return object;
}
__attribute__((naked)) static void ui_legacy_init(void) { __asm__ volatile("mov x7,sp\n b ui_legacy_init_arguments"); }
static void ui_legacy_delegate_call(struct UIKitLegacyAlert *legacy,const char *alert_selector,const char *sheet_selector,int indexed,intptr_t index) {
    const char *selector=legacy->sheet ? sheet_selector : alert_selector;
    Method callback=legacy->delegate ? find_implementation(legacy->delegate,selector) : NULL;
    if (callback) callback(legacy->delegate,selector,(Word)legacy,indexed ? (Word)index : 0,0,0);
}
static void ui_legacy_begin_dismiss(struct UIKitLegacyAlert *legacy,intptr_t index,int clicked,int cancelled) {
    if (!legacy->alert->presented || legacy->dismissing) return;
    legacy->dismissing=1; legacy->dismiss_index=index;
    if (cancelled) ui_legacy_delegate_call(legacy,"alertViewCancel:","actionSheetCancel:",0,0);
    if (clicked) ui_legacy_delegate_call(legacy,"alertView:clickedButtonAtIndex:","actionSheet:clickedButtonAtIndex:",1,index);
    ui_legacy_delegate_call(legacy,"alertView:willDismissWithButtonIndex:","actionSheet:willDismissWithButtonIndex:",1,index);
}
static void ui_legacy_show_deliver(void *context) {
    struct UIKitLegacyAlert *legacy=context;
    if (!legacy->alert->presented || legacy->dismissing) return;
    ui_legacy_delegate_call(legacy,"willPresentAlertView:","willPresentActionSheet:",0,0);
    if (!legacy->dismissing) ui_alert_present(legacy->alert,"show");
}
static void ui_legacy_show(Word object,const char *selector) {
    ui_legacy_initialize(object,selector); struct UIKitLegacyAlert *legacy=(void *)object;
    if (legacy->alert->presented) return;
    struct Sequence *actions=(void *)legacy->alert->actions;
    for (size_t i=0;i<actions->count;++i) ((struct UIKitAlertAction *)actions->items[i])->style=
        (intptr_t)i==legacy->cancel ? 1 : (intptr_t)i==legacy->destructive ? 2 : 0;
    legacy->alert->presented=1; legacy->dismissing=0;
    schedule_main_function(ui_legacy_show_deliver,legacy);
}
struct UIKitLegacyDismiss { struct UIKitLegacyAlert *legacy; intptr_t index; unsigned animated; };
static void ui_legacy_dismiss_deliver(void *context) {
    struct UIKitLegacyDismiss *request=context; struct UIKitLegacyAlert *legacy=request->legacy;
    intptr_t index=request->index; unsigned animated=request->animated; free(request);
    if (!legacy->alert->presented || legacy->dismissing) return;
    ui_legacy_begin_dismiss(legacy,index,0,0);
    JNIEnv *env=attached_environment("dismissWithClickedButtonIndex:animated:"); jclass cls=host_class_local(env);
    jmethodID dismiss=(*env)->GetMethodID(env,cls,"dismissGuestAlert","(JJZ)V");
    host_call_void(env,dismiss,(jlong)legacy->alert,(jlong)0,(jboolean)animated); (*env)->DeleteLocalRef(env,cls);
}
static void ui_legacy_dismiss(Word object,const char *selector,intptr_t index,Word animated) {
    struct UIKitLegacyAlert *legacy=(void *)object; if (!legacy->alert || !legacy->alert->presented) return;
    struct Sequence *actions=(void *)legacy->alert->actions;
    if (index < -1 || (index>=0 && (size_t)index>=actions->count)) stop("Invalid alert button index",selector);
    struct UIKitLegacyDismiss *request=malloc(sizeof(*request)); if (!request) stop("Allocation failed",selector);
    *request=(struct UIKitLegacyDismiss){legacy,index,animated!=0}; schedule_main_function(ui_legacy_dismiss_deliver,request);
}
static Word ui_legacy_property(Word object,const char *selector) {
    ui_legacy_initialize(object,selector); struct UIKitLegacyAlert *legacy=(void *)object;
    if (!strcmp(selector,"title")) return legacy->alert->title;
    if (!strcmp(selector,"message")) return legacy->alert->message;
    if (!strcmp(selector,"delegate")) return legacy->delegate;
    if (!strcmp(selector,"cancelButtonIndex")) return legacy->cancel;
    if (!strcmp(selector,"destructiveButtonIndex")) return legacy->destructive;
    if (!strcmp(selector,"isVisible")) return legacy->alert->presented;
    struct Sequence *actions=(void *)legacy->alert->actions;
    if (!strcmp(selector,"numberOfButtons")) return actions->count;
    for (size_t i=0;i<actions->count;++i) if ((intptr_t)i!=legacy->cancel && (intptr_t)i!=legacy->destructive) return i;
    return -1;
}
static void ui_legacy_set_property(Word object,const char *selector,Word value) {
    ui_legacy_initialize(object,selector); struct UIKitLegacyAlert *legacy=(void *)object;
    if (!strcmp(selector,"setTitle:")) ui_alert_set_title(legacy->alert,selector,value);
    else if (!strcmp(selector,"setMessage:")) ui_alert_set_message(legacy->alert,selector,value);
    else if (!strcmp(selector,"setDelegate:")) legacy->delegate=value;
    else {
        struct Sequence *actions=(void *)legacy->alert->actions;
        if ((intptr_t)value < -1 || ((intptr_t)value>=0 && value>=actions->count)) stop("Invalid alert button index",selector);
        if (!strcmp(selector,"setCancelButtonIndex:")) legacy->cancel=value; else legacy->destructive=value;
    }
}
static Word ui_legacy_button_title(Word object,const char *selector,Word index) {
    ui_legacy_initialize(object,selector); struct UIKitLegacyAlert *legacy=(void *)object;
    struct Sequence *actions=(void *)legacy->alert->actions;
    if (index>=actions->count) stop("Invalid alert button index",selector);
    return ((struct UIKitAlertAction *)actions->items[index])->title;
}
static void ui_alert_completion_deliver(void *copied) { Word block=(Word)copied; ((void (*)(Word))read_word(block+16))(block); _Block_release(copied); }
static void ui_controller_dismiss(Word object,const char *selector,Word animated,Word completion) {
    Word target=view_state(object)->presenting ? object : view_state(object)->presented;
    Word copied=completion ? (Word)_Block_copy((void *)completion) : 0;
    if (target) {
        if (read_word(target)==external_class("_OBJC_CLASS_$_UIActivityViewController")) { ui_share_dismiss(target,selector,copied); return; }
        if(class_inherits(read_word(target),external_class("_OBJC_CLASS_$_UIImagePickerController"))){photo_dismiss(target,selector,copied);return;}
        if(view_state(target)->presentation_host){controller_presentation_dismiss(target,selector,animated!=0,copied);return;}
        struct UIKitAlert *alert=(void *)view_state(target)->modal_alert;
        if (!alert) stop("Unsupported modal controller",selector);
        ui_alert_clear(alert);
        JNIEnv *env=attached_environment(selector); jclass cls=host_class_local(env);
        jmethodID dismiss=(*env)->GetMethodID(env,cls,"dismissGuestAlert","(JJZ)V"); host_call_void(env,dismiss,(jlong)alert,(jlong)copied,(jboolean)(animated!=0)); (*env)->DeleteLocalRef(env,cls);
        if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); stop("Android modal dismissal failed",selector); }
        return;
    }
    if (copied) schedule_main_function(ui_alert_completion_deliver,(void *)copied);
}
static Word legacy_popover_init(Word object,const char *selector,Word controller) {
    if(!controller || !class_inherits(read_word(controller),external_class("_OBJC_CLASS_$_UIViewController")))stop("Invalid popover content controller",selector);view_strong_property(&((struct HostObject *)object)->content[0],controller);return object;
}
static Word legacy_popover_property(Word object,const char *selector) { struct HostObject *popover=(void *)object;return !strcmp(selector,"contentViewController") ? popover->content[0] : !strcmp(selector,"delegate") ? load_weak(&popover->content[1]) : popover->content[0] && view_state(popover->content[0])->presenting!=0; }
static void legacy_popover_set(Word object,const char *selector,Word value) { struct HostObject *popover=(void *)object;if(!strcmp(selector,"setDelegate:")){store_weak(&popover->content[1],value);return;}if(popover->content[0] && view_state(popover->content[0])->presenting)stop("Changing visible popover content is unavailable",selector);legacy_popover_init(object,selector,value); }
static struct GuestSize legacy_popover_size(Word object) { struct HostObject *popover=(void *)object;return popover->content[0] ? controller_preferred_size(popover->content[0]) : (struct GuestSize){0}; }
static void legacy_popover_set_size(Word object,const char *selector,struct GuestSize value) { struct HostObject *popover=(void *)object;if(popover->content[0])controller_set_preferred_size(popover->content[0],selector,value); }
static void legacy_popover_present(Word object,const char *selector,struct GuestRect rect,Word source,Word arrows,Word animated) {
    struct HostObject *legacy=(void *)object;Word controller=legacy->content[0];if(!controller || !source || !view_window(source))stop("Popover requires attached source content",selector);view_state(controller)->modal_style=7;Word popover=controller_popover(controller);popover_set_source(popover,"setSourceView:",source);view_set_frame(popover,"setSourceRect:",rect);popover_set_arrows(popover,"setPermittedArrowDirections:",arrows);
    Word presenter=0;for(Word current=source;current;current=view_state(current)->parent)if(view_state(current)->controller){presenter=view_state(current)->controller;break;}if(!presenter)presenter=window_controller(view_window(source));if(!presenter)stop("Popover source has no controller",selector);ui_controller_present(presenter,selector,controller,animated,0);if(view_state(controller)->presentation_host)view_state(controller)->presentation_host->legacy=object;
}
static void legacy_popover_present_item(Word object,const char *selector,Word item,Word arrows,Word animated) { if(!item || !class_inherits(read_word(item),external_class("_OBJC_CLASS_$_UIBarButtonItem")))stop("Invalid popover bar item",selector);Word source=bar_item_view(item);if(!source)stop("Popover bar item has no visible view",selector);legacy_popover_present(object,selector,view_bounds(source),source,arrows,animated); }
static void legacy_popover_dismiss(Word object,const char *selector,Word animated) { Word controller=((struct HostObject *)object)->content[0];if(controller && view_state(controller)->presenting)ui_controller_dismiss(controller,selector,animated,0); }
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_completeModalDismiss)(JNIEnv *env,jobject instance,jlong value) {
    may_unwind=1; snprintf(stage,sizeof(stage),"Original modal dismiss completion"); int failed=setjmp(boundary);
    if (!failed && value) ((void (*)(Word))read_word((Word)value+16))((Word)value);
    if (value) _Block_release((void *)(Word)value);
    may_unwind=0; return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_completeAlert)(JNIEnv *env,jobject instance,jlong token,jint index) {
    struct UIKitAlert *alert=(void *)(Word)token; if (!alert || !class_inherits(alert->isa,external_class("_OBJC_CLASS_$_UIAlertController"))) return (*env)->NewStringUTF(env,"Invalid original alert handle");
    struct StartupStallScope stall=startup_stall_begin("UIKit modal callback",(Word)(intptr_t)index);
    may_unwind=1; snprintf(stage,sizeof(stage),"Original UIKit alert callback"); int failed=setjmp(boundary);
    if (!failed && alert->legacy) {
        struct UIKitLegacyAlert *legacy=alert->legacy;
        if (index==-1) {
            if (alert->presented && !legacy->dismissing) ui_legacy_delegate_call(legacy,"didPresentAlertView:","didPresentActionSheet:",0,0);
        } else if (index==-3) {
            if (legacy->dismissing) {
                intptr_t selected=legacy->dismiss_index; alert->presented=0; legacy->dismissing=0;
                ui_legacy_delegate_call(legacy,"alertView:didDismissWithButtonIndex:","actionSheet:didDismissWithButtonIndex:",1,selected);
            }
        } else {
            intptr_t selected=index==-2 ? legacy->cancel : index;
            struct Sequence *actions=(void *)alert->actions;
            if (selected < -1 || (selected>=0 && (size_t)selected>=actions->count)) stop("Invalid alert action index","UIKit");
            ui_legacy_begin_dismiss(legacy,selected,index>=0,index==-2);
        }
    } else if (!failed && index==-1) {
        Word block=alert->present_completion; alert->present_completion=0;
        if (block) { ((void (*)(Word))read_word(block+16))(block); _Block_release((void *)block); }
    } else if (!failed && index!=-3) {
        struct Sequence *actions=(void *)alert->actions;
        if (index==-2) for (size_t i=0;i<actions->count;++i) if (((struct UIKitAlertAction *)actions->items[i])->style==1) { index=i; break; }
        if (index<0 || (size_t)index>=actions->count) stop("Invalid alert action index","UIKit");
        struct UIKitAlertAction *action=(void *)actions->items[index];
        if (!action->enabled) stop("Disabled alert action selected","UIKit");
        if (alert->external_modal) {
            if (!alert->submitting && alert->presented) {
                alert->submitting=1;
                runtime_extension.complete_modal(alert->controller,(unsigned)index);
            }
        } else {
            Word controller=alert->controller;
            ui_alert_clear(alert);
            if (view_state(controller)->deferred_storyboard) storyboard_capability_close(controller);
            if (action->handler) ((void (*)(Word,Word))read_word(action->handler+16))(action->handler,(Word)action);
        }
    }
    startup_stall_end(stall);may_unwind=0; return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
static Method ui_alerts_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(receiver && !class_receiver){
        if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController")) && !strcmp(selector,"presentationController"))return (Method)controller_presentation_controller;
        if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController"))){if(!strcmp(selector,"transitioningDelegate"))return (Method)controller_transition_delegate;if(!strcmp(selector,"setTransitioningDelegate:"))return (Method)controller_set_transition_delegate;}
        if(!strcmp(receiver,"_OBJC_CLASS_$_UIPresentationController")){
            if(!strcmp(selector,"initWithPresentedViewController:presentingViewController:"))return (Method)presentation_controller_init;
            if(!strcmp(selector,"setDelegate:"))return (Method)presentation_controller_delegate;
            if(!strcmp(selector,"frameOfPresentedViewInContainerView"))return (Method)presentation_controller_frame;
            const char *properties[]={"presentedViewController","presentingViewController","delegate","presentedView","containerView","presentationStyle"};for(unsigned i=0;i<COUNT(properties);++i)if(!strcmp(selector,properties[i]))return (Method)presentation_controller_property;
            if(!strcmp(selector,"presentationTransitionWillBegin") || !strcmp(selector,"presentationTransitionDidEnd:") || !strcmp(selector,"dismissalTransitionWillBegin") || !strcmp(selector,"dismissalTransitionDidEnd:") || !strcmp(selector,"containerViewWillLayoutSubviews") || !strcmp(selector,"containerViewDidLayoutSubviews"))return (Method)noop;
        }
    }
    if (!receiver) return NULL;
    Word cls=class_receiver ? object : read_word(object);
    if(!class_receiver && class_inherits(cls,external_class("_OBJC_CLASS_$_UIPopoverController"))){if(!strcmp(selector,"initWithContentViewController:"))return (Method)legacy_popover_init;if(!strcmp(selector,"contentViewController") || !strcmp(selector,"delegate") || !strcmp(selector,"isPopoverVisible"))return (Method)legacy_popover_property;if(!strcmp(selector,"setDelegate:") || !strcmp(selector,"setContentViewController:") || !strcmp(selector,"setContentViewController:animated:"))return (Method)legacy_popover_set;if(!strcmp(selector,"popoverContentSize"))return (Method)legacy_popover_size;if(!strcmp(selector,"setPopoverContentSize:") || !strcmp(selector,"setPopoverContentSize:animated:"))return (Method)legacy_popover_set_size;if(!strcmp(selector,"presentPopoverFromRect:inView:permittedArrowDirections:animated:"))return (Method)legacy_popover_present;if(!strcmp(selector,"presentPopoverFromBarButtonItem:permittedArrowDirections:animated:"))return (Method)legacy_popover_present_item;if(!strcmp(selector,"dismissPopoverAnimated:"))return (Method)legacy_popover_dismiss;}
    int legacy_sheet=class_inherits(cls,external_class("_OBJC_CLASS_$_UIActionSheet"));
    if (!class_receiver && (legacy_sheet || class_inherits(cls,external_class("_OBJC_CLASS_$_UIAlertView")))) {
        if (!strcmp(selector,"init")) return (Method)ui_legacy_initialize;
        if ((!legacy_sheet && !strcmp(selector,"initWithTitle:message:delegate:cancelButtonTitle:otherButtonTitles:")) ||
            (legacy_sheet && !strcmp(selector,"initWithTitle:delegate:cancelButtonTitle:destructiveButtonTitle:otherButtonTitles:"))) return (Method)ui_legacy_init;
        if ((!legacy_sheet && !strcmp(selector,"show")) || (legacy_sheet && (!strcmp(selector,"showInView:") || !strcmp(selector,"showFromTabBar:") || !strcmp(selector,"showFromToolbar:")))) return (Method)ui_legacy_show;
        if (!strcmp(selector,"dismissWithClickedButtonIndex:animated:")) return (Method)ui_legacy_dismiss;
        if (!strcmp(selector,"addButtonWithTitle:")) return (Method)ui_legacy_add_button;
        if (!strcmp(selector,"buttonTitleAtIndex:")) return (Method)ui_legacy_button_title;
        if (!strcmp(selector,"title") || (!legacy_sheet && !strcmp(selector,"message")) || !strcmp(selector,"delegate") || !strcmp(selector,"cancelButtonIndex") ||
            (legacy_sheet && !strcmp(selector,"destructiveButtonIndex")) || !strcmp(selector,"isVisible") || !strcmp(selector,"numberOfButtons") || !strcmp(selector,"firstOtherButtonIndex")) return (Method)ui_legacy_property;
        if (!strcmp(selector,"setTitle:") || (!legacy_sheet && !strcmp(selector,"setMessage:")) || !strcmp(selector,"setDelegate:") || !strcmp(selector,"setCancelButtonIndex:") ||
            (legacy_sheet && !strcmp(selector,"setDestructiveButtonIndex:"))) return (Method)ui_legacy_set_property;
    }
    if (class_inherits(cls,external_class("_OBJC_CLASS_$_UIAlertController"))) {
        if (class_receiver && !strcmp(selector,"alertControllerWithTitle:message:preferredStyle:")) return (Method)ui_alert_create;
        if (!class_receiver) {
            if (!strcmp(selector,"setModalPresentationStyle:")) return (Method)controller_modal_style;
            if (!strcmp(selector,"modalPresentationStyle")) return (Method)controller_get_modal_style;
            if (!strcmp(selector,"addAction:")) return (Method)ui_alert_add;
            if (!strcmp(selector,"addTextFieldWithConfigurationHandler:")) return (Method)ui_alert_add_field;
            if (!strcmp(selector,"textFields")) return (Method)ui_alert_fields;
            if (!strcmp(selector,"title")) return (Method)ui_alert_title;
            if (!strcmp(selector,"message")) return (Method)ui_alert_message;
            if (!strcmp(selector,"actions")) return (Method)ui_alert_actions;
            if (!strcmp(selector,"preferredStyle")) return (Method)ui_alert_style;
            if (!strcmp(selector,"setTitle:")) return (Method)ui_alert_set_title;
            if (!strcmp(selector,"setMessage:")) return (Method)ui_alert_set_message;
            if (!strcmp(selector,"setValue:forKey:")) return (Method)ui_alert_value;
            if (!strcmp(selector,"presentedViewController")) return (Method)controller_presented;
            if (!strcmp(selector,"presentingViewController")) return (Method)controller_presenting;
        }
    }
    if (class_inherits(cls,external_class("_OBJC_CLASS_$_UIAlertAction"))) {
        if (class_receiver && !strcmp(selector,"actionWithTitle:style:handler:")) return (Method)ui_alert_action;
        if (!class_receiver) {
            if (!strcmp(selector,"title")) return (Method)ui_action_title;
            if (!strcmp(selector,"style")) return (Method)ui_action_style;
            if (!strcmp(selector,"isEnabled")) return (Method)ui_action_enabled;
            if (!strcmp(selector,"setEnabled:")) return (Method)ui_action_set_enabled;
        }
    }
    if (!class_receiver && class_inherits(cls,external_class("_OBJC_CLASS_$_UIViewController"))) {
        if (!strcmp(selector,"presentViewController:animated:completion:")) return (Method)ui_controller_present;
        if (!strcmp(selector,"dismissViewControllerAnimated:completion:")) return (Method)ui_controller_dismiss;
    }
    return NULL;
}
