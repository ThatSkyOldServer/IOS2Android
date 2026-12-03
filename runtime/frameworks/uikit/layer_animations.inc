/* Explicit scalar Core Animation tracks. The model is restored after host submission. */
struct LayerAnimation { Word isa,keypath,from,to,by,values,times,delegate,timing,animations;double duration,begin,offset,speed,mass,stiffness,damping,velocity;float repeat;unsigned autoreverses,removed; };
struct LayerAnimationTrack { Word layer,key,animation;double started;unsigned began,ended,vector_count;double vector_from[16],vector_to[16];struct LayerAnimationTrack *next,*children; };
static struct LayerAnimationTrack *layer_animation_tracks;
static unsigned layer_animation_clock;
static double ui_animation_now(void) { struct timespec value;clock_gettime(CLOCK_MONOTONIC,&value);return value.tv_sec+value.tv_nsec*1e-9; }
static void layer_animation_destroy(Word object) { struct LayerAnimation *a=(void *)object;Word fields[]={a->keypath,a->from,a->to,a->by,a->values,a->times,a->timing,a->delegate,a->animations};for(unsigned i=0;i<COUNT(fields);++i)metal_object_release(fields[i]);free(a); }
static Word layer_animation_allocate(Word cls) { struct LayerAnimation *a=calloc(1,sizeof(*a));if(!a)stop("Allocation failed","CAAnimation");a->isa=cls;a->speed=1;a->removed=1;a->mass=1;a->stiffness=100;a->damping=10;allocation_lifetime_init((Word)a,layer_animation_destroy,MANAGED_WEAK|MANAGED_ASSOCIATIONS);return (Word)a; }
static Word layer_animation_factory(Word cls,const char *selector,Word path) { Word object=layer_animation_allocate(cls);if(!strcmp(selector,"animationWithKeyPath:"))((struct LayerAnimation *)object)->keypath=text_copy(path,"copy");return metal_object_autorelease(object); }
static Word layer_animation_copy(Word object,const char *selector) { struct LayerAnimation *a=(void *)object,*copy=(void *)layer_animation_allocate(a->isa);*copy=*a;Word *fields[]={&copy->keypath,&copy->from,&copy->to,&copy->by,&copy->values,&copy->times,&copy->timing,&copy->delegate,&copy->animations};for(unsigned i=0;i<COUNT(fields);++i)metal_object_retain(*fields[i]);return (Word)copy; }
static Word layer_animation_property(Word object,const char *selector) { struct LayerAnimation *a=(void *)object;
    if(!strcmp(selector,"animations"))return a->animations;
    if(!strcmp(selector,"keyPath"))return a->keypath;if(!strcmp(selector,"fromValue"))return a->from;if(!strcmp(selector,"toValue"))return a->to;if(!strcmp(selector,"byValue"))return a->by;if(!strcmp(selector,"values"))return a->values;if(!strcmp(selector,"keyTimes"))return a->times;if(!strcmp(selector,"delegate"))return load_weak(&a->delegate);if(!strcmp(selector,"timingFunction"))return a->timing;if(!strcmp(selector,"autoreverses"))return a->autoreverses;return a->removed;
}
static void layer_animation_set_property(Word object,const char *selector,Word value) { struct LayerAnimation *a=(void *)object;
    if(!strcmp(selector,"setAnimations:")){Word copy=(Word)ui_array_snapshot(value,selector);metal_object_release(a->animations);a->animations=copy;return;}
    if(!strcmp(selector,"setDelegate:")){store_strong(&a->delegate,value);return;}if(!strcmp(selector,"setAutoreverses:")){a->autoreverses=value!=0;return;}if(!strcmp(selector,"setRemovedOnCompletion:")){a->removed=value!=0;return;}
    Word *slot=!strcmp(selector,"setKeyPath:") ? &a->keypath : !strcmp(selector,"setFromValue:") ? &a->from : !strcmp(selector,"setToValue:") ? &a->to : !strcmp(selector,"setByValue:") ? &a->by : !strcmp(selector,"setValues:") ? &a->values : !strcmp(selector,"setKeyTimes:") ? &a->times : &a->timing;store_strong(slot,value);
}
static double layer_animation_metric(Word object,const char *selector) { struct LayerAnimation *a=(void *)object;return !strcmp(selector,"duration") ? a->duration : !strcmp(selector,"beginTime") ? a->begin : a->offset; }
static void layer_animation_set_metric(Word object,const char *selector,double value) { if(!isfinite(value) || value<0)stop("Invalid animation time",selector);struct LayerAnimation *a=(void *)object;if(!strcmp(selector,"setDuration:"))a->duration=value;else if(!strcmp(selector,"setBeginTime:"))a->begin=value;else a->offset=value; }
static float layer_animation_float(Word object,const char *selector) { struct LayerAnimation *a=(void *)object;return !strcmp(selector,"speed") ? (float)a->speed : a->repeat; }
static double spring_response(struct LayerAnimation *a,double time) {
    double w=sqrt(a->stiffness/a->mass),decay=a->damping/(2*a->mass),y;
    if(fabs(decay-w)<1e-8)y=exp(-decay*time)*(1+(decay-a->velocity)*time);
    else if(decay<w){double wd=sqrt(w*w-decay*decay);y=exp(-decay*time)*(cos(wd*time)+(decay-a->velocity)/wd*sin(wd*time));}
    else{double root=sqrt(decay*decay-w*w),r1=-decay+root,r2=-decay-root,c1=(-a->velocity-r2)/(r1-r2);y=c1*exp(r1*time)+(1-c1)*exp(r2*time);}return 1-y;
}
static double spring_settling(struct LayerAnimation *a) { double w=sqrt(a->stiffness/a->mass),decay=a->damping/(2*a->mass);if(decay<=0)return INFINITY;double rate=decay>w ? decay-sqrt(decay*decay-w*w) : decay;return log(1000*(1+fabs(a->velocity)/w))/rate+1/w; }
static double spring_metric(Word object,const char *selector) { struct LayerAnimation *a=(void *)object;return !strcmp(selector,"mass") ? a->mass : !strcmp(selector,"stiffness") ? a->stiffness : !strcmp(selector,"damping") ? a->damping : !strcmp(selector,"initialVelocity") ? a->velocity : spring_settling(a); }
static void spring_set_metric(Word object,const char *selector,double value) { struct LayerAnimation *a=(void *)object;int velocity=!strcmp(selector,"setInitialVelocity:"),damping=!strcmp(selector,"setDamping:");if(!isfinite(value) || (!velocity && (damping ? value<0 : value<=0)))stop("Invalid spring parameter",selector);if(velocity)a->velocity=value;else if(damping)a->damping=value;else if(!strcmp(selector,"setMass:"))a->mass=value;else a->stiffness=value; }
static void layer_animation_set_float(Word object,const char *selector,float value) { if(!isfinite(value) || value<0)stop("Invalid animation timing",selector);struct LayerAnimation *a=(void *)object;if(!strcmp(selector,"setSpeed:"))a->speed=value;else a->repeat=value; }
static double layer_animation_number(Word object,const char *selector) { if(!object || !class_inherits(read_word(object),external_class("_OBJC_CLASS_$_NSNumber")))stop("This animation track requires numeric values",selector);Method get=find_implementation(object,"doubleValue");return ((double (*)(Word,const char *))get)(object,"doubleValue"); }
static int layer_animation_key(Word value) {
    const char *name=value ? string_bytes(value,"CAAnimation key path") : "";const char *keys[]={"opacity","position.x","position.y","bounds.size.width","bounds.size.height","cornerRadius","zPosition","transform.translation.x","transform.translation.y","transform.scale","transform.rotation.z","position","bounds","transform"};
    for(unsigned i=0;i<COUNT(keys);++i)if(!strcmp(name,keys[i]))return i;stop("Unsupported Core Animation property",name);return -1;
}
static double layer_animation_model(Word object,int key) { struct ViewState *view=layer_geometry(object);struct LayerState *layer=layer_state(object);struct GuestPoint position=layer_position(object);
    switch(key){case 0:return view->alpha;case 1:return position.x;case 2:return position.y;case 3:return view->bounds.width;case 4:return view->bounds.height;case 5:return view_state(object)->corner;case 6:return view_state(object)->z;case 7:return layer->transform.m[12];case 8:return layer->transform.m[13];case 9:return hypot(layer->transform.m[0],layer->transform.m[1]);default:return atan2(layer->transform.m[1],layer->transform.m[0]);}
}
static void layer_animation_apply(Word object,int key,double value) { struct ViewState *view=layer_geometry(object);struct LayerState *layer=layer_state(object);
    switch(key){case 0:view->alpha=value;break;case 1:view->frame.x=value-view->bounds.width*layer->anchor.x;break;case 2:view->frame.y=value-view->bounds.height*layer->anchor.y;break;case 3:view->bounds.width=view->frame.width=fmax(0,value);break;case 4:view->bounds.height=view->frame.height=fmax(0,value);break;case 5:view_state(object)->corner=fmax(0,value);break;case 6:view_state(object)->z=value;break;case 7:layer->transform.m[12]=value;break;case 8:layer->transform.m[13]=value;break;case 9:{double angle=atan2(layer->transform.m[1],layer->transform.m[0]);layer->transform.m[0]=layer->transform.m[5]=cos(angle)*value;layer->transform.m[1]=sin(angle)*value;layer->transform.m[4]=-layer->transform.m[1];break;}default:{double scale=hypot(layer->transform.m[0],layer->transform.m[1]);layer->transform.m[0]=layer->transform.m[5]=cos(value)*scale;layer->transform.m[1]=sin(value)*scale;layer->transform.m[4]=-layer->transform.m[1];}}
}
static double layer_animation_progress(struct LayerAnimationTrack *track,double now,int *finished) {
    struct LayerAnimation *a=(void *)track->animation;double elapsed=(now-track->started)*a->speed+a->offset,duration=a->duration,cycles=a->repeat>0 ? a->repeat : 1,span=duration*(a->autoreverses ? 2 : 1);*finished=duration<=0 || elapsed>=span*cycles;
    double progress=duration<=0 ? 1 : elapsed<0 ? 0 : *finished ? (a->autoreverses ? 0 : 1) : fmod(elapsed,span)/duration;if(progress>1)progress=2-progress;
    if(class_inherits(a->isa,external_class("_OBJC_CLASS_$_CASpringAnimation")))progress=finished && *finished ? progress : spring_response(a,progress*duration);
    else if(a->timing){Word name=((struct HostObject *)a->timing)->content[0];const char *curve=name ? string_bytes(name,"Timing function") : "default";if(!strcmp(curve,"easeIn"))progress*=progress;else if(!strcmp(curve,"easeOut"))progress=1-(1-progress)*(1-progress);else if(strcmp(curve,"linear"))progress=progress*progress*(3-2*progress);}
    return progress;
}
static double layer_animation_value(struct LayerAnimationTrack *track,double now,int *finished) {
    struct LayerAnimation *a=(void *)track->animation;double progress=layer_animation_progress(track,now,finished);
    if(a->values){struct ArrayView values=array_view(a->values,"Keyframe values"),times=array_view(a->times,"Keyframe times");size_t upper=1;
        while(upper<values.count-1 && progress>(times.count ? layer_animation_number(array_view_at(&times,upper,"Keyframe times"),"Keyframe time") : (double)upper/(values.count-1)))++upper;
        double left=times.count ? layer_animation_number(array_view_at(&times,upper-1,"Keyframe times"),"Keyframe time") : (double)(upper-1)/(values.count-1),right=times.count ? layer_animation_number(array_view_at(&times,upper,"Keyframe times"),"Keyframe time") : (double)upper/(values.count-1);
        double from=layer_animation_number(array_view_at(&values,upper-1,"Keyframe values"),"Keyframe value"),to=layer_animation_number(array_view_at(&values,upper,"Keyframe values"),"Keyframe value");return from+(to-from)*(right>left ? (progress-left)/(right-left) : 1);
    }
    double from=layer_animation_number(a->from,"Animation fromValue"),to=layer_animation_number(a->to,"Animation toValue");return from+(to-from)*progress;
}
static void layer_animation_vector(Word value,unsigned count,double *output,const char *selector) {
    if(!value || !class_inherits(read_word(value),external_class("_OBJC_CLASS_$_NSValue")) || class_inherits(read_word(value),external_class("_OBJC_CLASS_$_NSNumber")))stop("Animation requires a geometry NSValue",selector);
    struct BoxedValue *box=(void *)value;if(box->size!=count*sizeof(double))stop("Animation geometry size mismatch",selector);const char *prefix=count==2 ? "{CGPoint=" : count==4 ? "{CGRect=" : "{CATransform3D=";if(strncmp(box->type,prefix,strlen(prefix)))stop("Animation geometry type mismatch",selector);memcpy(output,box->bytes,count*sizeof(double));for(unsigned i=0;i<count;++i)if(!isfinite(output[i]))stop("Nonfinite animation geometry",selector);
}
static void layer_animation_apply_vector(struct LayerAnimationTrack *track,double now) {
    int done;double t=layer_animation_progress(track,now,&done),values[16],from[16],to[16];struct LayerAnimation *a=(void *)track->animation;unsigned count=track->vector_count;memcpy(from,track->vector_from,sizeof(from));memcpy(to,track->vector_to,sizeof(to));
    if(a->values){struct ArrayView points=array_view(a->values,"Geometry keyframes"),times=array_view(a->times,"Geometry key times");size_t upper=1;while(upper<points.count-1 && t>(times.count ? layer_animation_number(array_view_at(&times,upper,"Key times"),"Key time") : (double)upper/(points.count-1)))++upper;
        double left=times.count ? layer_animation_number(array_view_at(&times,upper-1,"Key times"),"Key time") : (double)(upper-1)/(points.count-1),right=times.count ? layer_animation_number(array_view_at(&times,upper,"Key times"),"Key time") : (double)upper/(points.count-1);layer_animation_vector(array_view_at(&points,upper-1,"Keyframes"),count,from,"Keyframe geometry");layer_animation_vector(array_view_at(&points,upper,"Keyframes"),count,to,"Keyframe geometry");t=right>left ? (t-left)/(right-left) : 1;}
    for(unsigned i=0;i<count;++i)values[i]=from[i]+(to[i]-from[i])*t;struct ViewState *v=layer_geometry(track->layer);struct LayerState *layer=layer_state(track->layer);
    if(count==2){v->frame.x=values[0]-v->bounds.width*layer->anchor.x;v->frame.y=values[1]-v->bounds.height*layer->anchor.y;}
    else if(count==4){struct GuestPoint center=layer_position(track->layer);memcpy(&v->bounds,values,sizeof(v->bounds));v->bounds.width=v->frame.width=fmax(0,v->bounds.width);v->bounds.height=v->frame.height=fmax(0,v->bounds.height);v->frame.x=center.x-v->bounds.width*layer->anchor.x;v->frame.y=center.y-v->bounds.height*layer->anchor.y;}
    else memcpy(layer->transform.m,values,sizeof(layer->transform.m));
}
static void layer_animation_delegate(Word animation,int end,int completed) { struct LayerAnimation *a=(void *)animation;Word delegate=load_weak_retained(&a->delegate);if(!delegate)return;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)delegate};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){const char *selector=end ? "animationDidStop:finished:" : "animationDidStart:";Method method=find_implementation(delegate,selector);if(method)method(delegate,selector,animation,completed,0,0);}
    active_guest_call_boundary=call.previous;metal_object_release(delegate);if(failed)propagate_guest_failure(); }
static void layer_animation_notify_owned(Word animation,int end,int completed) {
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)animation};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)layer_animation_delegate(animation,end,completed);active_guest_call_boundary=call.previous;metal_object_release(animation);if(failed)propagate_guest_failure();
}
static void layer_animation_track_free(struct LayerAnimationTrack *track) { while(track->children){struct LayerAnimationTrack *child=track->children;track->children=child->next;layer_animation_track_free(child);}metal_object_release(track->layer);metal_object_release(track->key);metal_object_release(track->animation);free(track); }
static void layer_animation_track_unwind(void *pointer) { layer_animation_track_free(pointer); }
static void layer_remove_animation(Word object,const char *selector,Word key) {
    struct LayerAnimationTrack **slot=&layer_animation_tracks;while(*slot){struct LayerAnimationTrack *track=*slot;if(track->layer==object && (!key || same_objects(track->key,key))){*slot=track->next;Word animation=metal_object_retain(track->animation);int notify=!track->ended;layer_animation_track_free(track);if(notify)layer_animation_notify_owned(animation,1,0);else metal_object_release(animation);slot=&layer_animation_tracks;}else slot=&track->next;}
    layer_changed(object);
}
static void layer_remove_all_animations(Word object,const char *selector) { layer_remove_animation(object,selector,0); }
static void layer_animation_tick(void *);
struct LayerPresentationSnapshot { Word object;struct GuestRect frame,bounds;double alpha,corner,z;struct GuestTransform3D transform; };
static void layer_presentation_restore(void *pointer) { struct LayerPresentationSnapshot *s=pointer;struct ViewState *v=layer_geometry(s->object),*raw=view_state(s->object);v->frame=s->frame;v->bounds=s->bounds;v->alpha=s->alpha;raw->corner=s->corner;raw->z=s->z;layer_state(s->object)->transform=s->transform; }
static void layer_animation_apply_track(struct LayerAnimationTrack *track,double now) {
    if(now<track->started)return;struct LayerAnimation *a=(void *)track->animation;
    if(class_inherits(a->isa,external_class("_OBJC_CLASS_$_CAAnimationGroup"))){int done;double local=layer_animation_progress(track,now,&done)*a->duration;for(struct LayerAnimationTrack *child=track->children;child;child=child->next){int finished;layer_animation_progress(child,local,&finished);if(!finished || !((struct LayerAnimation *)child->animation)->removed)layer_animation_apply_track(child,local);}}
    else if(track->vector_count)layer_animation_apply_vector(track,now);else{int done;layer_animation_apply(track->layer,layer_animation_key(a->keypath),layer_animation_value(track,now,&done));}
}
static void layer_animation_submit(Word object,double now) {
    struct ViewState *v=layer_geometry(object),*raw=view_state(object);struct LayerPresentationSnapshot saved={object,v->frame,v->bounds,v->alpha,raw->corner,raw->z,layer_state(object)->transform};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=layer_presentation_restore,.unwind_state=&saved};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){for(struct LayerAnimationTrack *t=layer_animation_tracks;t;t=t->next)if(t->layer==object)layer_animation_apply_track(t,now);layer_changed(object);}
    active_guest_call_boundary=call.previous;layer_presentation_restore(&saved);if(failed)propagate_guest_failure();
}
static void layer_animation_schedule(void) { if(layer_animation_clock)return;layer_animation_clock=1;uint64_t (*deadline)(uint64_t,int64_t)=dispatch_export("dispatch_time");void (*after)(uint64_t,void *,void *,void (*)(void *))=dispatch_export("dispatch_after_f");after(deadline(0,16666667),dispatch_export("_dispatch_main_q"),NULL,layer_animation_tick); }
static void layer_animation_tick(void *unused) {
    layer_animation_clock=0;double now=ui_animation_now();Word layers=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    for(struct LayerAnimationTrack *t=layer_animation_tracks;t;t=t->next)if(!sequence_contains((void *)layers,"Layer animation",t->layer))sequence_add((void *)layers,"Layer animation",t->layer);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)layers};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)for(size_t i=0;i<((struct Sequence *)layers)->count;++i)layer_animation_submit(((struct Sequence *)layers)->items[i],now);
    active_guest_call_boundary=call.previous;metal_object_release(layers);if(failed)propagate_guest_failure();
    struct LayerAnimationTrack **slot=&layer_animation_tracks;int running=0;
    while(*slot){struct LayerAnimationTrack *track=*slot;struct LayerAnimation *a=(void *)track->animation;int finished=0;layer_animation_progress(track,now,&finished);
        if(!track->began && now>=track->started){track->began=1;Word animation=metal_object_retain(track->animation);layer_animation_notify_owned(animation,0,0);slot=&layer_animation_tracks;continue;}
        if(finished && !track->ended){track->ended=1;Word animation=metal_object_retain(track->animation),layer=metal_object_retain(track->layer);if(a->removed){*slot=track->next;layer_animation_track_free(track);layer_changed(layer);}metal_object_release(layer);layer_animation_notify_owned(animation,1,1);slot=&layer_animation_tracks;continue;}
        running|=!track->ended && a->speed>0;slot=&track->next;
    }
    if(running)layer_animation_schedule();
}
static struct LayerAnimationTrack *layer_animation_track_build(Word object,const char *selector,Word animation,Word key,unsigned depth) {
    if(depth>=128)stop("Cyclic or excessive animation groups",selector);
    if(!animation || !class_inherits(read_word(animation),external_class("_OBJC_CLASS_$_CAAnimation")))stop("Invalid layer animation",selector);
    struct LayerAnimationTrack *track=calloc(1,sizeof(*track));if(!track)stop("Allocation failed",selector);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=layer_animation_track_unwind,.unwind_state=track};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){track->layer=metal_object_retain(object);track->key=key ? text_copy(key,"copy") : 0;track->animation=layer_animation_copy(animation,"copy");struct LayerAnimation *a=(void *)track->animation;track->started=depth ? a->begin : a->begin>0 ? a->begin : ui_animation_now();
    if(class_inherits(a->isa,external_class("_OBJC_CLASS_$_CAAnimationGroup"))){struct ArrayView children=array_view(a->animations,selector);struct LayerAnimationTrack **slot=&track->children;for(size_t i=0;i<children.count;++i){*slot=layer_animation_track_build(object,selector,array_view_at(&children,i,selector),0,depth+1);slot=&(*slot)->next;}goto track_ready;}
    int property=layer_animation_key(a->keypath);double model=property<11 ? layer_animation_model(object,property) : 0;unsigned count=property==11 ? 2 : property==12 ? 4 : property==13 ? 16 : 0;double from_vector[16]={0},to_vector[16]={0};
    if(count){if(count==2){struct GuestPoint point=layer_position(object);memcpy(from_vector,&point,sizeof(point));}else if(count==4)memcpy(from_vector,&layer_geometry(object)->bounds,sizeof(struct GuestRect));else memcpy(from_vector,layer_state(object)->transform.m,sizeof(from_vector));memcpy(to_vector,from_vector,sizeof(from_vector));if(a->from)layer_animation_vector(a->from,count,from_vector,selector);if(a->to)layer_animation_vector(a->to,count,to_vector,selector);else if(a->by){layer_animation_vector(a->by,count,to_vector,selector);for(unsigned i=0;i<count;++i)to_vector[i]+=from_vector[i];}}
    if(class_inherits(a->isa,external_class("_OBJC_CLASS_$_CASpringAnimation")) && a->duration==0){a->duration=spring_settling(a);if(!isfinite(a->duration))stop("Undamped spring requires an explicit duration",selector);}
    if(a->values){struct ArrayView values=array_view(a->values,selector),times=array_view(a->times,selector);if(values.count<2 || (times.count && times.count!=values.count))stop("Invalid keyframe values",selector);double previous=-1;
        for(size_t i=0;i<values.count;++i){if(count){double vector[16];layer_animation_vector(array_view_at(&values,i,selector),count,vector,selector);}else if(!isfinite(layer_animation_number(array_view_at(&values,i,selector),selector)))stop("Nonfinite keyframe",selector);if(times.count){double t=layer_animation_number(array_view_at(&times,i,selector),selector);if(t<previous || t<0 || t>1 || (!i && t!=0) || (i+1==times.count && t!=1))stop("Invalid keyframe time",selector);previous=t;}}
    }else if(!count){double from=a->from ? layer_animation_number(a->from,selector) : model,to=a->to ? layer_animation_number(a->to,selector) : a->by ? from+layer_animation_number(a->by,selector) : model;if(!isfinite(from) || !isfinite(to))stop("Nonfinite animation value",selector);store_strong(&a->from,real_number_factory(0,selector,from));store_strong(&a->to,real_number_factory(0,selector,to));}
    track->vector_count=count;memcpy(track->vector_from,from_vector,sizeof(from_vector));memcpy(track->vector_to,to_vector,sizeof(to_vector));
    }track_ready:
    active_guest_call_boundary=call.previous;if(failed){layer_animation_track_free(track);propagate_guest_failure();}return track;
}
static void layer_add_animation(Word object,const char *selector,Word animation,Word key) {
    if(gettid()!=getpid())stop("Layer animation must run on the UI thread",selector);struct LayerAnimationTrack *track=layer_animation_track_build(object,selector,animation,key,0);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=layer_animation_track_unwind,.unwind_state=track};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && key)layer_remove_animation(object,selector,key);active_guest_call_boundary=call.previous;if(failed){layer_animation_track_free(track);propagate_guest_failure();}track->next=layer_animation_tracks;layer_animation_tracks=track;layer_animation_schedule();
}
static Word layer_animation_keys(Word object,const char *selector) { Word keys=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));for(struct LayerAnimationTrack *t=layer_animation_tracks;t;t=t->next)if(t->layer==object && t->key)sequence_add((void *)keys,selector,t->key);return metal_object_autorelease(keys); }
static Word layer_animation_for_key(Word object,const char *selector,Word key) { for(struct LayerAnimationTrack *t=layer_animation_tracks;t;t=t->next)if(t->layer==object && same_objects(t->key,key))return t->animation;return 0; }
static Word layer_timing_function(Word cls,const char *selector,Word name) { const char *value=string_bytes(name,selector);if(strcmp(value,"default") && strcmp(value,"linear") && strcmp(value,"easeIn") && strcmp(value,"easeOut") && strcmp(value,"easeInEaseOut"))stop("Unknown timing function",selector);Word object=host_allocate(cls);((struct HostObject *)object)->content[0]=text_copy(name,"copy");return object; }
static Method layer_animations_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver)return NULL;Word cls=class_receiver ? object : read_word(object);
    if(class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_CAMediaTimingFunction") && !strcmp(selector,"functionWithName:"))return (Method)layer_timing_function;
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_CAAnimation"))){if(class_receiver){if(!strcmp(selector,"animation") || !strcmp(selector,"animationWithKeyPath:"))return (Method)layer_animation_factory;return NULL;}
        if(class_inherits(cls,external_class("_OBJC_CLASS_$_CAAnimationGroup"))){if(!strcmp(selector,"animations"))return (Method)layer_animation_property;if(!strcmp(selector,"setAnimations:"))return (Method)layer_animation_set_property;}
        if(class_inherits(cls,external_class("_OBJC_CLASS_$_CASpringAnimation"))){const char *get[]={"mass","stiffness","damping","initialVelocity","settlingDuration"},*set[]={"setMass:","setStiffness:","setDamping:","setInitialVelocity:"};for(unsigned i=0;i<COUNT(get);++i)if(!strcmp(selector,get[i]))return (Method)spring_metric;for(unsigned i=0;i<COUNT(set);++i)if(!strcmp(selector,set[i]))return (Method)spring_set_metric;}
        if(!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:"))return (Method)layer_animation_copy;
        const char *getters[]={"keyPath","fromValue","toValue","byValue","values","keyTimes","delegate","timingFunction","autoreverses","removedOnCompletion"},*setters[]={"setKeyPath:","setFromValue:","setToValue:","setByValue:","setValues:","setKeyTimes:","setDelegate:","setTimingFunction:","setAutoreverses:","setRemovedOnCompletion:"};for(unsigned i=0;i<COUNT(getters);++i){if(!strcmp(selector,getters[i]))return (Method)layer_animation_property;if(!strcmp(selector,setters[i]))return (Method)layer_animation_set_property;}
        if(!strcmp(selector,"duration") || !strcmp(selector,"beginTime") || !strcmp(selector,"timeOffset"))return (Method)layer_animation_metric;if(!strcmp(selector,"setDuration:") || !strcmp(selector,"setBeginTime:") || !strcmp(selector,"setTimeOffset:"))return (Method)layer_animation_set_metric;
        if(!strcmp(selector,"speed") || !strcmp(selector,"repeatCount"))return (Method)layer_animation_float;if(!strcmp(selector,"setSpeed:") || !strcmp(selector,"setRepeatCount:"))return (Method)layer_animation_set_float;
    }
    if(!class_receiver && layer_object(object)){if(!strcmp(selector,"addAnimation:forKey:"))return (Method)layer_add_animation;if(!strcmp(selector,"removeAnimationForKey:"))return (Method)layer_remove_animation;if(!strcmp(selector,"removeAllAnimations"))return (Method)layer_remove_all_animations;if(!strcmp(selector,"animationKeys"))return (Method)layer_animation_keys;if(!strcmp(selector,"animationForKey:"))return (Method)layer_animation_for_key;}
    return NULL;
}
