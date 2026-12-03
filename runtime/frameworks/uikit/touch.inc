 
#define I2A_TOUCH_LIMIT 32
struct I2ATouch {
    Word isa,view,window,host_root,scene_host,widget_stream;
    struct GuestPoint location,previous;
    double timestamp,pressure;
    long phase,taps,type;
    int pointer,active,delivered,cancelled;unsigned queued,held,widget_cancel_sent,recognizers_only,snapshots;
};
struct I2ATouchEvent { Word isa; double timestamp; struct Sequence all; };
static struct I2ATouch i2a_touches[I2A_TOUCH_LIMIT];
static Word i2a_changed_items[I2A_TOUCH_LIMIT],i2a_all_items[I2A_TOUCH_LIMIT];
static struct Sequence i2a_changed;
static struct Sequence i2a_view_groups[I2A_TOUCH_LIMIT];
static Word i2a_view_group_items[I2A_TOUCH_LIMIT][I2A_TOUCH_LIMIT];
static struct I2ATouchEvent i2a_touch_event;
static unsigned touch_flushing;
static uint64_t i2a_touch_deliveries[5];
static struct GuestPoint touch_in_view(struct GuestPoint point,Word view) {
    if(!view)return point;point=ui_unproject_point(ui_world_matrix(view,0),point);point.x+=view_state(view)->bounds.x;point.y+=view_state(view)->bounds.y;return point;
}
static struct GuestPoint touch_location(struct I2ATouch *touch,const char *selector,Word view) { return touch_in_view(touch->location,view ? view : touch->window); }
static struct GuestPoint touch_previous(struct I2ATouch *touch,const char *selector,Word view) { return touch_in_view(touch->previous,view ? view : touch->window); }
static unsigned char touch_point_inside(Word object,const char *selector,struct GuestPoint point,Word event) {
    struct GuestRect bounds=view_state(object)->bounds;return point.x>=bounds.x && point.y>=bounds.y && point.x<bounds.x+bounds.width && point.y<bounds.y+bounds.height;
}
static Word touch_hit_test(Word object,const char *selector,struct GuestPoint point,Word event) {
    struct ViewState *view=view_state(object);if(view->hidden || !view->interaction || view->alpha<0.01)return 0;
    Method inside=find_implementation(object,"pointInside:withEvent:");if(!inside || !((unsigned char (*)(Word,const char *,struct GuestPoint,Word))inside)(object,"pointInside:withEvent:",point,event))return 0;
    struct Sequence *children=ui_array_snapshot(view->children,selector);Word result=object;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=children};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)for(size_t i=children->count;i>0;--i){Word child=children->items[i-1];if(view_state(child)->parent!=object)continue;struct GuestPoint local=view_convert_point(child,"convertPoint:fromView:",point,object);Method hit=find_implementation(child,"hitTest:withEvent:");if(hit){Word found=((Word (*)(Word,const char *,struct GuestPoint,Word))hit)(child,"hitTest:withEvent:",local,event);if(found){result=metal_object_autorelease(metal_object_retain(found));break;}}}
    active_guest_call_boundary=call.previous;metal_object_release((Word)children);if(failed)propagate_guest_failure();return result;
}
struct GestureTarget { Word target;const char *action;struct GestureTarget *next;unsigned responder; };
struct GestureRequirement { Word object;struct GestureRequirement *next; };
struct GesturePeer { struct GestureState *state;unsigned generation,requires;struct GesturePeer *next; };
struct GestureState {
    Word object,view,delegate;struct GestureTarget *targets;
    unsigned mask,peak,state,enabled,cancels,minimum,maximum,taps,completed_taps,pan,tap,active,edge,edges;
    struct GuestPoint origin,location,translation,velocity;double start,last,tap_end;
    unsigned generation,pending,begin_checked,timer,delivery_mask,visiting,tracking_mask;
    unsigned long_press,pinch,rotation,custom,delays_began,delays_ended;
    double duration,movement,scale,rotation_value,metric_velocity,initial_distance,initial_angle,last_angle;
    struct GestureRequirement *requirements;struct GesturePeer *peers;
    struct GestureState *next,*active_next;
};
static struct GestureState *gesture_states,*active_gestures;
static double gesture_slop=10,gesture_tap_interval=0.3,gesture_tap_duration=0.5;
static int gesture_configuration_ready;
static unsigned gesture_callback_depth,gesture_resolving,gesture_processing;
static void gesture_resolve(void),gesture_retire(void),gesture_schedule_timeout(struct GestureState *,double);
static void touch_flush_pending(void),gesture_dispose(Word);
static void gesture_host_destroy(Word object) { gesture_dispose(object);free((void *)object); }
static void gesture_peers_clear(struct GestureState *state) { while(state->peers){struct GesturePeer *next=state->peers->next;free(state->peers);state->peers=next;} }
static Word gesture_weak_hold(Word *slot) { Word object=load_weak_retained(slot);if(object && !metal_object_lifetime(object))dictionary_reference(object,"retain");return object; }
static Word gesture_delegate_hold(struct GestureState *state) { return gesture_weak_hold(&state->delegate); }
static int gesture_delegate_vote(struct GestureState *state,const char *selector,Word other,int fallback) {
    Word delegate=gesture_delegate_hold(state);if(!delegate)return fallback;int result=fallback;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)delegate};active_guest_call_boundary=&call;
    int failed=setjmp(call.environment);if(!failed){Method method=find_implementation(delegate,selector);if(method)result=(method(delegate,selector,state->object,other,0,0)&255)!=0;}
    active_guest_call_boundary=call.previous;metal_object_release(delegate);if(failed)propagate_guest_failure();return result;
}
static void gesture_configure(void) {
    if(gesture_configuration_ready)return;JNIEnv *env=attached_environment("Gesture configuration");jclass type=host_class_local(env);jmethodID method=(*env)->GetMethodID(env,type,"gestureConfiguration","()[D");jdoubleArray values=host_call_object(env,method);
    if(values && (*env)->GetArrayLength(env,values)==3){jdouble settings[3];(*env)->GetDoubleArrayRegion(env,values,0,3,settings);gesture_slop=settings[0];gesture_tap_interval=settings[1];gesture_tap_duration=settings[2];}
    if(values)(*env)->DeleteLocalRef(env,values);(*env)->DeleteLocalRef(env,type);gesture_configuration_ready=1;
}
static struct GestureState *gesture_state(Word object) {
    if(gettid()!=getpid())stop("Gesture access must run on the UI thread","UIGestureRecognizer");
    for(struct GestureState *state=gesture_states;state;state=state->next)if(state->object==object)return state;
    struct GestureState *state=calloc(1,sizeof(*state));if(!state)stop("Allocation failed","UIGestureRecognizer");state->object=object;state->enabled=state->cancels=state->minimum=state->taps=1;
    Word cls=read_word(object);
    state->pan=class_inherits(cls,external_class("_OBJC_CLASS_$_UIPanGestureRecognizer"));state->tap=class_inherits(cls,external_class("_OBJC_CLASS_$_UITapGestureRecognizer"));state->edge=class_inherits(cls,external_class("_OBJC_CLASS_$_UIScreenEdgePanGestureRecognizer"));
    state->long_press=class_inherits(cls,external_class("_OBJC_CLASS_$_UILongPressGestureRecognizer"));state->pinch=class_inherits(cls,external_class("_OBJC_CLASS_$_UIPinchGestureRecognizer"));state->rotation=class_inherits(cls,external_class("_OBJC_CLASS_$_UIRotationGestureRecognizer"));
    state->custom=!state->pan && !state->tap && !state->long_press && !state->pinch && !state->rotation;
    state->maximum=state->pan || state->custom ? I2A_TOUCH_LIMIT : state->pinch || state->rotation ? 2 : 1;
    if(state->pinch || state->rotation)state->minimum=2;
    state->duration=.5;state->movement=10;state->scale=1;state->delays_ended=1;
    if(state->long_press)state->taps=0;
    if(!metal_object_lifetime(object)){
        if(in_image(cls) || dynamic_class(cls)){int swift=0;for(Word c=cls;in_image(c) || dynamic_class(c);c=read_word(c+8))if(in_image(c) && (read_word(c+32)&3))swift=1;
            if(!swift)allocation_lifetime_init(object,native_object_destroy,MANAGED_NATIVE);}
        else allocation_lifetime_init(object,gesture_host_destroy,MANAGED_WEAK|MANAGED_ASSOCIATIONS);
    }
    state->next=gesture_states;gesture_states=state;gesture_configure();return state;
}
static void gesture_dispose(Word object) {
    struct GestureState **slot=&gesture_states;while(*slot && (*slot)->object!=object)slot=&(*slot)->next;if(!*slot)return;
    struct GestureState *state=*slot;*slot=state->next;
    if(state->active)stop("Active gesture destroyed without releasing its touch stream","UIGestureRecognizer");
    for(struct GestureState *other=gesture_states;other;other=other->next){struct GesturePeer **p=&other->peers;while(*p){if((*p)->state==state){struct GesturePeer *old=*p;*p=old->next;free(old);}else p=&(*p)->next;}}
    gesture_peers_clear(state);destroy_weak(&state->delegate);
    while(state->targets){struct GestureTarget *next=state->targets->next;destroy_weak(&state->targets->target);free((void *)state->targets->action);free(state->targets);state->targets=next;}
    while(state->requirements){struct GestureRequirement *next=state->requirements->next;metal_object_release(state->requirements->object);free(state->requirements);state->requirements=next;}free(state);
}
static void gesture_add_target(Word object,const char *selector,Word target,const char *action) {
    if(!action)return;struct GestureState *state=gesture_state(object);for(struct GestureTarget *p=state->targets;p;p=p->next)if(p->target==target && !strcmp(p->action,action))return;
    struct GestureTarget *item=calloc(1,sizeof(*item));char *name=strdup(action);if(!item || !name){free(item);free(name);stop("Allocation failed",selector);}item->action=name;item->next=state->targets;item->responder=!target;store_weak(&item->target,target);state->targets=item;
}
static void gesture_remove_target(Word object,const char *selector,Word target,const char *action) {
    struct GestureTarget **slot=&gesture_state(object)->targets;while(*slot){struct GestureTarget *item=*slot;if((!target || target==item->target) && (!action || !strcmp(action,item->action))){*slot=item->next;destroy_weak(&item->target);free((void *)item->action);free(item);}else slot=&item->next;}
}
static Word gesture_init(Word object,const char *selector,Word target,const char *action) { gesture_state(object);gesture_add_target(object,selector,target,action);return object; }
static Word gesture_init_plain(Word object) { gesture_state(object);return object; }
struct GestureDelivery { struct GestureTarget *targets;size_t count; };
static void gesture_delivery_release(void *pointer) {
    struct GestureDelivery *delivery=pointer;for(size_t i=0;i<delivery->count;++i){metal_object_release(delivery->targets[i].target);free((void *)delivery->targets[i].action);}
    free(delivery->targets);--gesture_callback_depth;
}
static void gesture_notify(struct GestureState *state,unsigned value) {
    if(state->state==value && value!=2)return;state->state=value;state->pending=0;if(value==0 || value==5)return;
    if(state->cancels && value!=4)for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(state->tracking_mask&(1U<<i))i2a_touches[i].cancelled=1;
    size_t count=0;for(struct GestureTarget *item=state->targets;item;item=item->next)++count;struct GestureTarget *targets=count ? calloc(count,sizeof(*targets)) : NULL;if(count && !targets)stop("Allocation failed","Gesture callbacks");
    struct GestureDelivery delivery={targets,count};++gesture_callback_depth;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=gesture_delivery_release,.unwind_state=&delivery};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    size_t index=0;for(struct GestureTarget *item=state->targets;item;item=item->next){targets[index].target=gesture_weak_hold(&item->target);targets[index].responder=item->responder;targets[index].action=strdup(item->action);if(!targets[index].action)stop("Allocation failed","Gesture callback selector");++index;}
    for(size_t i=0;i<count;++i){Word target=targets[i].target;const char *action=targets[i].action;
        if(!target && targets[i].responder)for(Word view=state->view;view;view=view_state(view)->parent){Word controller=view_state(view)->controller;if(controller && find_implementation(controller,action)){target=controller;break;}}
        Method method=target ? find_implementation(target,action) : NULL;if(target && !method)stop("Unimplemented gesture target",action);if(method)method(target,action,state->object,0,0,0);}
    }active_guest_call_boundary=call.previous;gesture_delivery_release(&delivery);if(failed)propagate_guest_failure();
}
static int gesture_simultaneous(struct GestureState *first,struct GestureState *second) { return gesture_delegate_vote(first,"gestureRecognizer:shouldRecognizeSimultaneouslyWithGestureRecognizer:",second->object,0); }
static int gesture_requires(struct GestureState *state,struct GestureState *other) {
    for(struct GestureRequirement *r=state->requirements;r;r=r->next)if(r->object==other->object)return 1;
    return gesture_delegate_vote(state,"gestureRecognizer:shouldRequireFailureOfGestureRecognizer:",other->object,0) ||
        gesture_delegate_vote(other,"gestureRecognizer:shouldBeRequiredToFailByGestureRecognizer:",state->object,0);
}
static void gesture_peer_add(struct GestureState *state,struct GestureState *other) {
    for(struct GesturePeer *peer=state->peers;peer;peer=peer->next)if(peer->state==other && peer->generation==other->generation)return;
    struct GesturePeer *peer=calloc(1,sizeof(*peer));if(!peer)stop("Allocation failed","Gesture arbitration");
    *peer=(struct GesturePeer){other,other->generation,0,state->peers};state->peers=peer;peer->requires=gesture_requires(state,other);
}
static int gesture_prevents(struct GestureState *winner,struct GestureState *loser) {
    Method prevents=find_implementation(winner->object,"canPreventGestureRecognizer:"),prevented=find_implementation(loser->object,"canBePreventedByGestureRecognizer:");
    return (!prevents || (prevents(winner->object,"canPreventGestureRecognizer:",loser->object,0,0,0)&255)) &&
        (!prevented || (prevented(loser->object,"canBePreventedByGestureRecognizer:",winner->object,0,0,0)&255));
}
static void gesture_dependencies_check(struct GestureState *state,unsigned depth) {
    if(state->visiting==2)return;if(state->visiting==1 || depth>=128)stop("Cyclic dynamic gesture failure requirements","Gesture arbitration");state->visiting=1;
    for(struct GesturePeer *peer=state->peers;peer;peer=peer->next)if(peer->requires && peer->generation==peer->state->generation && !peer->state->state)gesture_dependencies_check(peer->state,depth+1);
    state->visiting=2;
}
static void gesture_resolve_impl(void) {
    for(struct GestureState *state=gesture_states;state;state=state->next)state->visiting=0;
    for(struct GestureState *state=active_gestures;state;state=state->active_next)if(!state->state)gesture_dependencies_check(state,0);
    int changed;
    do {changed=0;
        for(struct GestureState *state=active_gestures;state;state=state->active_next){
            if(!state->pending || state->state)continue;
            if(!state->begin_checked){state->begin_checked=1;if(!gesture_delegate_vote(state,"gestureRecognizerShouldBegin:",0,1)){gesture_notify(state,5);changed=1;continue;}}
            int wait=0,fail=0;
            for(struct GesturePeer *peer=state->peers;peer;peer=peer->next){struct GestureState *other=peer->state;if(peer->generation!=other->generation)continue;
                if(peer->requires){if(other->state>=1 && other->state<=3)fail=1;else if(other->state==0)wait=1;}
                else if(other->state>=1 && other->state<=3 && !gesture_simultaneous(state,other) && !gesture_simultaneous(other,state) && gesture_prevents(other,state))fail=1;
            }
            if(fail){gesture_notify(state,5);changed=1;}else if(!wait){unsigned value=state->pending;gesture_notify(state,value);changed=1;
                for(struct GesturePeer *peer=state->peers;peer;peer=peer->next){struct GestureState *other=peer->state;
                    if(peer->generation==other->generation && !other->state && !gesture_simultaneous(state,other) && !gesture_simultaneous(other,state) && gesture_prevents(state,other))gesture_notify(other,5);
                }
            }
        }
    }while(changed);
}
static void gesture_resolve_leave(void *unused) { gesture_resolving=0; }
static void gesture_resolve(void) {
    if(gesture_resolving || gesture_callback_depth)return;gesture_resolving=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=gesture_resolve_leave};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)gesture_resolve_impl();active_guest_call_boundary=call.previous;gesture_resolving=0;if(failed)propagate_guest_failure();
}
static int gesture_requirement_reaches(struct GestureState *state,Word object,unsigned depth) {
    if(state->object==object)return 1;if(depth>=128)stop("Gesture dependency depth exceeded","requireGestureRecognizerToFail:");
    for(struct GestureRequirement *r=state->requirements;r;r=r->next)if(gesture_requirement_reaches(gesture_state(r->object),object,depth+1))return 1;return 0;
}
static void gesture_require_failure(Word object,const char *selector,Word other) {
    if(!other || !class_inherits(read_word(other),external_class("_OBJC_CLASS_$_UIGestureRecognizer")))stop("Invalid gesture dependency",selector);
    struct GestureState *state=gesture_state(object);if(state->active)stop("Cannot change active gesture dependencies",selector);
    for(struct GestureRequirement *r=state->requirements;r;r=r->next)if(r->object==other)return;
    if(gesture_requirement_reaches(gesture_state(other),object,0))stop("Cyclic gesture failure dependency",selector);
    struct GestureRequirement *r=calloc(1,sizeof(*r));if(!r)stop("Allocation failed",selector);r->object=metal_object_retain(other);r->next=state->requirements;state->requirements=r;
}
static Word gesture_can_prevent(Word object,const char *selector,Word other) { return 1; }
static unsigned gesture_touch_count(struct GestureState *state) { return (unsigned)__builtin_popcount(state->mask); }
static struct GuestPoint gesture_centroid(struct GestureState *state) {
    struct GuestPoint point={0};unsigned count=gesture_touch_count(state);if(!count)return state->location;for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(state->mask&(1U<<i)){point.x+=i2a_touches[i].location.x;point.y+=i2a_touches[i].location.y;}point.x/=count;point.y/=count;return point;
}
static void gesture_track_touch(struct GestureState *state,unsigned index,double timestamp) {
    if(!state->enabled || state->pending || (state->mask&(1U<<index)) || (state->active && state->state>=3))return;
    if(state->edge && !state->mask){struct GuestPoint p=touch_in_view(i2a_touches[index].location,state->view);struct GuestRect b=view_state(state->view)->bounds;double slop=gesture_slop;
        if(!((state->edges&1 && p.y-b.y<=slop) || (state->edges&2 && p.x-b.x<=slop) || (state->edges&4 && b.y+b.height-p.y<=slop) || (state->edges&8 && b.x+b.width-p.x<=slop)))return;}
    if(!gesture_delegate_vote(state,"gestureRecognizer:shouldReceiveTouch:",(Word)&i2a_touches[index],1))return;
    if(!state->mask){
        int continuing=!state->state && state->completed_taps && timestamp-state->tap_end<=gesture_tap_interval;
        if(!continuing){state->completed_taps=state->begin_checked=state->tracking_mask=0;++state->generation;gesture_peers_clear(state);}
        ++state->timer;state->state=state->peak=0;state->translation=state->velocity=(struct GuestPoint){0};state->start=state->last=timestamp;state->origin=state->location=i2a_touches[index].location;
        if(state->tap)gesture_schedule_timeout(state,gesture_tap_duration);
    }
    struct GuestPoint before=gesture_centroid(state);state->mask|=1U<<index;state->tracking_mask|=1U<<index;struct GuestPoint after=gesture_centroid(state);state->origin.x+=after.x-before.x;state->origin.y+=after.y-before.y;state->location=after;
    unsigned count=gesture_touch_count(state);if(state->peak<count)state->peak=count;
    if(state->long_press && count==state->minimum && state->completed_taps==state->taps)gesture_schedule_timeout(state,state->duration);
    if((state->pinch || state->rotation) && count==2){unsigned a=(unsigned)__builtin_ctz(state->mask),b=(unsigned)__builtin_ctz(state->mask&~(1U<<a));struct GuestPoint p=i2a_touches[a].location,q=i2a_touches[b].location;
        state->initial_distance=hypot(q.x-p.x,q.y-p.y);state->initial_angle=state->last_angle=atan2(q.y-p.y,q.x-p.x);state->scale=1;state->rotation_value=state->metric_velocity=0;}
    if(!state->active){metal_object_retain(state->object);state->active=1;state->active_next=active_gestures;active_gestures=state;}
}
struct GestureReset { struct GestureState *state;unsigned generation; };
static void gesture_reset(void *context) {
    struct GestureReset reset=*(struct GestureReset *)context;free(context);struct GestureState *state=reset.state;
    Word object=state->object;GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)object};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && state->generation==reset.generation && !state->mask && !state->active){state->state=state->completed_taps=state->pending=state->begin_checked=state->tracking_mask=0;state->velocity=(struct GuestPoint){0};gesture_peers_clear(state);++state->generation;
        Method method=find_implementation(state->object,"reset");if(method)method(state->object,"reset",0,0,0,0);}
    active_guest_call_boundary=call.previous;metal_object_release(object);if(failed)propagate_guest_failure();
}
struct GestureTimeout { struct GestureState *state;unsigned generation,timer; };
static void gesture_timeout(void *context) {
    struct GestureTimeout timer=*(struct GestureTimeout *)context;free(context);struct GestureState *state=timer.state;
    Word object=state->object;GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)object};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && state->generation==timer.generation && state->timer==timer.timer && !state->state && !state->pending){
        if(state->long_press && gesture_touch_count(state)==state->minimum && state->completed_taps==state->taps)state->pending=1;else gesture_notify(state,5);
        gesture_resolve();touch_flush_pending();gesture_retire();}
    active_guest_call_boundary=call.previous;metal_object_release(object);if(failed)propagate_guest_failure();
}
static void gesture_schedule_timeout(struct GestureState *state,double delay) {
    struct GestureTimeout *timer=malloc(sizeof(*timer));if(!timer)stop("Allocation failed","Gesture timeout");
    *timer=(struct GestureTimeout){state,state->generation,++state->timer};
    uint64_t (*deadline)(uint64_t,int64_t)=dispatch_export("dispatch_time");
    void (*after)(uint64_t,void *,void *,void (*)(void *))=dispatch_export("dispatch_after_f");void *queue=dispatch_export("_dispatch_main_q");
    if(!deadline || !after || !queue){free(timer);stop("Gesture timeout dispatch unavailable","UIGestureRecognizer");}
    metal_object_retain(state->object);after(deadline(0,(int64_t)(delay*1e9)),queue,timer,gesture_timeout);
}
static void gesture_retire(void) {
    if(gesture_callback_depth || gesture_resolving || gesture_processing)return;
    struct GestureState **slot=&active_gestures;
    while(*slot){struct GestureState *state=*slot;if(!state->mask && state->state){
        *slot=state->active_next;state->active=0;state->active_next=NULL;
        struct GestureReset *reset=malloc(sizeof(*reset));if(!reset)stop("Allocation failed","Gesture reset");
        *reset=(struct GestureReset){state,state->generation};schedule_main_function(gesture_reset,reset); /* Transfers the active-list hold to reset. */
    }else slot=&state->active_next;}
}
static void gesture_process_impl(long phase,double timestamp) {
    if(phase==0)for(size_t j=0;j<i2a_changed.count;++j){struct I2ATouch *touch=(void *)i2a_changed.items[j];unsigned index=(unsigned)(touch-i2a_touches);for(Word view=touch->view;view;view=view_state(view)->parent){struct Sequence *gestures=(void *)view_state(view)->gestures;if(gestures)for(size_t i=0;i<gestures->count;++i)gesture_track_touch(gesture_state(gestures->items[i]),index,timestamp);}}
    if(phase==0)for(struct GestureState *state=active_gestures;state;state=state->active_next)for(struct GestureState *other=active_gestures;other;other=other->active_next)
        if(state!=other && (state->mask&other->mask)){gesture_peer_add(state,other);}
    for(struct GestureState *state=active_gestures;state;state=state->active_next){if(!state->mask)continue;unsigned changed=0,ended=0;
        for(size_t i=0;i<i2a_changed.count;++i){unsigned bit=1U<<(unsigned)((struct I2ATouch *)i2a_changed.items[i]-i2a_touches);if(state->mask&bit){changed|=bit;if(phase==3 || phase==4)ended|=bit;}}
        state->delivery_mask=changed;if(!changed)continue;struct GuestPoint point=gesture_centroid(state);double elapsed=timestamp-state->last;if(elapsed>0){state->velocity.x=(point.x-state->location.x)/elapsed;state->velocity.y=(point.y-state->location.y)/elapsed;}state->last=timestamp;state->location=point;state->translation=(struct GuestPoint){point.x-state->origin.x,point.y-state->origin.y};
        double distance=hypot(state->translation.x,state->translation.y);unsigned count=gesture_touch_count(state);
        if((phase==4 && !state->custom) || !state->enabled || count>state->maximum){gesture_notify(state,state->state==1 || state->state==2 ? 4 : 5);}
        else if(state->custom){static const char *selectors[]={"touchesBegan:withEvent:","touchesMoved:withEvent:",NULL,"touchesEnded:withEvent:","touchesCancelled:withEvent:"};Word items[I2A_TOUCH_LIMIT];struct Sequence touches={.isa=external_class("_OBJC_CLASS_$_NSSet"),.items=items,.capacity=I2A_TOUCH_LIMIT};
            for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(changed&(1U<<i))items[touches.count++]=(Word)&i2a_touches[i];Method method=find_implementation(state->object,selectors[phase]);if(method)method(state->object,selectors[phase],(Word)&touches,(Word)&i2a_touch_event,0,0);
            if(phase==4)gesture_notify(state,state->state==1 || state->state==2 ? 4 : 5);
            else if(ended==state->mask && !state->state && !state->pending)gesture_notify(state,5);
        }
        else if(state->pinch || state->rotation){
            if(count==2 && !ended){unsigned a=(unsigned)__builtin_ctz(state->mask),b=(unsigned)__builtin_ctz(state->mask&~(1U<<a));struct GuestPoint p=i2a_touches[a].location,q=i2a_touches[b].location;double metric=state->pinch ? state->scale : state->rotation_value;
                if(state->pinch){if(state->initial_distance>0)state->scale=hypot(q.x-p.x,q.y-p.y)/state->initial_distance;}
                else{double angle=atan2(q.y-p.y,q.x-p.x);state->rotation_value+=remainder(angle-state->last_angle,2*M_PI);state->last_angle=angle;}
                if(elapsed>0)state->metric_velocity=((state->pinch ? state->scale : state->rotation_value)-metric)/elapsed;
                if(!state->state && phase==1 && (state->pinch ? fabs(state->scale-1)>.02 : fabs(state->rotation_value)>.02))state->pending=1;
                else if((state->state==1 || state->state==2) && phase==1)gesture_notify(state,2);
            }
            if(ended && count-(unsigned)__builtin_popcount(ended)<2)gesture_notify(state,state->state==1 || state->state==2 ? 3 : 5);
        }
        else if(state->long_press){
            if(!state->state && distance>state->movement)gesture_notify(state,5);
            if(ended && !state->state){if(state->completed_taps<state->taps && distance<=state->movement && timestamp-state->start<=gesture_tap_duration){if(ended==state->mask){++state->completed_taps;state->tap_end=timestamp;gesture_schedule_timeout(state,gesture_tap_interval);}}else gesture_notify(state,5);}
            else if(state->state==1 || state->state==2){if(ended && count-(unsigned)__builtin_popcount(ended)<state->minimum)gesture_notify(state,3);else if(phase==1)gesture_notify(state,2);}
        }
        else if(state->pan){if(state->state==0 && phase!=3 && count>=state->minimum && distance>=gesture_slop)state->pending=1;
            else if(state->state==1 || state->state==2){if(ended && count-(unsigned)__builtin_popcount(ended)<state->minimum)gesture_notify(state,3);else if(phase==1)gesture_notify(state,2);}}
        else if(state->state==0){if(distance>gesture_slop || timestamp-state->start>gesture_tap_duration)state->state=5;
            else if(ended==state->mask){if(state->peak==state->minimum){++state->completed_taps;state->tap_end=timestamp;if(state->completed_taps==state->taps)state->pending=3;else gesture_schedule_timeout(state,gesture_tap_interval);}else gesture_notify(state,5);}}
        if(state->pan && !state->state && ended && count-(unsigned)__builtin_popcount(ended)<state->minimum)gesture_notify(state,5);
        if(ended){struct GuestPoint before=state->location;state->mask&=~ended;if(state->mask){struct GuestPoint after=gesture_centroid(state);state->origin.x+=after.x-before.x;state->origin.y+=after.y-before.y;state->location=after;}}
    }
    gesture_resolve();
}
static void gesture_process_leave(void *unused) { gesture_processing=0;for(struct GestureState *s=gesture_states;s;s=s->next)s->delivery_mask=0; }
static void gesture_process(long phase,double timestamp) {
    if(gesture_processing)stop("Reentrant touch delivery","UIGestureRecognizer");gesture_processing=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=gesture_process_leave};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)gesture_process_impl(phase,timestamp);active_guest_call_boundary=call.previous;gesture_process_leave(NULL);if(failed)propagate_guest_failure();gesture_retire();
}
static void gesture_set_value(Word object,const char *selector,Word value) {
    struct GestureState *state=gesture_state(object);if(!strcmp(selector,"setDelegate:")){store_weak(&state->delegate,value);}
    else if(!strcmp(selector,"setEnabled:")){state->enabled=value!=0;if(!state->enabled){gesture_notify(state,state->state==1 || state->state==2 ? 4 : 5);gesture_resolve();touch_flush_pending();gesture_retire();}}
    else if(!strcmp(selector,"setCancelsTouchesInView:"))state->cancels=value!=0;
    else if(!strcmp(selector,"setDelaysTouchesBegan:"))state->delays_began=value!=0;
    else if(!strcmp(selector,"setDelaysTouchesEnded:"))state->delays_ended=value!=0;
    else if(!strcmp(selector,"setEdges:")){if(value&~15UL)stop("Invalid screen edges",selector);state->edges=(unsigned)value;}
    else {if((!value && !(state->long_press && !strcmp(selector,"setNumberOfTapsRequired:"))) || value>I2A_TOUCH_LIMIT)stop("Invalid gesture touch count",selector);
        if(!strcmp(selector,"setNumberOfTapsRequired:"))state->taps=(unsigned)value;else if(!strcmp(selector,"setNumberOfTouchesRequired:"))state->minimum=state->maximum=(unsigned)value;
        else if(!strcmp(selector,"setMinimumNumberOfTouches:"))state->minimum=(unsigned)value;else state->maximum=(unsigned)value;}
}
static Word gesture_get_value(Word object,const char *selector) {
    struct GestureState *state=gesture_state(object);if(!strcmp(selector,"delegate"))return load_weak(&state->delegate);if(!strcmp(selector,"view"))return state->view;if(!strcmp(selector,"state"))return state->state;
    if(!strcmp(selector,"edges"))return state->edges;
    if(!strcmp(selector,"delaysTouchesBegan"))return state->delays_began;if(!strcmp(selector,"delaysTouchesEnded"))return state->delays_ended;
    if(!strcmp(selector,"isEnabled"))return state->enabled;if(!strcmp(selector,"cancelsTouchesInView"))return state->cancels;if(!strcmp(selector,"numberOfTouches"))return gesture_touch_count(state);
    if(!strcmp(selector,"numberOfTapsRequired"))return state->taps;if(!strcmp(selector,"numberOfTouchesRequired") || !strcmp(selector,"minimumNumberOfTouches"))return state->minimum;return state->maximum;
}
static void gesture_set_state(Word object,const char *selector,Word value) {
    struct GestureState *state=gesture_state(object);unsigned old=state->state;
    if(value>5 || (!old && value==2) || (old>=3 && value) || ((old==1 || old==2) && (value==0 || value==5)))stop("Invalid recognizer state transition",selector);
    if(!old && (value==1 || value==3))state->pending=(unsigned)value;else gesture_notify(state,(unsigned)value);
    if(!gesture_processing){gesture_resolve();touch_flush_pending();gesture_retire();}
}
static double gesture_metric(Word object,const char *selector) { struct GestureState *state=gesture_state(object);return !strcmp(selector,"minimumPressDuration") ? state->duration : !strcmp(selector,"allowableMovement") ? state->movement : !strcmp(selector,"scale") ? state->scale : !strcmp(selector,"rotation") ? state->rotation_value : state->metric_velocity; }
static void gesture_set_metric(Word object,const char *selector,double value) {
    if(!isfinite(value) || (strcmp(selector,"setRotation:") && value<0))stop("Invalid recognizer metric",selector);struct GestureState *state=gesture_state(object);
    if(!strcmp(selector,"setMinimumPressDuration:"))state->duration=value;else if(!strcmp(selector,"setAllowableMovement:"))state->movement=value;
    else if(!strcmp(selector,"setRotation:"))state->rotation_value=value;else{if(value<=0)stop("Pinch scale must be positive",selector);state->initial_distance*=state->scale/value;state->scale=value;}
}
static struct GuestPoint gesture_location(Word object,const char *selector,Word view) { return touch_in_view(gesture_state(object)->location,view); }
static struct GuestPoint gesture_touch_location(Word object,const char *selector,Word index,Word view) { struct GestureState *state=gesture_state(object);for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(state->mask&(1U<<i)){if(!index--)return touch_in_view(i2a_touches[i].location,view);}stop("Gesture touch index out of range",selector);return (struct GuestPoint){0}; }
static struct GuestPoint gesture_vector(Word object,const char *selector,Word view) { struct GestureState *state=gesture_state(object);struct GuestPoint vector=!strcmp(selector,"velocityInView:") ? state->velocity : state->translation;if(!view)view=view_window(state->view);struct GuestPoint end=touch_in_view(state->location,view),start=touch_in_view((struct GuestPoint){state->location.x-vector.x,state->location.y-vector.y},view);return (struct GuestPoint){end.x-start.x,end.y-start.y}; }
static void gesture_set_translation(Word object,const char *selector,struct GuestPoint point,Word view) { struct GestureState *state=gesture_state(object);if(!view)view=view_window(state->view);if(view){struct GuestPoint end=touch_in_view(state->location,view),start={end.x-point.x,end.y-point.y};struct ViewState *target=view_state(view);start.x-=target->bounds.x;start.y-=target->bounds.y;start=ui_project_point(ui_world_matrix(view,0),start);point=(struct GuestPoint){state->location.x-start.x,state->location.y-start.y};}state->translation=point;state->origin=(struct GuestPoint){state->location.x-point.x,state->location.y-point.y}; }
static void view_remove_gesture(Word object,const char *selector,Word gesture) {
    struct GestureState *state=gesture_state(gesture);if(state->view!=object)return;
    Word held=sequence_item_reference(gesture,"retain");
    struct Sequence *array=(void *)view_state(object)->gestures;if(array)for(size_t i=0;i<array->count;++i)if(array->items[i]==gesture){sequence_remove_at(array,selector,i);break;}state->view=0;if(state->mask)gesture_notify(state,state->state==1 || state->state==2 ? 4 : 5);state->mask=0;
    if(!gesture_processing){gesture_resolve();touch_flush_pending();gesture_retire();}
    sequence_item_reference(held,"release");
}
static void view_add_gesture(Word object,const char *selector,Word gesture) {
    if(!gesture)return;struct GestureState *state=gesture_state(gesture);if(state->view==object)return;
    Word held=sequence_item_reference(gesture,"retain");
    if(state->view)view_remove_gesture(state->view,selector,gesture);struct ViewState *view=view_state(object);if(!view->gestures)view->gestures=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));sequence_add((void *)view->gestures,selector,gesture);state->view=object;
    sequence_item_reference(held,"release");
}
static Word view_gestures(Word object,const char *selector) { Word array=view_state(object)->gestures;return array ? new_array(external_class("_OBJC_CLASS_$_NSArray"),selector,((struct Sequence *)array)->items,((struct Sequence *)array)->count) : sequence_empty(external_class("_OBJC_CLASS_$_NSArray")); }
#include "transition.inc"
#include "navigation.inc"
static Method gesture_method(Word object,const char *selector,int class_receiver) {
    if(class_receiver)return NULL;Word cls=read_word(object);if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIView"))){if(!strcmp(selector,"addGestureRecognizer:"))return (Method)view_add_gesture;if(!strcmp(selector,"removeGestureRecognizer:"))return (Method)view_remove_gesture;if(!strcmp(selector,"gestureRecognizers"))return (Method)view_gestures;if(!strcmp(selector,"hitTest:withEvent:"))return (Method)touch_hit_test;if(!strcmp(selector,"pointInside:withEvent:"))return (Method)touch_point_inside;}
    if(!class_inherits(cls,external_class("_OBJC_CLASS_$_UIGestureRecognizer")))return NULL;
    if(!strcmp(selector,"initWithTarget:action:"))return (Method)gesture_init;if(!strcmp(selector,"addTarget:action:"))return (Method)gesture_add_target;if(!strcmp(selector,"removeTarget:action:"))return (Method)gesture_remove_target;
    if(!strcmp(selector,"init"))return (Method)gesture_init_plain;
    if(!strcmp(selector,"setState:"))return (Method)gesture_set_state;
    if(!strcmp(selector,"reset") || !strcmp(selector,"touchesBegan:withEvent:") || !strcmp(selector,"touchesMoved:withEvent:") || !strcmp(selector,"touchesEnded:withEvent:") || !strcmp(selector,"touchesCancelled:withEvent:"))return (Method)noop;
    if(!strcmp(selector,"requireGestureRecognizerToFail:"))return (Method)gesture_require_failure;
    if(!strcmp(selector,"canPreventGestureRecognizer:") || !strcmp(selector,"canBePreventedByGestureRecognizer:"))return (Method)gesture_can_prevent;
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIScreenEdgePanGestureRecognizer"))){if(!strcmp(selector,"edges"))return (Method)gesture_get_value;if(!strcmp(selector,"setEdges:"))return (Method)gesture_set_value;}
    const char *setters[]={"setDelegate:","setEnabled:","setCancelsTouchesInView:","setDelaysTouchesBegan:","setDelaysTouchesEnded:"};for(unsigned i=0;i<COUNT(setters);++i)if(!strcmp(selector,setters[i]))return (Method)gesture_set_value;
    const char *getters[]={"delegate","view","state","isEnabled","cancelsTouchesInView","numberOfTouches","delaysTouchesBegan","delaysTouchesEnded"};for(unsigned i=0;i<COUNT(getters);++i)if(!strcmp(selector,getters[i]))return (Method)gesture_get_value;
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UITapGestureRecognizer")) || class_inherits(cls,external_class("_OBJC_CLASS_$_UILongPressGestureRecognizer"))){if(!strcmp(selector,"setNumberOfTapsRequired:") || !strcmp(selector,"setNumberOfTouchesRequired:"))return (Method)gesture_set_value;if(!strcmp(selector,"numberOfTapsRequired") || !strcmp(selector,"numberOfTouchesRequired"))return (Method)gesture_get_value;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UILongPressGestureRecognizer"))){if(!strcmp(selector,"minimumPressDuration") || !strcmp(selector,"allowableMovement"))return (Method)gesture_metric;if(!strcmp(selector,"setMinimumPressDuration:") || !strcmp(selector,"setAllowableMovement:"))return (Method)gesture_set_metric;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIPinchGestureRecognizer")) || class_inherits(cls,external_class("_OBJC_CLASS_$_UIRotationGestureRecognizer"))){if(!strcmp(selector,"scale") || !strcmp(selector,"rotation") || !strcmp(selector,"velocity"))return (Method)gesture_metric;if(!strcmp(selector,"setScale:") || !strcmp(selector,"setRotation:"))return (Method)gesture_set_metric;}
    if(!strcmp(selector,"locationInView:"))return (Method)gesture_location;if(!strcmp(selector,"locationOfTouch:inView:"))return (Method)gesture_touch_location;
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIPanGestureRecognizer"))){if(!strcmp(selector,"translationInView:") || !strcmp(selector,"velocityInView:"))return (Method)gesture_vector;if(!strcmp(selector,"setTranslation:inView:"))return (Method)gesture_set_translation;if(!strcmp(selector,"setMinimumNumberOfTouches:") || !strcmp(selector,"setMaximumNumberOfTouches:"))return (Method)gesture_set_value;if(!strcmp(selector,"minimumNumberOfTouches") || !strcmp(selector,"maximumNumberOfTouches"))return (Method)gesture_get_value;}
    return NULL;
}
static double touch_timestamp(struct I2ATouch *touch) { return touch->timestamp; }
static double touch_force(struct I2ATouch *touch) { return touch->pressure; }
static double touch_max_force(void) { return 1; }  
static Word touch_view(struct I2ATouch *touch) { return touch->view; }
static Word touch_window(struct I2ATouch *touch) { return touch->window; }
static Word touch_phase(struct I2ATouch *touch) { return touch->phase; }
static Word touch_taps(struct I2ATouch *touch) { return touch->taps; }
static Word touch_type(struct I2ATouch *touch) { return touch->type; }
static double touch_event_time(struct I2ATouchEvent *event) { return event->timestamp; }
static Word touch_event_kind(void) { return 0; }
static Word touch_event_all(struct I2ATouchEvent *event) { return (Word)&event->all; }
static Word touch_event_filtered(struct I2ATouchEvent *event,const char *selector,Word object) {
    Word matches[I2A_TOUCH_LIMIT]; size_t count=0;
    for (size_t i=0;i<event->all.count;++i) {
        struct I2ATouch *touch=(void *)event->all.items[i];
        if ((!strcmp(selector,"touchesForView:") ? touch->view : touch->window)==object) matches[count++]=(Word)touch;
    }
    return new_array(external_class("_OBJC_CLASS_$_NSSet"),selector,matches,count);
}
static Word touch_next_responder(Word object) {
    Word cls=read_word(object);
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIWindow")))return application_object;
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIView"))){struct ViewState *view=view_state(object);return view->controller ? view->controller : view->parent;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIViewController"))){Word view=controller_loaded_view(object);return view ? view_state(view)->parent : 0;}
    if(object==application_object && app_delegate && class_inherits(read_word(app_delegate),external_class("_OBJC_CLASS_$_UIResponder")))return app_delegate;
    return 0;
}
static void touch_forward(Word object,const char *selector,Word touches,Word event) {
    for(unsigned depth=0;object && depth<128;++depth){
        Method next=find_implementation(object,"nextResponder");object=next ? next(object,"nextResponder",0,0,0,0) : 0;if(!object)return;
        Method callback=find_implementation(object,selector);if(callback && callback!=(Method)touch_forward){callback(object,selector,touches,event,0,0);return;}
    }
    if(object)stop("Cyclic touch responder chain",selector);
}
static Method ui_touch_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver || class_receiver) return NULL;
    Method transition=transition_method(object,selector);if(transition)return transition;
    Method navigation=navigation_driver_method(object,selector);if(navigation)return navigation;
    Method gesture=gesture_method(object,selector,class_receiver);if(gesture)return gesture;
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIResponder"))){
        if(!strcmp(selector,"nextResponder"))return (Method)touch_next_responder;
        if(!strcmp(selector,"touchesBegan:withEvent:") || !strcmp(selector,"touchesMoved:withEvent:") || !strcmp(selector,"touchesEnded:withEvent:") || !strcmp(selector,"touchesCancelled:withEvent:"))return (Method)touch_forward;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UITouch")) {
        if (!strcmp(selector,"locationInView:") || !strcmp(selector,"preciseLocationInView:")) return (Method)touch_location;
        if (!strcmp(selector,"previousLocationInView:") || !strcmp(selector,"precisePreviousLocationInView:")) return (Method)touch_previous;
        if (!strcmp(selector,"timestamp")) return (Method)touch_timestamp;
        if (!strcmp(selector,"force")) return (Method)touch_force;
        if (!strcmp(selector,"maximumPossibleForce")) return (Method)touch_max_force;
        if (!strcmp(selector,"view")) return (Method)touch_view;
        if (!strcmp(selector,"window")) return (Method)touch_window;
        if (!strcmp(selector,"phase")) return (Method)touch_phase;
        if (!strcmp(selector,"tapCount")) return (Method)touch_taps;
        if (!strcmp(selector,"type")) return (Method)touch_type;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UIEvent")) {
        if (!strcmp(selector,"timestamp")) return (Method)touch_event_time;
        if (!strcmp(selector,"allTouches")) return (Method)touch_event_all;
        if (!strcmp(selector,"touchesForView:") || !strcmp(selector,"touchesForWindow:")) return (Method)touch_event_filtered;
        if (!strcmp(selector,"type") || !strcmp(selector,"subtype")) return (Method)touch_event_kind;
    }
    return NULL;
}
static void touch_deliver_views(struct Sequence *touches,const char *selector) {
    for (size_t i=0;i<touches->count;++i) {
        Word view=((struct I2ATouch *)touches->items[i])->view;
        int delivered=0;
        for (size_t j=0;j<i;++j) if (((struct I2ATouch *)touches->items[j])->view==view) { delivered=1; break; }
        if (delivered || !view) continue;
        struct Sequence *group=i2a_view_groups+i;*group=*touches;group->items=i2a_view_group_items[i];group->count=0;group->owns_items=0;
        for (size_t j=i;j<touches->count;++j) if (((struct I2ATouch *)touches->items[j])->view==view) group->items[group->count++]=touches->items[j];
        Method callback=find_implementation(view,selector);
        if (!callback) stop("Missing touch responder",selector);
        callback(view,selector,(Word)group,(Word)&i2a_touch_event,0,0);
    }
}
struct TouchPacket { unsigned mask,sample_mask;long phase;double timestamp;Word widget_stream,widget_event,scene_host;struct I2ATouch samples[I2A_TOUCH_LIMIT];struct TouchPacket *next; };
static void widget_touch_decision(Word host,Word stream,Word event,int cancelled) {
    jobject owner=scene_activity_for_host(host);
    if(!owner)return;
    JNIEnv *env=attached_environment("Widget touch delivery");
    static jmethodID method;
    if(!method){
        jclass type=(*env)->GetObjectClass(env,owner);
        method=(*env)->GetMethodID(env,type,"widgetTouchDecision","(JJZ)V");
        (*env)->DeleteLocalRef(env,type);
    }
    (*env)->CallVoidMethod(env,owner,method,(jlong)stream,(jlong)event,(jboolean)cancelled);
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);stop("Android widget touch delivery failed","UIKit");}
}
static struct TouchPacket *touch_packets,*touch_packets_tail;
static unsigned touch_packet_count;
static void touch_release_idle(void) {
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){
        struct I2ATouch *touch=&i2a_touches[i];
        if(touch->active || touch->queued || touch->snapshots || !touch->held)continue;
        for(struct GestureState *s=active_gestures;s;s=s->active_next)s->tracking_mask&=~(1U<<i);
        Word view=touch->view,window=touch->window;
        touch->held=0;touch->view=touch->window=touch->widget_stream=0;
        metal_object_release(view);metal_object_release(window);
    }
}
struct TouchReplay { struct I2ATouch saved[I2A_TOUCH_LIMIT];struct I2ATouchEvent event; };
static void touch_replay_restore(void *pointer) {
    struct TouchReplay *replay=pointer;
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){int cancelled=i2a_touches[i].cancelled;i2a_touches[i]=replay->saved[i];i2a_touches[i].cancelled|=cancelled;}
    i2a_touch_event=replay->event;
}
static void touch_replay(struct TouchPacket *packet,unsigned mask,long phase) {
    static const char *selectors[]={"touchesBegan:withEvent:","touchesMoved:withEvent:",NULL,"touchesEnded:withEvent:","touchesCancelled:withEvent:"};
    struct TouchReplay replay;memcpy(replay.saved,i2a_touches,sizeof(i2a_touches));replay.event=i2a_touch_event;
    Word items[I2A_TOUCH_LIMIT],all[I2A_TOUCH_LIMIT];struct Sequence changed={.isa=external_class("_OBJC_CLASS_$_NSSet"),.items=items,.capacity=I2A_TOUCH_LIMIT};
    i2a_touch_event.timestamp=packet->timestamp;i2a_touch_event.all=(struct Sequence){.isa=changed.isa,.items=all,.capacity=I2A_TOUCH_LIMIT};
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){if((packet->sample_mask|mask)&(1U<<i)){i2a_touches[i]=packet->samples[i];all[i2a_touch_event.all.count++]=(Word)&i2a_touches[i];}
        if((mask&(1U<<i)) && !i2a_touches[i].recognizers_only){i2a_touches[i].phase=phase;items[changed.count++]=(Word)&i2a_touches[i];}}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=touch_replay_restore,.unwind_state=&replay};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)touch_deliver_views(&changed,selectors[phase]);active_guest_call_boundary=call.previous;touch_replay_restore(&replay);if(failed)propagate_guest_failure();
}
static unsigned touch_waiting(unsigned bit,long phase) {
    for(struct GestureState *state=gesture_states;state;state=state->next){
        if(!state->state && state->enabled && (state->tracking_mask&bit) && (phase==0 ? state->delays_began : phase==3 ? state->delays_ended : 0))return 1;
    }
    return 0;
}
static void touch_flush_leave(void *unused) { touch_flushing=0; }
static void touch_flush_pending(void) {
    if(touch_flushing || gesture_processing || gesture_callback_depth || gesture_resolving)return;touch_flushing=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=touch_flush_leave};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
        unsigned blocked=0;struct TouchPacket **slot=&touch_packets;touch_packets_tail=NULL;
        while(*slot){struct TouchPacket *packet=*slot;unsigned ready=0,cancel=0,drop=0;
            for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){unsigned bit=1U<<i;if(!(packet->mask&bit))continue;struct I2ATouch *touch=&i2a_touches[i];
                if(touch->cancelled){drop|=bit;if(touch->delivered){cancel|=bit;touch->delivered=0;}continue;}
                if((blocked&bit) || touch_waiting(bit,packet->phase)){blocked|=bit;continue;}
                ready|=bit;
                if(packet->phase==0)touch->delivered=1;
                else if(!touch->delivered){ready&=~bit;drop|=bit;}
                else if(packet->phase>=3)touch->delivered=0;
            }
            unsigned done=ready|drop;packet->mask&=~done;for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(done&(1U<<i))--i2a_touches[i].queued;
            if(cancel)touch_replay(packet,cancel,4);
            if(ready)touch_replay(packet,ready,packet->phase);
            if(!packet->mask){
                if(packet->widget_event)widget_touch_decision(packet->scene_host,packet->widget_stream,packet->widget_event,0);
                for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(packet->sample_mask&(1U<<i))--i2a_touches[i].snapshots;
                *slot=packet->next;free(packet);--touch_packet_count;
            }else{touch_packets_tail=packet;slot=&packet->next;}
        }
        /* A recognizer's timer can cancel a stationary, already-delivered touch. */
        unsigned cancel=0;for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(i2a_touches[i].cancelled && i2a_touches[i].delivered){cancel|=1U<<i;i2a_touches[i].delivered=0;}
        if(cancel){struct TouchPacket packet={.timestamp=i2a_touch_event.timestamp};memcpy(packet.samples,i2a_touches,sizeof(i2a_touches));touch_replay(&packet,cancel,4);}
        for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){
            struct I2ATouch *touch=&i2a_touches[i];
            if(touch->widget_stream && touch->cancelled && !touch->widget_cancel_sent){
                touch->widget_cancel_sent=1;
                widget_touch_decision(touch->scene_host,touch->widget_stream,0,1);
            }
        }
        touch_release_idle();
    }
    active_guest_call_boundary=call.previous;touch_flushing=0;if(failed)propagate_guest_failure();
}
static void touch_deliver_packet(long phase,double timestamp,Word host,Word stream,Word event) {
    if (!i2a_changed.count) {
        if(event)widget_touch_decision(host,stream,event,0);
        return;
    }
    static const char *selectors[]={"touchesBegan:withEvent:","touchesMoved:withEvent:",NULL,"touchesEnded:withEvent:","touchesCancelled:withEvent:"};
    i2a_touch_event.isa=external_class("_OBJC_CLASS_$_UIEvent"); i2a_touch_event.timestamp=timestamp;
    i2a_touch_event.all.isa=i2a_changed.isa=external_class("_OBJC_CLASS_$_NSSet");
    i2a_touch_event.all.items=i2a_all_items; i2a_touch_event.all.capacity=I2A_TOUCH_LIMIT; i2a_touch_event.all.count=0;
    ++i2a_touch_event.all.mutation; ++i2a_changed.mutation;
    Word scene=((struct I2ATouch *)i2a_changed.items[0])->scene_host;
    unsigned sampled=0;
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(i2a_touches[i].active && i2a_touches[i].scene_host==scene){
        i2a_all_items[i2a_touch_event.all.count++]=(Word)&i2a_touches[i];
        sampled|=1U<<i;
    }
    gesture_process(phase,timestamp);
    if(touch_packet_count>=512)stop("Delayed touch queue exceeded its bounded capacity","UIGestureRecognizer");
    struct TouchPacket *packet=calloc(1,sizeof(*packet));if(!packet)stop("Allocation failed","Delayed touches");packet->phase=phase;packet->timestamp=timestamp;memcpy(packet->samples,i2a_touches,sizeof(i2a_touches));
    packet->scene_host=host;packet->widget_stream=stream;packet->widget_event=event;
    packet->sample_mask=sampled;
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(sampled&(1U<<i))++i2a_touches[i].snapshots;
    for(size_t i=0;i<i2a_changed.count;++i){struct I2ATouch *touch=(void *)i2a_changed.items[i];packet->mask|=1U<<(unsigned)(touch-i2a_touches);++touch->queued;}
    if(touch_packets_tail)touch_packets_tail->next=packet;else touch_packets=packet;touch_packets_tail=packet;++touch_packet_count;touch_flush_pending();
    ++i2a_touch_deliveries[phase];
    if (render_diagnostics_requested && (phase!=1 || i2a_touch_deliveries[phase]%60==1))
        LOG("[DIAG-input] original %s changed=%lu active=%lu total=%llu",selectors[phase],i2a_changed.count,i2a_touch_event.all.count,(unsigned long long)i2a_touch_deliveries[phase]);
}
static void touch_deliver(long phase,double timestamp) { touch_deliver_packet(phase,timestamp,0,0,0); }
static void touch_cancel_view(Word root) {
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){struct I2ATouch *touch=&i2a_touches[i];
        if((!touch->active && !touch->queued) || !touch->host_root || !touch->view || !view_descendant(touch->view,"isDescendantOfView:",root))continue;
        touch->cancelled=1;
        if(touch_flushing || gesture_processing)continue;
        touch->phase=4;i2a_changed.items=i2a_changed_items;i2a_changed.capacity=I2A_TOUCH_LIMIT;i2a_changed.count=1;i2a_changed_items[0]=(Word)touch;
        touch_deliver(4,touch->timestamp);touch->active=0;
    }
    if(!touch_flushing && !gesture_processing)touch_release_idle();
}
static void touch_cancel_scene(Word host,double timestamp) {
    if ((!host || host==launch_host) && runtime_extension.cancel_touches) runtime_extension.cancel_touches();
    for(struct GestureState *state=active_gestures;state;state=state->active_next)if((!host || scene_host_for_receiver(state->view)==host) && !state->mask && !state->state)gesture_notify(state,5);
    i2a_changed.items=i2a_changed_items; i2a_changed.capacity=I2A_TOUCH_LIMIT; i2a_changed.count=0;
    for (unsigned i=0;i<I2A_TOUCH_LIMIT;++i) if ((!host || i2a_touches[i].scene_host==host) && (i2a_touches[i].active || i2a_touches[i].queued)) {
        i2a_touches[i].cancelled=1;
        i2a_touches[i].phase=4; i2a_touches[i].timestamp=timestamp;
        i2a_changed_items[i2a_changed.count++]=(Word)&i2a_touches[i];
    }
    touch_deliver(4,timestamp);
    for (unsigned i=0;i<I2A_TOUCH_LIMIT;++i) if(!host || i2a_touches[i].scene_host==host)i2a_touches[i].active=0;
    touch_flush_pending();touch_release_idle();
}
static Word touch_window_target(Word host,struct GuestPoint point,Word *window) {
    struct Sequence *candidates=(void *)sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    for(struct ViewState *v=view_states;v;v=v->next)if(class_inherits(read_word(v->object),external_class("_OBJC_CLASS_$_UIWindow")) && scene_window_host(v->object)==host && !v->hidden && v->interaction && v->alpha>.01 && (!v->controller || !view_state(v->controller)->presented))sequence_add(candidates,"Touch windows",v->object);
    for(size_t i=1;i<candidates->count;++i){Word value=candidates->items[i];size_t j=i;while(j && window_get_level(candidates->items[j-1])<window_get_level(value)){candidates->items[j]=candidates->items[j-1];--j;}candidates->items[j]=value;}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=candidates};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word result=0;
    if(!failed)for(size_t i=0;i<candidates->count;++i){Word candidate=candidates->items[i];Method tester=find_implementation(candidate,"hitTest:withEvent:");struct GuestPoint local=touch_in_view(point,candidate);result=tester ? ((Word (*)(Word,const char *,struct GuestPoint,Word))tester)(candidate,"hitTest:withEvent:",local,(Word)&i2a_touch_event) : 0;if(result){*window=candidate;break;}}
    active_guest_call_boundary=call.previous;metal_object_release((Word)candidates);if(failed)propagate_guest_failure();return result;
}
static int touch_has_gesture(Word target);
static int touch_recognizers_only(Word view) {
    if(view_state(view)->multitouch)return 0;
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)
        if(i2a_touches[i].active && i2a_touches[i].view==view)return 1;
    return 0;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_deliverTouches)(JNIEnv *env,jobject host_instance,jlong host,jint action,jint changed,jlong millis,jintArray pointers,jfloatArray coordinates) {
    if (!application_ready) return NULL;
    struct SceneScope scope=scene_scope_enter(host);
    may_unwind=1;
    int failed=setjmp(boundary);
    if (!failed) {
        double timestamp=millis*0.001;
        if (action==3) touch_cancel_scene(host,timestamp);
        else {
            jsize count=(*env)->GetArrayLength(env,pointers);
            if (count<1 || count>I2A_TOUCH_LIMIT || (*env)->GetArrayLength(env,coordinates)!=count*4) stop("Invalid touch packet","Android MotionEvent");
            jint ids[I2A_TOUCH_LIMIT]; jfloat positions[I2A_TOUCH_LIMIT*4];
            (*env)->GetIntArrayRegion(env,pointers,0,count,ids); (*env)->GetFloatArrayRegion(env,coordinates,0,count*4,positions);
            if (action==0){int active=0;for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)active|=i2a_touches[i].active && i2a_touches[i].scene_host==(Word)host;if(active)touch_cancel_scene(host,timestamp);}
            double scale=screen_scale(); if (scale<=0) scale=1;
            i2a_changed.items=i2a_changed_items; i2a_changed.capacity=I2A_TOUCH_LIMIT; i2a_changed.count=0;
            long phase=action==0 || action==5 ? 0 : action==1 || action==6 ? 3 : 1;
            for (jsize i=0;i<count;++i) {
                int selected=phase==1 || ids[i]==changed;
                if ((Word)host==launch_host && runtime_extension.filter_touch && runtime_extension.filter_touch(selected ? phase : 2,ids[i],timestamp,positions[i*4],positions[i*4+1])) continue;
                struct I2ATouch *touch=NULL;
                for (unsigned j=0;j<I2A_TOUCH_LIMIT;++j) if (i2a_touches[j].active && !i2a_touches[j].host_root && i2a_touches[j].scene_host==(Word)host && i2a_touches[j].pointer==ids[i]) { touch=&i2a_touches[j]; break; }
                if (!touch && selected && phase==0) {
                    for (unsigned j=0;j<I2A_TOUCH_LIMIT;++j) if (!i2a_touches[j].active && !i2a_touches[j].held) { touch=&i2a_touches[j]; break; }
                    if (!touch) stop("Touch capacity exceeded","Android MotionEvent");
                    memset(touch,0,sizeof(*touch)); touch->isa=external_class("_OBJC_CLASS_$_UITouch");
                    touch->scene_host=host;touch->pointer=ids[i]; touch->active=1; touch->taps=1;
                    touch->location=(struct GuestPoint){positions[i*4]/scale,positions[i*4+1]/scale};
                    Word hit=touch_window_target(host,touch->location,&touch->window);
                    if(!hit){touch->active=0;continue;}
                    touch->recognizers_only=touch_recognizers_only(hit);
                    if(touch->recognizers_only && !touch_has_gesture(hit)){touch->active=0;continue;}
                    touch->view=hit;
                    touch->view=metal_object_retain(touch->view);touch->window=metal_object_retain(touch->window);touch->held=1;
                }
                if (!touch) continue;
                touch->previous=touch->location;
                touch->location=(struct GuestPoint){positions[i*4]/scale,positions[i*4+1]/scale};
                touch->pressure=fmax(0,positions[i*4+2]); touch->timestamp=timestamp;
                touch->type=positions[i*4+3]==2 ? 2 : 0;
                touch->phase=selected ? phase : 2;
                if (selected) i2a_changed_items[i2a_changed.count++]=(Word)touch;
            }
            touch_deliver(phase,timestamp);
            if (phase==3) for (size_t i=0;i<i2a_changed.count;++i) ((struct I2ATouch *)i2a_changed_items[i])->active=0;
            touch_release_idle();
        }
    }
    may_unwind=0;scene_scope_leave(&scope);
    return failed ? (*env)->NewStringUTF(env,status) : NULL;
}

static int touch_has_gesture(Word target) {
    for(Word v=target;v;v=view_state(v)->parent){
        struct Sequence *recognizers=(void *)view_state(v)->gestures;
        for(size_t i=0;recognizers && i<recognizers->count;++i)
            if(gesture_state(recognizers->items[i])->enabled)return 1;
    }
    return 0;
}
static void touch_cancel_widget(Word stream,double timestamp) {
    i2a_changed.items=i2a_changed_items;i2a_changed.capacity=I2A_TOUCH_LIMIT;i2a_changed.count=0;
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i){
        struct I2ATouch *touch=&i2a_touches[i];
        if(touch->widget_stream!=stream || (!touch->active && !touch->queued))continue;
        touch->cancelled=1;touch->phase=4;touch->timestamp=timestamp;
        i2a_changed.items[i2a_changed.count++]=(Word)touch;
    }
    touch_deliver(4,timestamp);
    for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)if(i2a_touches[i].widget_stream==stream)i2a_touches[i].active=0;
    touch_release_idle();
}
/* A native widget may still be waiting for a previous tap when a new DOWN arrives. */
static jstring touch_deliver_host_packet(JNIEnv *env,Word host,Word root,Word stream,Word event,jint action,jint changed,jlong millis,jintArray pointers,jfloatArray coordinates) {
    struct ViewState *view=existing_view_state(root);
    if(!application_ready || (!stream && (!view || !view->host_container || !view_window(root))))return stream ? (*env)->NewStringUTF(env,"") : NULL;
    if(stream && action==0 && !gesture_states)return (*env)->NewStringUTF(env,"");
    struct SceneScope scope=scene_scope_enter(host);
    int bypass=0;
    may_unwind=1;int failed=setjmp(boundary);
    if(!failed){
        double timestamp=millis*.001,scale=screen_scale();if(scale<=0)scale=1;
        if(stream && (action==3 || !view || !view_window(root))){
            touch_cancel_widget(stream,timestamp);
            if(action==0)bypass=1;else widget_touch_decision(host,stream,0,1);
            goto view_touch_done;
        }
        if(!stream){
            int active=0;for(unsigned i=0;i<I2A_TOUCH_LIMIT;++i)active|=i2a_touches[i].active && !i2a_touches[i].widget_stream && i2a_touches[i].host_root==root;
            if(action==3 || (action==0 && active))touch_cancel_view(root);if(action==3)goto view_touch_done;
        }
        jsize count=(*env)->GetArrayLength(env,pointers);if(count<1 || count>I2A_TOUCH_LIMIT || (*env)->GetArrayLength(env,coordinates)!=count*4)stop("Invalid host touch packet","Android MotionEvent");
        jint ids[I2A_TOUCH_LIMIT];jfloat positions[I2A_TOUCH_LIMIT*4];(*env)->GetIntArrayRegion(env,pointers,0,count,ids);(*env)->GetFloatArrayRegion(env,coordinates,0,count*4,positions);
        long phase=action==0 || action==5 ? 0 : action==1 || action==6 ? 3 : 1;i2a_changed.items=i2a_changed_items;i2a_changed.capacity=I2A_TOUCH_LIMIT;i2a_changed.count=0;
        for(jsize i=0;i<count;++i){int selected=phase==1 || ids[i]==changed;struct I2ATouch *touch=NULL;
            for(unsigned j=0;j<I2A_TOUCH_LIMIT;++j)if(i2a_touches[j].active && i2a_touches[j].host_root==root && i2a_touches[j].widget_stream==stream && i2a_touches[j].pointer==ids[i]){touch=&i2a_touches[j];break;}
            struct GuestPoint local={positions[i*4]/scale+view->bounds.x,positions[i*4+1]/scale+view->bounds.y},point=view_convert_point(root,"convertPoint:toView:",local,0);
            if(!touch && selected && phase==0){Method tester=find_implementation(root,"hitTest:withEvent:");Word target=tester ? ((Word (*)(Word,const char *,struct GuestPoint,Word))tester)(root,"hitTest:withEvent:",local,(Word)&i2a_touch_event) : 0;
                if(stream && action==0 && !touch_has_gesture(target)){bypass=1;break;}
                if(!target)continue;
                int restricted=touch_recognizers_only(target);
                if(restricted && !touch_has_gesture(target))continue;
                for(unsigned j=0;j<I2A_TOUCH_LIMIT;++j)if(!i2a_touches[j].active && !i2a_touches[j].held){touch=&i2a_touches[j];break;}if(!touch)stop("Touch capacity exceeded","Host container");
                memset(touch,0,sizeof(*touch));touch->isa=external_class("_OBJC_CLASS_$_UITouch");touch->host_root=root;touch->widget_stream=stream;touch->scene_host=scene_window_host(view_window(root));touch->view=metal_object_retain(target);touch->window=metal_object_retain(view_window(root));touch->held=1;touch->recognizers_only=restricted;touch->pointer=ids[i];touch->active=1;touch->taps=1;touch->location=point;}
            if(!touch)continue;touch->previous=touch->location;touch->location=point;touch->timestamp=timestamp;touch->pressure=fmax(0,positions[i*4+2]);touch->type=positions[i*4+3]==2 ? 2 : 0;touch->phase=selected ? phase : 2;if(selected)i2a_changed_items[i2a_changed.count++]=(Word)touch;
        }
        if(!bypass)touch_deliver_packet(phase,timestamp,host,stream,event);
        if(phase==3)for(size_t i=0;i<i2a_changed.count;++i)((struct I2ATouch *)i2a_changed_items[i])->active=0;
        touch_release_idle();
    }
view_touch_done:
    may_unwind=0;scene_scope_leave(&scope);
    return failed ? (*env)->NewStringUTF(env,status) : bypass ? (*env)->NewStringUTF(env,"") : NULL;
}
static jstring touch_deliver_host(JNIEnv *env,Word root,jint action,jint changed,jlong millis,jintArray pointers,jfloatArray coordinates) {
    return touch_deliver_host_packet(env,scene_host_for_receiver(root),root,0,0,action,changed,millis,pointers,coordinates);
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_deliverWidgetTouches)(JNIEnv *env,jobject instance,jlong host,jlong root,jlong stream,jlong event,jint action,jint changed,jlong millis,jintArray pointers,jfloatArray coordinates) {
    return touch_deliver_host_packet(env,host,root,stream,event,action,changed,millis,pointers,coordinates);
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_deliverViewTouches)(JNIEnv *env,jobject instance,jlong root,jint action,jint changed,jlong millis,jintArray pointers,jfloatArray coordinates) { return touch_deliver_host(env,(Word)root,action,changed,millis,pointers,coordinates); }
