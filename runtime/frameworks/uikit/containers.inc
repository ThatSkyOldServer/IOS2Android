struct StackState { Word arranged,generated,guides;unsigned axis,distribution,alignment,dirty,generated_used;double spacing; };
struct WidgetState { unsigned kind,mode,synced;Word effect,content,date,minimum,maximum,timezone;float geometry[11];int visibility[3];Word owner; };
static struct StackState *stack_state(Word object){struct ViewState *view=view_state(object);if(!view->stack){struct StackState *s=calloc(1,sizeof(*s));if(!s)stop("Allocation failed","UIStackView");s->arranged=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));s->generated=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));s->guides=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));s->dirty=1;view->stack=s;}return view->stack;}
static void stack_changed(Word object){stack_state(object)->dirty=1;view_state(layout_root(object))->layout_managed=1;view_request_layout(object,"setNeedsLayout");}
static Word stack_init(Word object,const char *selector,struct GuestRect frame){view_init_frame(object,selector,frame);stack_state(object);return object;}
static void stack_insert(Word object,const char *selector,Word child,Word index){struct StackState *s=stack_state(object);struct Sequence *items=(void *)s->arranged;if(!child || !class_inherits(read_word(child),external_class("_OBJC_CLASS_$_UIView")) || index>items->count)stop("Invalid arranged subview",selector);if(sequence_contains(items,selector,child)){sequence_remove(items,selector,child);if(index>items->count)index=items->count;}sequence_add(items,selector,child);memmove(items->items+index+1,items->items+index,(items->count-index-1)*sizeof(Word));items->items[index]=child;view_state(child)->translates=0;view_add(object,selector,child);stack_changed(object);}
static void stack_add(Word object,const char *selector,Word child){stack_insert(object,selector,child,((struct Sequence *)stack_state(object)->arranged)->count);}
static Word stack_init_arranged(Word object,const char *selector,struct Sequence *items){stack_init(object,selector,(struct GuestRect){0});for(size_t i=0;items && i<items->count;++i)stack_add(object,selector,items->items[i]);return object;}
static void stack_remove(Word object,const char *selector,Word child){sequence_remove((void *)stack_state(object)->arranged,selector,child);stack_changed(object);}
static Word stack_get(Word object,const char *selector){struct StackState *s=stack_state(object);if(!strcmp(selector,"arrangedSubviews"))return sequence_copy((void *)s->arranged,"copy");return !strcmp(selector,"axis") ? s->axis : !strcmp(selector,"distribution") ? s->distribution : s->alignment;}
static void stack_set(Word object,const char *selector,Word value){struct StackState *s=stack_state(object);if(!strcmp(selector,"setAxis:")){if(value>1)stop("Invalid stack axis",selector);s->axis=value;}else if(!strcmp(selector,"setDistribution:")){if(value>4)stop("Invalid stack distribution",selector);s->distribution=value;}else{if(value>5 || value==2 || value==5)stop("Stack baseline alignment is not supported",selector);s->alignment=value;}stack_changed(object);}
static double stack_spacing(Word object){return stack_state(object)->spacing;}
static void stack_set_spacing(Word object,const char *selector,double spacing){if(!isfinite(spacing))stop("Invalid stack spacing",selector);stack_state(object)->spacing=spacing;stack_changed(object);}
static void stack_constraint(Word object,Word first,int attribute,int relation,Word second,int other,double multiplier,double constant,float priority){
    struct StackState *s=stack_state(object);struct Sequence *generated=(void *)s->generated;unsigned index=s->generated_used++;
    if(index<generated->count){
        struct LayoutConstraint *c=(void *)generated->items[index];other=second ? other : 0;
        if(c->first==first && c->attribute==attribute && c->relation==relation && c->second==second && c->other_attribute==other && c->multiplier==multiplier && c->constant==constant && c->priority==priority && c->active && c->owner==object)return;
        c->first=first;c->attribute=attribute;c->relation=relation;c->second=second;c->other_attribute=other;c->multiplier=multiplier;c->constant=constant;c->priority=priority;
        view_add_constraint(object,"Stack layout",(Word)c);view_request_layout(object,"Stack layout");return;
    }
    Word value=constraint_create(external_class("_OBJC_CLASS_$_NSLayoutConstraint"),"Stack layout",first,attribute,relation,second,other,multiplier,constant);
    ((struct LayoutConstraint *)value)->priority=priority;sequence_add(generated,"Stack layout",value);view_add_constraint(object,"Stack layout",value);
}
static Word stack_guide(Word object,struct Sequence *guides,unsigned index){
    if(index==guides->count)sequence_add(guides,"Stack guide",host_allocate(external_class("_OBJC_CLASS_$__UILayoutGuide")));
    Word guide=guides->items[index];view_state(guide)->translates=0;if(view_state(guide)->parent!=object)view_add(object,"Stack guide",guide);return guide;
}
static void ui_stack_prepare(Word object){
    struct StackState *s=stack_state(object);struct Sequence *items=(void *)s->arranged,*generated=(void *)s->generated,*guides=(void *)s->guides;
    /* Reuse unchanged constraints to avoid self-invalidating layout loops. */
    s->generated_used=0;unsigned guide_used=0;
    Word *visible=calloc(items->count+1,sizeof(Word));if(!visible)stop("Allocation failed","Stack layout");unsigned count=0;
    for(size_t i=0;i<items->count;++i)if(view_state(items->items[i])->parent==object && !view_state(items->items[i])->hidden)visible[count++]=items->items[i];
    int start=s->axis ? 3 : 5,end=s->axis ? 4 : 6,size=s->axis ? 8 : 7,cross_start=s->axis ? 5 : 3,cross_end=s->axis ? 6 : 4,cross_center=s->axis ? 9 : 10;
    Word first_gap=0;double initial_extent=0;
    if(count){struct GuestSize initial=view_intrinsic_for_layout(visible[0]);initial_extent=s->axis ? initial.height : initial.width;}
    for(unsigned i=0;i<count;++i){Word child=visible[i];
        stack_constraint(object,child,cross_start,1,object,cross_start,1,0,1000);stack_constraint(object,child,cross_end,-1,object,cross_end,1,0,1000);
        if(s->alignment==0 || s->alignment==1)stack_constraint(object,child,cross_start,0,object,cross_start,1,0,1000);
        if(s->alignment==0 || s->alignment==4)stack_constraint(object,child,cross_end,0,object,cross_end,1,0,1000);
        if(s->alignment==3)stack_constraint(object,child,cross_center,0,object,cross_center,1,0,1000);
        if(i==0)stack_constraint(object,child,start,0,object,start,1,0,1000);
        if(i==count-1)stack_constraint(object,child,end,0,object,end,1,0,1000);
        if(i){
            if(s->distribution==3){Word gap=stack_guide(object,guides,guide_used++);
                stack_constraint(object,gap,start,0,visible[i-1],end,1,0,1000);stack_constraint(object,child,start,0,gap,end,1,0,1000);stack_constraint(object,gap,size,1,0,0,1,s->spacing,1000);stack_constraint(object,gap,size,0,0,0,1,s->spacing,249);if(first_gap)stack_constraint(object,gap,size,0,first_gap,size,1,0,1000);else first_gap=gap;
            }else{stack_constraint(object,child,start,s->distribution==4 ? 1 : 0,visible[i-1],end,1,s->spacing,1000);
                if(s->distribution==4 && i>1){/* Equal centers using a zero-size auxiliary midpoint. */Word guide=stack_guide(object,guides,guide_used++);int center=s->axis ? 10 : 9;stack_constraint(object,guide,start,0,visible[i-2],center,1,0,1000);stack_constraint(object,guide,end,0,child,center,1,0,1000);stack_constraint(object,guide,center,0,visible[i-1],center,1,0,1000);}
            }
            if(s->distribution==1)stack_constraint(object,child,size,0,visible[0],size,1,0,1000);
            if(s->distribution==2){struct GuestSize natural=view_intrinsic_for_layout(child);double extent=s->axis ? natural.height : natural.width;if(extent>0 && initial_extent>0)stack_constraint(object,child,size,0,visible[0],size,extent/initial_extent,0,999);}
        }
    }
    while(generated->count>s->generated_used){Word value=generated->items[generated->count-1];view_remove_constraint(object,"Stack layout",value);sequence_remove(generated,"Stack layout",value);sequence_item_reference(value,"release");}
    for(size_t i=guide_used;i<guides->count;++i)if(view_state(guides->items[i])->parent==object)view_remove(guides->items[i]);
    free(visible);s->dirty=0;
}
static void view_content_priority(Word object,const char *selector,float priority,Word axis){if(axis>1 || !isfinite(priority) || priority<1 || priority>1000)stop("Invalid content priority",selector);struct ViewState *v=view_state(object);(strstr(selector,"Hugging") ? v->hugging : v->compression)[axis]=priority;v->content_priorities=1;view_invalidate_intrinsic(object,selector);}
static float view_get_content_priority(Word object,const char *selector,Word axis){if(axis>1)stop("Invalid content axis",selector);struct ViewState *v=view_state(object);return (strstr(selector,"Hugging") ? v->hugging : v->compression)[axis];}
static struct WidgetState *widget_state(Word object,unsigned kind){struct ViewState *v=view_state(object);if(!v->widget){v->widget=calloc(1,sizeof(struct WidgetState));if(!v->widget)stop("Allocation failed","UIKit widget");((struct WidgetState *)v->widget)->kind=kind;}return v->widget;}
static Word blur_style(Word cls,const char *selector,Word style){if(style>2)stop("Unsupported blur effect style",selector);struct HostObject *effect=(void *)host_allocate(cls);effect->content[0]=style;return (Word)effect;}
static Word effect_init(Word object,const char *selector,Word effect){
    struct WidgetState *s=widget_state(object,1);if(effect && !class_inherits(read_word(effect),external_class("_OBJC_CLASS_$_UIBlurEffect")))stop("Unsupported visual effect",selector);view_strong_property(&s->effect,effect);
    if(!s->content){s->content=view_init_frame(host_allocate(external_class("_OBJC_CLASS_$_UIView")),selector,view_state(object)->bounds);view_state(s->content)->translates=0;view_state(s->content)->autoresizing=18;view_add(object,selector,s->content);
        const int attributes[]={1,3,7,8};for(unsigned i=0;i<COUNT(attributes);++i)view_add_constraint(object,selector,constraint_create(external_class("_OBJC_CLASS_$_NSLayoutConstraint"),selector,s->content,attributes[i],0,object,attributes[i],1,0));
    }
    s->synced=0;ui_widget_sync(object);return object;
}
static Word effect_get(Word object,const char *selector){struct WidgetState *s=widget_state(object,1);if(!s->content)effect_init(object,selector,0);return !strcmp(selector,"contentView") ? s->content : s->effect;}
static Word effect_init_frame(Word object,const char *selector,struct GuestRect frame){view_init_frame(object,selector,frame);return effect_init(object,selector,0);}
static Word picker_init(Word object,const char *selector,struct GuestRect frame){view_init_frame(object,selector,frame);struct WidgetState *s=widget_state(object,2);control_state(object);s->date=date_init(host_allocate(external_class("_OBJC_CLASS_$_NSDate")));return object;}
static Word picker_get(Word object,const char *selector){struct WidgetState *s=widget_state(object,2);if(!strcmp(selector,"date"))return s->date;if(!strcmp(selector,"minimumDate"))return s->minimum;if(!strcmp(selector,"maximumDate"))return s->maximum;if(!strcmp(selector,"timeZone"))return s->timezone;return s->mode;}
static void picker_set(Word object,const char *selector,Word value){struct WidgetState *s=widget_state(object,2);if(!strcmp(selector,"setDatePickerMode:")){if(value>2)stop("Countdown date picker is not supported",selector);s->mode=value;}
    else {Word *slot=!strncmp(selector,"setDate:",8) ? &s->date : !strcmp(selector,"setMinimumDate:") ? &s->minimum : !strcmp(selector,"setMaximumDate:") ? &s->maximum : &s->timezone;view_strong_property(slot,value);}
    if(s->date){double date=date_seconds(s->date);if(s->minimum)date=fmax(date,date_seconds(s->minimum));if(s->maximum)date=fmin(date,date_seconds(s->maximum));if(date!=date_seconds(s->date))s->date=date_epoch(external_class("_OBJC_CLASS_$_NSDate"),selector,date);}s->synced=0;ui_widget_sync(object);view_invalidate_intrinsic(object,selector);
}
static struct GuestSize ui_widget_intrinsic(Word object){struct WidgetState *s=view_state(object)->widget;if(s && s->kind==2)return (struct GuestSize){320,s->mode==2 ? 260 : 216};return (struct GuestSize){-1,-1};}
static void ui_widget_sync(Word object){
    struct ViewState *v=view_state(object);struct WidgetState *s=v->widget;if(!s)return;float geometry[11];int visibility[3];Word owner=view_host_geometry(object,geometry,visibility);visibility[0]&=view_window(object)!=0;visibility[2]&=!v->control || control_state(object)->enabled;
    if(s->synced && s->owner==owner && !memcmp(s->geometry,geometry,sizeof(geometry)) && !memcmp(s->visibility,visibility,sizeof(visibility)))return;
    JNIEnv *env=attached_environment("UIKit widget update");jclass cls=host_class_local(env);static jmethodID sync;if(!sync)sync=(*env)->GetMethodID(env,cls,"syncGuestWidget","(JJII[F[DJLjava/lang/String;IZ)V");
    double data[]={s->date ? date_seconds(s->date) : 0,s->minimum ? date_seconds(s->minimum) : NAN,s->maximum ? date_seconds(s->maximum) : NAN};jfloatArray frame=(*env)->NewFloatArray(env,11);(*env)->SetFloatArrayRegion(env,frame,0,11,geometry);jdoubleArray values=(*env)->NewDoubleArray(env,3);(*env)->SetDoubleArrayRegion(env,values,0,3,data);
    struct HostObject *zone=(void *)s->timezone;jstring name=zone ? http_java_string(env,zone->content[0]) : NULL;int offset=zone && zone->content[2]==2 ? (int)zone->content[1] : INT32_MIN;
    int mode=s->kind==1 ? s->effect ? (int)((struct HostObject *)s->effect)->content[0] : -1 : (int)s->mode;
    host_call_void(env,sync,(jlong)object,(jlong)owner,(jint)s->kind,(jint)mode,frame,values,(jlong)view_window(object),name,(jint)offset,(jboolean)(visibility[0] && visibility[2]));
    if(name)(*env)->DeleteLocalRef(env,name);(*env)->DeleteLocalRef(env,frame);(*env)->DeleteLocalRef(env,values);(*env)->DeleteLocalRef(env,cls);if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);stop("Android widget update failed","UIKit");}
    s->owner=owner;s->synced=1;memcpy(s->geometry,geometry,sizeof(geometry));memcpy(s->visibility,visibility,sizeof(visibility));
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_completeDatePicker)(JNIEnv *env,jobject instance,jlong token,jdouble seconds){may_unwind=1;snprintf(stage,sizeof(stage),"UIDatePicker value changed");int failed=setjmp(boundary);if(!failed){struct WidgetState *s=widget_state(token,2);s->date=date_epoch(external_class("_OBJC_CLASS_$_NSDate"),"Date picker value",seconds);s->synced=0;control_send_events(token,"sendActionsForControlEvents:",4096);}may_unwind=0;return failed ? (*env)->NewStringUTF(env,status) : NULL;}
static Method ui_containers_method(Word object,const char *selector,const char *receiver,int class_receiver){
    if(!receiver)return NULL;Word cls=class_receiver ? object : read_word(object);
    if(class_receiver){if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIBlurEffect")) && !strcmp(selector,"effectWithStyle:"))return (Method)blur_style;return NULL;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIView"))){if(!strcmp(selector,"setContentHuggingPriority:forAxis:") || !strcmp(selector,"setContentCompressionResistancePriority:forAxis:"))return (Method)view_content_priority;if(!strcmp(selector,"contentHuggingPriorityForAxis:") || !strcmp(selector,"contentCompressionResistancePriorityForAxis:"))return (Method)view_get_content_priority;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIStackView"))){if(!strcmp(selector,"initWithFrame:"))return (Method)stack_init;if(!strcmp(selector,"initWithArrangedSubviews:"))return (Method)stack_init_arranged;if(!strcmp(selector,"addArrangedSubview:"))return (Method)stack_add;if(!strcmp(selector,"insertArrangedSubview:atIndex:"))return (Method)stack_insert;if(!strcmp(selector,"removeArrangedSubview:"))return (Method)stack_remove;if(!strcmp(selector,"axis") || !strcmp(selector,"distribution") || !strcmp(selector,"alignment") || !strcmp(selector,"arrangedSubviews"))return (Method)stack_get;if(!strcmp(selector,"setAxis:") || !strcmp(selector,"setDistribution:") || !strcmp(selector,"setAlignment:"))return (Method)stack_set;if(!strcmp(selector,"spacing"))return (Method)stack_spacing;if(!strcmp(selector,"setSpacing:"))return (Method)stack_set_spacing;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIVisualEffectView"))){if(!strcmp(selector,"initWithFrame:"))return (Method)effect_init_frame;if(!strcmp(selector,"initWithEffect:") || !strcmp(selector,"setEffect:"))return (Method)effect_init;if(!strcmp(selector,"contentView") || !strcmp(selector,"effect"))return (Method)effect_get;}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIDatePicker"))){if(!strcmp(selector,"initWithFrame:"))return (Method)picker_init;if(!strcmp(selector,"date") || !strcmp(selector,"minimumDate") || !strcmp(selector,"maximumDate") || !strcmp(selector,"datePickerMode") || !strcmp(selector,"timeZone"))return (Method)picker_get;if(!strcmp(selector,"setDate:") || !strcmp(selector,"setDate:animated:") || !strcmp(selector,"setMinimumDate:") || !strcmp(selector,"setMaximumDate:") || !strcmp(selector,"setDatePickerMode:") || !strcmp(selector,"setTimeZone:"))return (Method)picker_set;}
    return NULL;
}
