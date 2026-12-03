struct AnimatorGeometry { Word object;struct GuestRect before_frame,before_bounds,after_frame,after_bounds;double before_alpha,after_alpha;struct GuestTransform3D before_transform,after_transform;struct AnimatorGeometry *next; };
struct PropertyAnimator { Word isa,animations,completions;struct AnimatorGeometry *geometry;double duration,fraction,start,start_fraction,duration_factor;unsigned state,running,reversed,generation,curve,prepared,preparing; };
static void animator_blocks_release(void *pointer) { struct Sequence *blocks=pointer;for(size_t i=0;blocks && i<blocks->count;++i)_Block_release((void *)blocks->items[i]);sequence_destroy(blocks); }
struct AnimatorModel { Word object;struct GuestRect frame,bounds;double alpha;struct GuestTransform3D transform; };
struct AnimatorSubmission { struct AnimatorModel *models;size_t count; };
static void animator_release_hold(Word *object) { metal_object_release(*object); }
#define ANIMATOR_HOLD(object) \
    Word animator_held __attribute__((cleanup(animator_release_hold)))=metal_object_retain(object); \
    GUEST_CALL_BOUNDARY(animator_hold_call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&animator_hold_call; \
    if(setjmp(animator_hold_call.environment)){active_guest_call_boundary=animator_hold_call.previous;metal_object_release(animator_held);animator_held=0;propagate_guest_failure();}
static void animator_submission_restore(void *pointer) { struct AnimatorSubmission *s=pointer;for(size_t i=0;i<s->count;++i){struct AnimatorModel *m=s->models+i;struct ViewState *v=view_state(m->object);v->frame=m->frame;v->bounds=m->bounds;v->alpha=m->alpha;struct LayerState *layer=view_backing_state(m->object);if(layer)layer->transform=m->transform;}free(s->models);s->models=NULL;s->count=0; }
static void property_animator_destroy(Word object) { struct PropertyAnimator *a=(void *)object;struct Sequence *blocks=(void *)a->animations,*completions=(void *)a->completions;for(size_t i=0;blocks && i<blocks->count;++i)_Block_release((void *)blocks->items[i]);for(size_t i=0;completions && i<completions->count;++i)_Block_release((void *)completions->items[i]);sequence_destroy(blocks);sequence_destroy(completions);while(a->geometry){struct AnimatorGeometry *next=a->geometry->next;metal_object_release(a->geometry->object);free(a->geometry);a->geometry=next;}free(a); }
static Word property_animator_allocate(Word cls) { struct PropertyAnimator *a=calloc(1,sizeof(*a));if(!a)stop("Allocation failed","UIViewPropertyAnimator");a->isa=cls;a->duration_factor=1;allocation_lifetime_init((Word)a,property_animator_destroy,MANAGED_WEAK|MANAGED_ASSOCIATIONS);return (Word)a; }
static void property_animator_add(Word object,const char *selector,Word block) { if(!block || !runtime_block(block))stop("Invalid animator block",selector);struct PropertyAnimator *a=(void *)object;Word *slot=!strcmp(selector,"addCompletion:") ? &a->completions : &a->animations;if((a->prepared || a->preparing) && slot==&a->animations)stop("Adding animations after preparation is unavailable",selector);if(!*slot)*slot=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));struct Sequence *array=(void *)*slot;array->owns_items=0;sequence_reserve(array,array->count+1,selector);array->items[array->count++]=(Word)_Block_copy((void *)block); }
static Word property_animator_init(Word object,const char *selector,double duration,Word curve,Word block) { if(!isfinite(duration) || duration<0 || curve>3)stop("Invalid property animator timing",selector);struct PropertyAnimator *a=(void *)object;a->duration=duration;a->curve=curve;if(block)property_animator_add(object,"addAnimations:",block);return object; }
struct AnimatorPreparation { struct PropertyAnimator *animator;struct ViewAnimation *previous;unsigned enabled;Word blocks; };
static void animator_prepare_restore(void *pointer) {
    struct AnimatorPreparation *saved=pointer;struct PropertyAnimator *a=saved->animator;view_animation=saved->previous;view_animations_enabled=saved->enabled;
    while(a->geometry){struct AnimatorGeometry *g=a->geometry;a->geometry=g->next;struct ViewState *v=view_state(g->object);v->frame=g->before_frame;v->bounds=g->before_bounds;v->alpha=g->before_alpha;struct LayerState *layer=view_backing_state(g->object);if(layer)layer->transform=g->before_transform;metal_object_release(g->object);free(g);}
    a->preparing=0;metal_object_release(saved->blocks);metal_object_release((Word)a);
}
static void property_animator_prepare(struct PropertyAnimator *a) {
    if(a->prepared)return;if(a->preparing)stop("Reentrant animation preparation","UIViewPropertyAnimator");a->preparing=1;
    struct AnimatorPreparation saved={a,view_animation,view_animations_enabled,0};metal_object_retain((Word)a);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=animator_prepare_restore,.unwind_state=&saved};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    for(struct ViewState *v=view_states;v;v=v->next)if(class_inherits(read_word(v->object),external_class("_OBJC_CLASS_$_UIView"))){struct AnimatorGeometry *g=calloc(1,sizeof(*g));if(!g)stop("Allocation failed","Animator geometry");g->object=metal_object_retain(v->object);g->before_frame=v->frame;g->before_bounds=v->bounds;g->before_alpha=v->alpha;g->before_transform=view_backing_state(v->object) ? view_backing_state(v->object)->transform : transform3d_identity;g->next=a->geometry;a->geometry=g;}
    struct Sequence *blocks=(void *)a->animations;view_animation=NULL;view_animations_enabled=0;
    for(size_t i=0;blocks && i<blocks->count;++i)((void (*)(Word))read_word(blocks->items[i]+16))(blocks->items[i]);
    struct AnimatorGeometry **slot=&a->geometry;while(*slot){struct AnimatorGeometry *g=*slot;struct ViewState *v=view_state(g->object);g->after_frame=v->frame;g->after_bounds=v->bounds;g->after_alpha=v->alpha;g->after_transform=view_backing_state(g->object) ? view_backing_state(g->object)->transform : transform3d_identity;
        if(!memcmp(&g->before_frame,&g->after_frame,sizeof(g->before_frame)) && !memcmp(&g->before_bounds,&g->after_bounds,sizeof(g->before_bounds)) && g->before_alpha==g->after_alpha && !memcmp(&g->before_transform,&g->after_transform,sizeof(g->before_transform))){*slot=g->next;metal_object_release(g->object);free(g);}else slot=&g->next;}
    a->prepared=1;}
    active_guest_call_boundary=call.previous;if(failed){animator_prepare_restore(&saved);propagate_guest_failure();}view_animation=saved.previous;view_animations_enabled=saved.enabled;a->preparing=0;metal_object_release((Word)a);
}
static double animator_lerp(double a,double b,double t){return a+(b-a)*t;}
static void property_animator_apply(struct PropertyAnimator *a,double progress,int publish_model) {
    struct AnimatorSubmission submission={0};for(struct AnimatorGeometry *g=a->geometry;g;g=g->next)++submission.count;
    submission.models=calloc(submission.count ? submission.count : 1,sizeof(*submission.models));if(!submission.models)stop("Allocation failed","Animator presentation");size_t index=0;
    for(struct AnimatorGeometry *g=a->geometry;g;g=g->next){struct ViewState *v=view_state(g->object);struct LayerState *layer=view_backing_state(g->object);submission.models[index++]=(struct AnimatorModel){g->object,v->frame,v->bounds,v->alpha,layer ? layer->transform : transform3d_identity};}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=animator_submission_restore,.unwind_state=&submission};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    double t=a->curve==3 ? progress : a->curve==1 ? progress*progress : a->curve==2 ? 1-(1-progress)*(1-progress) : progress*progress*(3-2*progress);
    for(struct AnimatorGeometry *g=a->geometry;g;g=g->next){struct ViewState *v=view_state(g->object);struct LayerState *layer=view_backing_state(g->object);double *frame=(void *)&v->frame,*bounds=(void *)&v->bounds;
        for(unsigned i=0;i<4;++i){frame[i]=animator_lerp(((double *)&g->before_frame)[i],((double *)&g->after_frame)[i],t);bounds[i]=animator_lerp(((double *)&g->before_bounds)[i],((double *)&g->after_bounds)[i],t);}v->alpha=animator_lerp(g->before_alpha,g->after_alpha,t);
        if(layer)for(unsigned i=0;i<16;++i)layer->transform.m[i]=animator_lerp(g->before_transform.m[i],g->after_transform.m[i],t);
    }
    for(struct AnimatorGeometry *g=a->geometry;g;g=g->next)view_sync_subtree(g->object);
    }
    active_guest_call_boundary=call.previous;if(!publish_model || failed)animator_submission_restore(&submission);else free(submission.models);if(failed)propagate_guest_failure();
}
static void property_animator_finish(Word object,const char *selector,Word position) {
    ANIMATOR_HOLD(object);
    if(position>2)stop("Invalid animator finishing position",selector);struct PropertyAnimator *a=(void *)object;if(a->state!=2)stop("Animator must be stopped before finishing",selector);
    a->fraction=position==0 ? 1 : position==1 ? 0 : a->fraction;property_animator_apply(a,a->fraction,1);a->state=0;a->running=0;++a->generation;
    Word callbacks=a->completions;a->completions=0;struct Sequence *list=(void *)callbacks;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=animator_blocks_release,.unwind_state=list};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)for(size_t i=0;list && i<list->count;++i){Word block=list->items[i];((void (*)(Word,Word))read_word(block+16))(block,position);}
    active_guest_call_boundary=call.previous;animator_blocks_release(list);if(failed)propagate_guest_failure();
}
struct PropertyAnimatorTick { Word object;unsigned generation; };
static void property_animator_tick(void *);
static void property_animator_schedule(struct PropertyAnimator *a,double delay) { struct PropertyAnimatorTick *tick=malloc(sizeof(*tick));if(!tick)stop("Allocation failed","Property animator clock");*tick=(struct PropertyAnimatorTick){metal_object_retain((Word)a),a->generation};uint64_t (*deadline)(uint64_t,int64_t)=dispatch_export("dispatch_time");void (*after)(uint64_t,void *,void *,void (*)(void *))=dispatch_export("dispatch_after_f");after(deadline(0,(int64_t)(delay*1e9)),dispatch_export("_dispatch_main_q"),tick,property_animator_tick); }
static void property_animator_tick(void *pointer) { struct PropertyAnimatorTick tick=*(struct PropertyAnimatorTick *)pointer;free(pointer);struct PropertyAnimator *a=(void *)tick.object;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=a};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && a->running && a->generation==tick.generation){double elapsed=ui_animation_now()-a->start;if(elapsed>=0){double distance=a->reversed ? a->start_fraction : 1-a->start_fraction;double duration=a->duration*a->duration_factor*distance;double t=duration>0 ? fmin(1,elapsed/duration) : 1;a->fraction=a->start_fraction+(a->reversed ? -distance : distance)*t;property_animator_apply(a,a->fraction,0);if(t>=1){a->state=2;a->running=0;property_animator_finish(tick.object,"finishAnimationAtPosition:",a->reversed ? 1 : 0);}else property_animator_schedule(a,1.0/60);}else property_animator_schedule(a,fmin(-elapsed,1.0/60));}
    active_guest_call_boundary=call.previous;metal_object_release(tick.object);if(failed)propagate_guest_failure();
}
static void property_animator_start_delay(Word object,const char *selector,double delay) { ANIMATOR_HOLD(object);struct PropertyAnimator *a=(void *)object;if(!isfinite(delay) || delay<0 || a->state==2)stop("Invalid animator start",selector);if(a->running)return;property_animator_prepare(a);a->state=1;a->running=1;a->start=ui_animation_now()+delay;a->start_fraction=a->fraction;++a->generation;property_animator_apply(a,a->fraction,0);property_animator_schedule(a,delay); }
static void property_animator_start(Word object,const char *selector) { property_animator_start_delay(object,selector,0); }
static void property_animator_pause(Word object,const char *selector) { ANIMATOR_HOLD(object);struct PropertyAnimator *a=(void *)object;if(!a->prepared){property_animator_prepare(a);a->state=1;}a->running=0;++a->generation;property_animator_apply(a,a->fraction,0); }
static void property_animator_stop(Word object,const char *selector,unsigned char without) { ANIMATOR_HOLD(object);struct PropertyAnimator *a=(void *)object;property_animator_pause(object,selector);a->state=without ? 0 : 2;if(without){property_animator_apply(a,a->fraction,1);} }
static void property_animator_continue(Word object,const char *selector,Word timing,double factor) { if(timing || !isfinite(factor) || factor<0)stop("Unsupported continuation timing parameters",selector);struct PropertyAnimator *a=(void *)object;a->duration_factor=factor>0 ? factor : 1;property_animator_start(object,selector); }
static double property_animator_metric(Word object,const char *selector) { struct PropertyAnimator *a=(void *)object;return !strcmp(selector,"duration") ? a->duration : a->fraction; }
static void property_animator_fraction(Word object,const char *selector,double fraction) { ANIMATOR_HOLD(object);if(!isfinite(fraction))stop("Invalid animator fraction",selector);struct PropertyAnimator *a=(void *)object;property_animator_prepare(a);a->fraction=fmax(0,fmin(1,fraction));a->start_fraction=a->fraction;a->start=ui_animation_now();property_animator_apply(a,a->fraction,0); }
static Word property_animator_property(Word object,const char *selector) { struct PropertyAnimator *a=(void *)object;return !strcmp(selector,"state") ? a->state : !strcmp(selector,"isRunning") ? a->running : a->reversed; }
static void property_animator_reverse(Word object,const char *selector,Word reverse) { struct PropertyAnimator *a=(void *)object;a->reversed=reverse!=0;a->start_fraction=a->fraction;a->start=ui_animation_now(); }
static Method property_animator_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver || class_receiver || strcmp(receiver,"_OBJC_CLASS_$_UIViewPropertyAnimator"))return NULL;
    if(!strcmp(selector,"initWithDuration:curve:animations:"))return (Method)property_animator_init;if(!strcmp(selector,"addAnimations:") || !strcmp(selector,"addCompletion:"))return (Method)property_animator_add;
    if(!strcmp(selector,"startAnimation"))return (Method)property_animator_start;if(!strcmp(selector,"startAnimationAfterDelay:"))return (Method)property_animator_start_delay;if(!strcmp(selector,"pauseAnimation"))return (Method)property_animator_pause;if(!strcmp(selector,"stopAnimation:"))return (Method)property_animator_stop;if(!strcmp(selector,"finishAnimationAtPosition:"))return (Method)property_animator_finish;if(!strcmp(selector,"continueAnimationWithTimingParameters:durationFactor:"))return (Method)property_animator_continue;
    if(!strcmp(selector,"fractionComplete") || !strcmp(selector,"duration"))return (Method)property_animator_metric;if(!strcmp(selector,"setFractionComplete:"))return (Method)property_animator_fraction;if(!strcmp(selector,"setReversed:"))return (Method)property_animator_reverse;if(!strcmp(selector,"state") || !strcmp(selector,"isRunning") || !strcmp(selector,"isReversed"))return (Method)property_animator_property;return NULL;
}
#undef ANIMATOR_HOLD
