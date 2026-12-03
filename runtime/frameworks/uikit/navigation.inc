struct NavigationState {
    Word object,recognizer,driver,displayed,from,to,from_view,to_view,delegate,appearance_child,bound_view,coordinator,previous_stack;
    struct GuestRect from_frame,to_frame;
    double progress;
    unsigned active,updating,pending_animated,appearance_phase,appearance_delivering,programmatic,popping;
};
static struct NavigationState *navigation_state(Word object) {
    struct ViewState *view=view_state(object);if(!view->navigation){struct NavigationState *state=calloc(1,sizeof(*state));if(!state)stop("Allocation failed","UINavigationController");state->object=object;view->navigation=state;}return view->navigation;
}
static void navigation_check_mutation(Word object,const char *selector) {
    struct NavigationState *state=navigation_state(object);
    if(state->updating || (state->active && strcmp(selector,"Interactive navigation")))stop("Navigation transition already in progress",selector);
    if(strcmp(selector,"Interactive navigation")){Word previous=state->previous_stack;state->previous_stack=sequence_copy((void *)view_state(object)->children,"copy");metal_object_release(previous);}
}
static Word navigation_get_delegate(Word object) { return load_weak(&navigation_state(object)->delegate); }
static void navigation_set_delegate(Word object,const char *selector,Word delegate) { store_weak(&navigation_state(object)->delegate,delegate); }
static void navigation_delegate_show(Word object,Word controller,unsigned animated,unsigned shown) {
    Word delegate=load_weak_retained(&navigation_state(object)->delegate);
    if(!delegate)return;
    if(!metal_object_lifetime(delegate))dictionary_reference(delegate,"retain");
    const char *selector=shown ? "navigationController:didShowViewController:animated:" : "navigationController:willShowViewController:animated:";
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){Method method=find_implementation(delegate,selector);if(method)method(delegate,selector,object,controller,animated,0);}
    active_guest_call_boundary=call.previous;dictionary_reference(delegate,"release");if(failed)propagate_guest_failure();
}
static Word navigation_driver_object(Word object) {
    struct NavigationState *state=navigation_state(object);
    if(!state->driver){state->driver=host_allocate(external_class("_OBJC_CLASS_$_I2ANavigationTransition"));((struct HostObject *)state->driver)->content[0]=(Word)state;}
    return state->driver;
}
static void navigation_driver_back(Word object,const char *selector,Word sender) {
    struct NavigationState *state=(void *)((struct HostObject *)object)->content[0];
    if(state->active || view_state(state->object)->presented || ((struct Sequence *)view_state(state->object)->children)->count<=1)return;
    Method pop=find_implementation(state->object,"popViewControllerAnimated:");if(!pop)stop("Missing navigation pop",selector);pop(state->object,"popViewControllerAnimated:",1,0,0,0);
}
static void navigation_callback(Word controller,const char *selector) { Method method=controller ? find_implementation(controller,selector) : NULL;if(method)method(controller,selector,1,0,0,0); }
static void navigation_appearance(Word controller,const char *selector,unsigned animated) { Method method=controller ? find_implementation(controller,selector) : NULL;if(method)method(controller,selector,animated,0,0,0); }
static void navigation_set_displayed(struct NavigationState *state,Word object) {
    if(state->displayed==object)return;Word held=dictionary_reference(object,"retain"),previous=state->displayed;state->displayed=held;dictionary_reference(previous,"release");
}
static void navigation_context_finish(struct NavigationState *state,int complete) { Word context=state->coordinator;state->coordinator=0;transition_finish(context,complete); }
static void navigation_abort(void *pointer) {
    struct NavigationState *state=pointer;Word coordinator=state->coordinator;struct TransitionContext *context=(void *)coordinator;state->coordinator=0;
    if(context){if(context->from_view){struct ViewState *v=view_state(context->from_view);v->frame=context->from_initial;v->bounds.width=v->frame.width;v->bounds.height=v->frame.height;}if(context->to_view){struct ViewState *v=view_state(context->to_view);v->frame=context->to_initial;v->bounds.width=v->frame.width;v->bounds.height=v->frame.height;}if(context->from)view_state(context->from)->appeared=1;if(context->to)view_state(context->to)->appeared=0;}
    if(state->previous_stack){struct ViewState *owner=view_state(state->object);Word current=owner->children;struct Sequence *children=(void *)current;for(size_t i=0;children && i<children->count;++i)if(view_state(children->items[i])->parent==state->object)view_state(children->items[i])->parent=0;owner->children=state->previous_stack;state->previous_stack=0;children=(void *)owner->children;for(size_t i=0;children && i<children->count;++i)view_state(children->items[i])->parent=state->object;metal_object_release(current);}
    state->active=state->programmatic=state->updating=0;state->from=state->to=state->from_view=state->to_view=0;state->progress=0;view_state(state->object)->needs_layout=1;transition_abandon(coordinator);
}
static void navigation_context_abort(Word owner) { navigation_abort(navigation_state(owner)); }
static void navigation_transition_apply(struct TransitionContext *context,double progress) {
    struct NavigationState *state=navigation_state(context->owner);struct GuestRect from=context->from_initial,to=context->to_final;double width=to.width;
    if(state->popping){from.x+=progress*width;to.x-=(1-progress)*width*.3;}else{from.x-=progress*width*.3;to.x+=(1-progress)*width;}
    if(context->from_view)view_set_frame(context->from_view,"Navigation animation",from);if(context->to_view)view_set_frame(context->to_view,"Navigation animation",to);
}
static void navigation_programmatic_complete(struct TransitionContext *context,int complete) {
    struct NavigationState *state=navigation_state(context->owner);Word owner=state->object,from=context->from,to=context->to;unsigned animated=context->animated;
    state->updating=1;
    if(!complete && state->previous_stack){struct Sequence *children=(void *)view_state(owner)->children;while(children->count)view_remove(children->items[children->count-1]);struct ArrayView old=array_view(state->previous_stack,"Navigation rollback");for(size_t i=0;i<old.count;++i)view_add(owner,"Navigation rollback",array_view_at(&old,i,"Navigation rollback"));}
    if(!complete){navigation_appearance(to,"viewWillDisappear:",animated);navigation_appearance(from,"viewWillAppear:",animated);}
    if(context->from_view)view_set_frame(context->from_view,"Navigation completion",context->from_initial);if(context->to_view)view_set_frame(context->to_view,"Navigation completion",context->to_final);
    if(complete && context->from_view)view_remove(context->from_view);if(!complete && context->to_view)view_remove(context->to_view);
    if(from)view_state(from)->appeared=!complete;if(to)view_state(to)->appeared=complete;
    navigation_appearance(complete ? from : to,"viewDidDisappear:",animated);navigation_appearance(complete ? to : from,"viewDidAppear:",animated);
    navigation_set_displayed(state,complete ? to : from);state->active=state->programmatic=0;
    navigation_delegate_show(owner,complete ? to : from,animated,1);
    if(context->animator){Method ended=find_implementation(context->animator,"animationEnded:");if(ended)ended(context->animator,"animationEnded:",complete,0,0,0);}
    Word previous=state->previous_stack;state->previous_stack=0;metal_object_release(previous);navigation_context_finish(state,complete);state->updating=0;ui_navigation_bar_attach(owner);
}
static void navigation_start_programmatic(struct NavigationState *state,Word previous,Word top,Word view) {
    struct ViewState *container=view_state(state->object);struct TransitionContext *context=(void *)state->coordinator;
    context->complete=navigation_programmatic_complete;context->abort=navigation_context_abort;context->apply=navigation_transition_apply;context->to_final=view_state(container->view)->bounds;
    state->popping=previous && view_state(previous)->parent!=state->object;state->active=state->programmatic=1;
    if(view){view_add(container->view,"Navigation transition",view);view_state(top)->owner_window=container->owner_window;}
    if(state->popping && context->from_view)view_add(container->view,"Navigation transition",context->from_view);
    Word delegate=load_weak_retained(&state->delegate);Method method=delegate ? find_implementation(delegate,"navigationController:animationControllerForOperation:fromViewController:toViewController:") : NULL;
    if(method)context->animator=metal_object_retain(method(delegate,"navigationController:animationControllerForOperation:fromViewController:toViewController:",state->object,state->popping ? 2 : 1,previous,top));
    if(context->animator){Method duration=find_implementation(context->animator,"transitionDuration:");if(!duration)stop("Animator has no duration","UINavigationController");context->duration=((double (*)(Word,const char *,Word))duration)(context->animator,"transitionDuration:",(Word)context);if(!isfinite(context->duration) || context->duration<0)stop("Invalid animator duration","UINavigationController");
        method=delegate ? find_implementation(delegate,"navigationController:interactionControllerForAnimationController:") : NULL;if(method)context->interactive_driver=metal_object_retain(method(delegate,"navigationController:interactionControllerForAnimationController:",state->object,context->animator,0,0));
    }
    metal_object_release(delegate);state->bound_view=container->view;state->updating=0;ui_navigation_bar_attach(state->object);
    if(context->interactive_driver){context->interactive=context->initially_interactive=1;Method start=find_implementation(context->interactive_driver,"startInteractiveTransition:");if(!start)stop("Invalid interactive transition driver","UINavigationController");start(context->interactive_driver,"startInteractiveTransition:",(Word)context,0,0,0);}
    else if(context->animator){Method interruptible=find_implementation(context->animator,"interruptibleAnimatorForTransition:");Word driver=interruptible ? interruptible(context->animator,"interruptibleAnimatorForTransition:",(Word)context,0,0,0) : 0;
        Method animate=driver ? find_implementation(driver,"startAnimation") : find_implementation(context->animator,"animateTransition:");if(!animate)stop("Animator has no transition implementation","UINavigationController");if(driver)animate(driver,"startAnimation",0,0,0,0);else animate(context->animator,"animateTransition:",(Word)context,0,0,0);}
    else{navigation_transition_apply(context,0);transition_settle(context,1);}
}
static void navigation_update_content(Word object) {
    struct ViewState *container=view_state(object);if(!container->view)return;struct NavigationState *state=navigation_state(object);if(state->active || state->updating || state->appearance_phase || state->coordinator)return;state->updating=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=navigation_abort,.unwind_state=state};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    Word top=navigation_top(object),previous=state->displayed,view=top ? controller_view(top) : 0;
    unsigned animated=state->pending_animated;state->pending_animated=0;
    int visible=container->appeared && previous!=top;
    if(visible)state->coordinator=transition_create(object,previous,top,container->view,animated,0);
    if(top && previous!=top)navigation_delegate_show(object,top,animated,0);
    if(navigation_top(object)!=top)stop("Reentrant navigation stack change","UINavigationController");
    if(visible){navigation_appearance(previous,"viewWillDisappear:",animated);navigation_appearance(top,"viewWillAppear:",animated);}
    if(visible && animated){navigation_start_programmatic(state,previous,top,view);goto updating_done;}
    if(previous && previous!=top && view_state(previous)->view)view_remove(view_state(previous)->view);
    if(view){if(view_state(view)->parent!=container->view)view_add(container->view,"Navigation content",view);struct GuestRect bounds=view_state(container->view)->bounds;view_set_frame(view,"Navigation content",bounds);view_state(top)->owner_window=container->owner_window;}
    ui_navigation_bar_attach(object);
    if(visible){if(previous)view_state(previous)->appeared=0;if(top)view_state(top)->appeared=1;navigation_appearance(previous,"viewDidDisappear:",animated);navigation_appearance(top,"viewDidAppear:",animated);}
    if(top && previous!=top)navigation_delegate_show(object,top,animated,1);
    navigation_set_displayed(state,top);state->bound_view=container->view;
    navigation_context_finish(state,1);
    {Word old=state->previous_stack;state->previous_stack=0;metal_object_release(old);}
    }
updating_done:
    active_guest_call_boundary=call.previous;state->updating=0;if(failed){navigation_abort(state);propagate_guest_failure();}
}
static void navigation_update_content_animated(Word object,Word animated) { navigation_state(object)->pending_animated=animated!=0;navigation_update_content(object); }
/* Retain the same child through each will/did pair; defer reentrant stack changes. */
static void navigation_container_appearance(Word object,const char *selector,unsigned char animated) {
    struct NavigationState *state=navigation_state(object);struct ViewState *container=view_state(object);
    unsigned appearing=!strcmp(selector,"viewWillAppear:") || !strcmp(selector,"viewDidAppear:"),phase=appearing ? 1 : 2;
    int will=!strncmp(selector,"viewWill",8);
    if(state->appearance_delivering)return;
    if(will){
        if(state->appearance_phase==phase)return;
        if(state->appearance_phase)stop("Overlapping navigation appearance transitions",selector);
        if(appearing)controller_view(object);
        navigation_update_content(object);
        Word child=state->displayed;
        if(child && view_state(child)->appeared==appearing)return;
        state->appearance_child=dictionary_reference(child,"retain");state->appearance_phase=phase;
    } else {
        if(!state->appearance_phase)return;
        if(state->appearance_phase!=phase)stop("Mismatched navigation appearance transition",selector);
    }
    Word child=state->appearance_child;state->appearance_delivering=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
        if(child){
            view_state(child)->owner_window=container->owner_window;
            if(will && appearing)ui_table_controller_appear(child);
            if(!will)view_state(child)->appeared=appearing;
        }
        if(!will)container->appeared=appearing;
        navigation_appearance(child,selector,animated);
    }
    active_guest_call_boundary=call.previous;state->appearance_delivering=0;
    if(!will || failed){state->appearance_child=0;state->appearance_phase=0;dictionary_reference(child,"release");}
    if(failed)propagate_guest_failure();
    if(!will)navigation_update_content(object);
}
static Word navigation_driver_should_begin(Word object,const char *selector,Word gesture) {
    struct NavigationState *state=(void *)((struct HostObject *)object)->content[0];struct Sequence *children=(void *)view_state(state->object)->children;
    struct GestureState *g=gesture_state(gesture);struct GuestPoint translation=gesture_vector(gesture,"translationInView:",g->view);
    return !state->active && !state->updating && !state->appearance_phase && children->count>1 && !view_state(state->object)->presented && translation.x>0 && fabs(translation.x)>fabs(translation.y);
}
static void navigation_transition_finish(struct NavigationState *state,int complete) {
    Word from=state->from,to=state->to,from_view=state->from_view,to_view=state->to_view;
    transition_decide(state->coordinator,complete);
    if(!complete){navigation_callback(to,"viewWillDisappear:");navigation_callback(from,"viewWillAppear:");}
    view_set_frame(from_view,"Navigation transition",state->from_frame);view_set_frame(to_view,"Navigation transition",state->to_frame);
    if(complete){view_remove(from_view);navigation_pop(state->object,"Interactive navigation",0);view_state(from)->appeared=0;view_state(to)->appeared=1;navigation_callback(from,"viewDidDisappear:");navigation_callback(to,"viewDidAppear:");navigation_set_displayed(state,to);}
    else{view_remove(to_view);navigation_callback(to,"viewDidDisappear:");navigation_callback(from,"viewDidAppear:");}
    state->active=0;state->from=state->to=state->from_view=state->to_view=0;state->progress=0;state->pending_animated=0;state->updating=1;
    navigation_delegate_show(state->object,complete ? to : from,1,1);
    navigation_context_finish(state,complete);
    state->updating=0;navigation_update_content(state->object);
}
static void navigation_interactive_complete(struct TransitionContext *context,int complete) { navigation_transition_finish(navigation_state(context->owner),complete); }
static void navigation_driver_handle(Word object,const char *selector,Word gesture) {
    struct NavigationState *state=(void *)((struct HostObject *)object)->content[0];struct GestureState *g=gesture_state(gesture);Word container=controller_view(state->object);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    if(g->state==1){
        if(!navigation_driver_should_begin(object,selector,gesture))goto done;struct Sequence *children=(void *)view_state(state->object)->children;
        state->from=children->items[children->count-1];state->to=children->items[children->count-2];state->from_view=controller_view(state->from);state->to_view=controller_view(state->to);
        state->from_frame=view_state(state->from_view)->frame;state->to_frame=view_state(state->to_view)->frame;state->active=1;
        state->coordinator=transition_create(state->object,state->from,state->to,container,1,1);
        struct TransitionContext *context=(void *)state->coordinator;context->apply=navigation_transition_apply;context->complete=navigation_interactive_complete;context->abort=navigation_context_abort;context->to_final=view_state(container)->bounds;state->popping=1;
        navigation_delegate_show(state->object,state->to,1,0);
        navigation_callback(state->from,"viewWillDisappear:");navigation_callback(state->to,"viewWillAppear:");view_add(container,selector,state->to_view);view_add(container,selector,state->from_view);
    }
    if(!state->active)goto done;double width=view_state(container)->bounds.width;if(width<=0){navigation_transition_finish(state,0);goto done;}
    struct GuestPoint movement=gesture_vector(gesture,"translationInView:",container),velocity=gesture_vector(gesture,"velocityInView:",container);
    state->progress=fmax(0,fmin(1,movement.x/width));struct GuestRect front=view_state(container)->bounds,back=front;front.x+=state->progress*width;back.x-=(1-state->progress)*width*.3;
    if(state->coordinator)((struct TransitionContext *)state->coordinator)->progress=state->progress;
    view_set_frame(state->from_view,selector,front);view_set_frame(state->to_view,selector,back);
    if(g->state==3)transition_settle((void *)state->coordinator,state->progress>=.5 || (state->progress>0 && velocity.x>300));else if(g->state==4 || g->state==5)transition_settle((void *)state->coordinator,0);
    }
done:
    active_guest_call_boundary=call.previous;if(failed){navigation_abort(state);propagate_guest_failure();}
}
static void navigation_bind_view(Word object,Word view) {
    struct NavigationState *state=navigation_state(object);
    if(!view){state->bound_view=0;if(state->recognizer){struct GestureState *gesture=gesture_state(state->recognizer);if(gesture->view)view_remove_gesture(gesture->view,"Navigation view replacement",state->recognizer);}return;}
    if(!state->recognizer){state->driver=navigation_driver_object(object);
        state->recognizer=host_allocate(external_class("_OBJC_CLASS_$_UIScreenEdgePanGestureRecognizer"));gesture_init(state->recognizer,"Navigation gesture",state->driver,"handleNavigationTransition:");struct GestureState *gesture=gesture_state(state->recognizer);store_weak(&gesture->delegate,state->driver);gesture->edges=2;gesture->maximum=1;}
    view_add_gesture(view,"Navigation gesture",state->recognizer);
}
static void navigation_view_ready(Word object,Word view) {
    navigation_bind_view(object,view);
    if(navigation_state(object)->bound_view!=view)navigation_update_content(object);
}
static Word navigation_interactive_pop(Word object,const char *selector) {
    Word view=controller_view(object);navigation_bind_view(object,view);return navigation_state(object)->recognizer;
}
static Method navigation_driver_method(Word object,const char *selector) {
    if(read_word(object)!=external_class("_OBJC_CLASS_$_I2ANavigationTransition"))return NULL;
    if(!strcmp(selector,"gestureRecognizerShouldBegin:"))return (Method)navigation_driver_should_begin;
    if(!strcmp(selector,"handleNavigationTransition:"))return (Method)navigation_driver_handle;
    if(!strcmp(selector,"navigationBackPressed:"))return (Method)navigation_driver_back;
    return NULL;
}
