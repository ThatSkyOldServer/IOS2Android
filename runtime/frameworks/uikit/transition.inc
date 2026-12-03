struct TransitionBlock { Word block;struct TransitionBlock *next; };
struct TransitionContext {
    Word isa,owner,from,to,container,from_view,to_view;
    unsigned animated,initially_interactive,interactive,cancelled,decided,finished,completing,dispatching;
    double progress,duration,start_time,start_progress,end_progress,settle_duration;
    Word animator,interactive_driver,progress_animator;
    struct GuestRect from_initial,to_initial,from_final,to_final;
    void (*apply)(struct TransitionContext *,double);
    void (*complete)(struct TransitionContext *,int);
    void (*abort)(Word);
    unsigned timer;
    struct TransitionBlock *completion,*interaction;
};
static void transition_blocks_release(struct TransitionBlock *block) {
    while(block){struct TransitionBlock *next=block->next;_Block_release((void *)block->block);free(block);block=next;}
}
static void transition_destroy(Word object) {
    struct TransitionContext *context=(void *)object;transition_blocks_release(context->completion);transition_blocks_release(context->interaction);
    Word objects[]={context->owner,context->from,context->to,context->container,context->from_view,context->to_view,context->animator,context->interactive_driver,context->progress_animator};
    for(size_t i=0;i<COUNT(objects);++i)metal_object_release(objects[i]);free(context);
}
static Word transition_create(Word owner,Word from,Word to,Word container,unsigned animated,unsigned interactive) {
    struct TransitionContext *context=calloc(1,sizeof(*context));if(!context)stop("Allocation failed","Transition coordinator");
    context->isa=external_class("_OBJC_CLASS_$_I2ATransitionCoordinator");context->owner=metal_object_retain(owner);context->from=metal_object_retain(from);context->to=metal_object_retain(to);context->container=metal_object_retain(container);
    context->from_view=from ? metal_object_retain(controller_view(from)) : 0;context->to_view=to ? metal_object_retain(controller_view(to)) : 0;
    context->animated=animated;context->initially_interactive=context->interactive=interactive;allocation_lifetime_init((Word)context,transition_destroy,0);
    context->duration=animated ? .3 : 0;context->from_initial=context->from_view ? view_state(context->from_view)->frame : (struct GuestRect){0};context->to_initial=context->to_view ? view_state(context->to_view)->frame : (struct GuestRect){0};context->from_final=context->from_initial;context->to_final=context->to_initial;
    view_state(owner)->transition_coordinator=(Word)context;if(from)view_state(from)->transition_coordinator=(Word)context;if(to)view_state(to)->transition_coordinator=(Word)context;return (Word)context;
}
static void transition_detach(struct TransitionContext *context) {
    Word objects[]={context->owner,context->from,context->to};for(size_t i=0;i<COUNT(objects);++i)if(objects[i] && view_state(objects[i])->transition_coordinator==(Word)context)view_state(objects[i])->transition_coordinator=0;
}
static void transition_abandon(Word object) { if(!object)return;struct TransitionContext *context=(void *)object;if(context->finished)return;context->finished=1;context->interactive=0;context->cancelled=1;++context->timer;transition_detach(context);metal_object_release(object); }
struct TransitionDelivery { Word context;struct TransitionBlock *blocks; };
static void transition_delivery_release(void *pointer) { struct TransitionDelivery *delivery=pointer;transition_blocks_release(delivery->blocks);metal_object_release(delivery->context); }
static void transition_deliver(struct TransitionContext *context,struct TransitionBlock **slot) {
    struct TransitionDelivery delivery={metal_object_retain((Word)context),*slot};*slot=NULL;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=transition_delivery_release,.unwind_state=&delivery};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);if(!failed)for(struct TransitionBlock *entry=delivery.blocks;entry;entry=entry->next)((void (*)(Word,Word))read_word(entry->block+16))(entry->block,(Word)context);
    active_guest_call_boundary=call.previous;transition_delivery_release(&delivery);if(failed)propagate_guest_failure();
}
static void transition_decide(Word object,int complete) {
    if(!object)return;struct TransitionContext *context=(void *)object;if(context->decided)return;
    context->decided=1;context->cancelled=!complete;context->interactive=0;transition_deliver(context,&context->interaction);
}
static void transition_finish(Word object,int complete) {
    if(!object)return;struct TransitionContext *context=(void *)object;if(context->finished || context->completing)return;context->completing=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){transition_decide(object,complete);if(complete)context->progress=1;transition_deliver(context,&context->completion);}
    active_guest_call_boundary=call.previous;context->finished=1;context->completing=0;transition_detach(context);metal_object_release(object);if(failed)propagate_guest_failure();
}
static void transition_append(struct TransitionBlock **slot,Word block,const char *selector) {
    if(!block)return;if(!runtime_block(block))stop("Invalid transition block",selector);
    struct TransitionBlock *entry=calloc(1,sizeof(*entry));if(!entry)stop("Allocation failed",selector);entry->block=(Word)_Block_copy((void *)block);
    while(*slot)slot=&(*slot)->next;*slot=entry;
}
static Word transition_animate(Word object,const char *selector,Word animation,Word completion) {
    struct TransitionContext *context=(void *)object;if(context->finished || context->completing)return 0;
    transition_append(&context->completion,completion,selector);
    if(animation){if(!runtime_block(animation))stop("Invalid transition animation",selector);((void (*)(Word,Word))read_word(animation+16))(animation,object);}return 1;
}
static Word transition_animate_view(Word object,const char *selector,Word view,Word animation,Word completion) { return transition_animate(object,selector,animation,completion); }
static void transition_interaction(Word object,const char *selector,Word block) {
    struct TransitionContext *context=(void *)object;if(context->finished || context->decided || !context->initially_interactive)return;transition_append(&context->interaction,block,selector);
}
static Word transition_property(struct TransitionContext *context,const char *selector) {
    if(!strcmp(selector,"containerView"))return context->container;if(!strcmp(selector,"isAnimated"))return context->animated;
    if(!strcmp(selector,"isInteractive"))return context->interactive;if(!strcmp(selector,"initiallyInteractive"))return context->initially_interactive;
    if(!strcmp(selector,"isCancelled") || !strcmp(selector,"transitionWasCancelled"))return context->cancelled;if(!strcmp(selector,"isInterruptible"))return context->interactive;
    if(!strcmp(selector,"presentationStyle"))return (Word)-1;return 0;
}
static double transition_metric(struct TransitionContext *context,const char *selector) { return !strcmp(selector,"percentComplete") ? context->progress : !strcmp(selector,"transitionDuration") ? context->duration : 1; }
static struct GuestAffine transition_transform(void) { return (struct GuestAffine){1,0,0,1,0,0}; }
static Word transition_object(struct TransitionContext *context,const char *selector,Word key) {
    const char *name=string_bytes(key,selector);int view=!strcmp(selector,"viewForKey:");
    if(!strcmp(name,view ? "UITransitionContextFromViewKey" : "UITransitionContextFromViewControllerKey"))return view ? context->from_view : context->from;
    if(!strcmp(name,view ? "UITransitionContextToViewKey" : "UITransitionContextToViewControllerKey"))return view ? context->to_view : context->to;return 0;
}
static Word controller_transition_coordinator(Word object) {
    for(unsigned depth=0;object && depth<128;++depth){struct ViewState *state=view_state(object);if(state->transition_coordinator)return state->transition_coordinator;object=state->parent;}return 0;
}
struct TransitionTick { Word object;unsigned generation; };
static void transition_failure_release(void *pointer) { struct TransitionContext *context=pointer;if(context->abort)context->abort(context->owner);metal_object_release((Word)context); }
static void transition_apply_progress(struct TransitionContext *context) { if(context->progress_animator){Method setter=find_implementation(context->progress_animator,"setFractionComplete:");if(!setter)stop("Interactive animator has no fraction control","UIViewController");((void (*)(Word,const char *,double))setter)(context->progress_animator,"setFractionComplete:",context->progress);}else if(context->apply)context->apply(context,context->progress); }
static void transition_tick(void *);
static void transition_schedule(struct TransitionContext *context) {
    struct TransitionTick *tick=malloc(sizeof(*tick));if(!tick)stop("Allocation failed","Transition clock");*tick=(struct TransitionTick){metal_object_retain((Word)context),context->timer};
    uint64_t (*deadline)(uint64_t,int64_t)=dispatch_export("dispatch_time");void (*after)(uint64_t,void *,void *,void (*)(void *))=dispatch_export("dispatch_after_f");
    if(!deadline || !after){metal_object_release(tick->object);free(tick);stop("Transition clock unavailable","dispatch_after_f");}
    after(deadline(0,16666667),dispatch_export("_dispatch_main_q"),tick,transition_tick);
}
static void transition_complete(Word object,const char *selector,unsigned char finished) {
    struct TransitionContext *context=(void *)object;if(context->finished || context->completing || context->dispatching)return;++context->timer;context->dispatching=1;metal_object_retain(object);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=transition_failure_release,.unwind_state=context};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){transition_decide(object,finished!=0);if(context->progress_animator){Method stop_animation=find_implementation(context->progress_animator,"stopAnimation:"),end_animation=find_implementation(context->progress_animator,"finishAnimationAtPosition:");if(stop_animation)stop_animation(context->progress_animator,"stopAnimation:",0,0,0,0);if(end_animation)end_animation(context->progress_animator,"finishAnimationAtPosition:",finished ? 0 : 1,0,0,0);}if(context->complete)context->complete(context,finished!=0);else transition_finish(object,finished!=0);}
    active_guest_call_boundary=call.previous;context->dispatching=0;if(failed)transition_failure_release(context);else metal_object_release(object);if(failed)propagate_guest_failure();
}
static void transition_tick(void *pointer) {
    struct TransitionTick tick=*(struct TransitionTick *)pointer;free(pointer);struct TransitionContext *context=(void *)tick.object;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=transition_failure_release,.unwind_state=context};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && !context->finished && tick.generation==context->timer){double t=context->settle_duration>0 ? (ui_animation_now()-context->start_time)/context->settle_duration : 1;t=fmax(0,fmin(1,t));double curve=t*t*(3-2*t);context->progress=context->start_progress+(context->end_progress-context->start_progress)*curve;
        transition_apply_progress(context);if(t>=1)transition_complete(tick.object,"completeTransition:",context->end_progress==1);else transition_schedule(context);}
    active_guest_call_boundary=call.previous;if(failed)transition_failure_release(context);else metal_object_release(tick.object);if(failed)propagate_guest_failure();
}
static void transition_settle(struct TransitionContext *context,int finish) {
    if(context->finished || context->completing || context->dispatching)return;metal_object_retain((Word)context);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=context};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){transition_decide((Word)context,finish);if(!context->finished){context->start_progress=context->progress;context->end_progress=finish ? 1 : 0;context->start_time=ui_animation_now();context->settle_duration=context->duration*fabs(context->end_progress-context->progress);++context->timer;
    if(context->settle_duration<=0){context->progress=context->end_progress;transition_apply_progress(context);transition_complete((Word)context,"completeTransition:",finish);}else transition_schedule(context);}}
    active_guest_call_boundary=call.previous;metal_object_release((Word)context);if(failed)propagate_guest_failure();
}
static void transition_update(Word object,const char *selector,double percent) {
    if(!isfinite(percent))stop("Invalid transition progress",selector);struct TransitionContext *context=(void *)object;if(!context->interactive || context->decided)return;context->progress=fmax(0,fmin(1,percent));transition_apply_progress(context);
}
static void transition_interactive_finish(Word object,const char *selector) { transition_settle((void *)object,!strcmp(selector,"finishInteractiveTransition")); }
static struct GuestRect transition_frame(struct TransitionContext *context,const char *selector,Word controller) { int initial=!strcmp(selector,"initialFrameForViewController:");return controller==context->from ? (initial ? context->from_initial : context->from_final) : controller==context->to ? (initial ? context->to_initial : context->to_final) : (struct GuestRect){0}; }
static Word percent_transition_init(Word object) { return object; }
static void percent_transition_start(Word object,const char *selector,Word context_object) {
    if(!context_object || read_word(context_object)!=external_class("_OBJC_CLASS_$_I2ATransitionCoordinator"))stop("Invalid transition context",selector);store_weak(&view_state(object)->transition_coordinator,context_object);
    struct TransitionContext *context=(void *)context_object;if(context->animator){Method factory=find_implementation(context->animator,"interruptibleAnimatorForTransition:");if(!factory)stop("Percent-driven custom transition requires an interruptible animator",selector);context->progress_animator=metal_object_retain(factory(context->animator,"interruptibleAnimatorForTransition:",context_object,0,0,0));
        Method start=context->progress_animator ? find_implementation(context->progress_animator,"startAnimation") : NULL,pause=context->progress_animator ? find_implementation(context->progress_animator,"pauseAnimation") : NULL;if(!start || !pause)stop("Invalid interruptible animator",selector);start(context->progress_animator,"startAnimation",0,0,0,0);if(!context->finished)pause(context->progress_animator,"pauseAnimation",0,0,0,0);}
}
static void percent_transition_update(Word object,const char *selector,double percent) { Word context=load_weak_retained(&view_state(object)->transition_coordinator);if(context){transition_update(context,selector,percent);metal_object_release(context);} }
static void percent_transition_finish(Word object,const char *selector) { Word context=load_weak_retained(&view_state(object)->transition_coordinator);if(context){transition_settle((void *)context,!strcmp(selector,"finishInteractiveTransition"));metal_object_release(context);} }
static double percent_transition_progress(Word object) { Word context=load_weak_retained(&view_state(object)->transition_coordinator);double progress=context ? ((struct TransitionContext *)context)->progress : 0;metal_object_release(context);return progress; }
static Method transition_method(Word object,const char *selector) {
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController")) && !strcmp(selector,"transitionCoordinator"))return (Method)controller_transition_coordinator;
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIPercentDrivenInteractiveTransition"))){
        if(!strcmp(selector,"init"))return (Method)percent_transition_init;if(!strcmp(selector,"startInteractiveTransition:"))return (Method)percent_transition_start;if(!strcmp(selector,"updateInteractiveTransition:"))return (Method)percent_transition_update;
        if(!strcmp(selector,"finishInteractiveTransition") || !strcmp(selector,"cancelInteractiveTransition"))return (Method)percent_transition_finish;if(!strcmp(selector,"percentComplete"))return (Method)percent_transition_progress;return NULL;}
    if(read_word(object)!=external_class("_OBJC_CLASS_$_I2ATransitionCoordinator"))return NULL;
    if(!strcmp(selector,"completeTransition:"))return (Method)transition_complete;
    if(!strcmp(selector,"updateInteractiveTransition:"))return (Method)transition_update;
    if(!strcmp(selector,"finishInteractiveTransition") || !strcmp(selector,"cancelInteractiveTransition"))return (Method)transition_interactive_finish;
    if(!strcmp(selector,"initialFrameForViewController:") || !strcmp(selector,"finalFrameForViewController:"))return (Method)transition_frame;
    if(!strcmp(selector,"transitionWasCancelled"))return (Method)transition_property;
    if(!strcmp(selector,"animateAlongsideTransition:completion:"))return (Method)transition_animate;
    if(!strcmp(selector,"animateAlongsideTransitionInView:animation:completion:"))return (Method)transition_animate_view;
    if(!strcmp(selector,"notifyWhenInteractionChangesUsingBlock:") || !strcmp(selector,"notifyWhenInteractionEndsUsingBlock:"))return (Method)transition_interaction;
    if(!strcmp(selector,"containerView") || !strcmp(selector,"isAnimated") || !strcmp(selector,"isInteractive") || !strcmp(selector,"initiallyInteractive") || !strcmp(selector,"isCancelled") || !strcmp(selector,"isInterruptible") || !strcmp(selector,"presentationStyle") || !strcmp(selector,"completionCurve"))return (Method)transition_property;
    if(!strcmp(selector,"percentComplete") || !strcmp(selector,"transitionDuration") || !strcmp(selector,"completionVelocity"))return (Method)transition_metric;
    if(!strcmp(selector,"targetTransform"))return (Method)transition_transform;
    if(!strcmp(selector,"viewForKey:") || !strcmp(selector,"viewControllerForKey:"))return (Method)transition_object;return NULL;
}
