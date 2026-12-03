/* Activity instances are main-thread bindings. Only the session survives configuration changes. */
static struct SceneBinding *scene_allocate_binding(const char *identifier) {
    struct SceneBinding *binding=calloc(1,sizeof(*binding));
    if(!binding)return NULL;
    binding->identifier=strdup(identifier);
    if(!binding->identifier){free(binding);return NULL;}
    binding->state=2;
    binding->next=scene_bindings;
    scene_bindings=binding;
    return binding;
}
static void scene_forget_binding(struct SceneBinding *binding) {
    struct SceneBinding **slot=&scene_bindings;
    while(*slot && *slot!=binding)slot=&(*slot)->next;
    if(*slot)*slot=binding->next;
    metal_object_release(binding->user_activity);
    metal_object_release(binding->session);
    if(binding->saved)plist_free(binding->saved);
    free(binding->identifier);
    free(binding);
}
static void scene_update_application(void) {
    int state=2;
    struct SceneBinding *active=scene_binding(active_scene_host);
    for(struct SceneBinding *b=scene_bindings;b;b=b->next){
        if(!b->host)continue;
        if(b->state<state)state=b->state;
        if(!active || b->state<active->state)active=b;
    }
    active_scene_host=active ? active->host : 0;
    if(multiple_scenes || attached_scene(active)){
        struct WindowScene *scene=attached_scene(active);
        key_window=scene ? scene->key : 0;
        root_controller=key_window ? view_state(key_window)->controller : 0;
    }
    application_lifecycle_transition(state);
}
static void scene_disconnect(struct SceneBinding *binding,int discard) {
    struct WindowScene *scene=attached_scene(binding);
    struct SceneSession *session=(void *)binding->session;
    if(scene){
        ui_scene_lifecycle(scene,2);
        scene->activation=-1;
        Method disconnect=scene->delegate ? find_implementation(scene->delegate,"sceneDidDisconnect:") : NULL;
        if(disconnect)disconnect(scene->delegate,"sceneDidDisconnect:",(Word)scene,0,0,0);
        platform_notification("UISceneDidDisconnectNotification",(Word)scene,0);
        for(struct ViewState *v=view_states;v;v=v->next){
            if(v->window_scene!=(Word)scene)continue;
            window_set_hidden(v->object,"Scene disconnection",1);
            if(key_window==v->object)window_resign_key(v->object,"Scene disconnection");
            store_strong(&v->window_scene,0);
        }
        scene->host=0;scene->key=0;
        store_strong(&scene->delegate,0);
        store_strong(&session->scene,0);
    }
    if(discard && session){
        binding->discarding=1;
        Method discarded=app_delegate ? find_implementation(app_delegate,"application:didDiscardSceneSessions:") : NULL;
        if(discarded){
            Word set=metal_object_autorelease(new_array(external_class("_OBJC_CLASS_$_NSSet"),"Discarded scenes",&binding->session,1));
            discarded(app_delegate,"application:didDiscardSceneSessions:",application_object,set,0,0);
        }
    }
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_bindSceneHost)(JNIEnv *env,jobject instance,jlong host,jstring identifier,jint state,jboolean external_display) {
    if(!identifier || host<=0 || state<0 || state>2)return (*env)->NewStringUTF(env,"Invalid scene host");
    if(!host_activity_class){
        jclass cls=(*env)->FindClass(env,"local/ios/host/HostActivity");
        if(!cls)return NULL;
        host_activity_class=(*env)->NewGlobalRef(env,cls);
        (*env)->DeleteLocalRef(env,cls);
        if(!host_activity_class)return NULL;
    }
    const char *name=(*env)->GetStringUTFChars(env,identifier,NULL);
    if(!name)return NULL;
    struct SceneBinding *binding=scene_named(name);
    if(!binding)binding=scene_allocate_binding(name);
    (*env)->ReleaseStringUTFChars(env,identifier,name);
    if(!binding || binding->host)return (*env)->NewStringUTF(env,"Unable to bind scene identity");
    binding->instance=(*env)->NewGlobalRef(env,instance);
    if(!binding->instance)return NULL;
    binding->host=host;binding->state=state;
    binding->external_display=external_display;
    binding->restore_legacy_windows=application_ready && !launch_host;
    if(!launch_host || !scene_binding(launch_host)){launch_host=host;if(java_vm)replace_process_host(env,instance);}
    return NULL;
}
static void restore_legacy_windows(void) {
    for(struct LabelState *label=label_states;label;label=label->next)label->synced=0;
    for(struct ViewState *view=view_states;view;view=view->next){
        view->composition_synced=0;
        if(view->control)((struct ControlState *)view->control)->synced=0;
        if(view->web)((struct WebState *)view->web)->synced=0;
        if(view->table)((struct TableState *)view->table)->synced=0;
        if(view->widget)((struct WidgetState *)view->widget)->synced=0;
        if(view->input){
            struct TextFieldState *field=view->input;
            field->synced=0;++field->revision;
        }
        if(view->composition)((struct LayerState *)view->composition)->dirty=1;
    }
    for(struct ViewState *view=view_states;view;view=view->next){
        if(view->hidden || !class_inherits(read_word(view->object),external_class("_OBJC_CLASS_$_UIWindow")))continue;
        view_sync_subtree(view->object);
        window_schedule_presentation(view->object);
    }
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_connectSceneHost)(JNIEnv *env,jobject instance,jlong host) {
    struct SceneBinding *binding=scene_binding(host);
    if(!binding)return (*env)->NewStringUTF(env,"Missing scene host");
    struct SceneScope scope=scene_scope_enter(host);
    may_unwind=1;int failed=setjmp(boundary);
    if(!failed){
        if(application_ready && (host==(jlong)launch_host || multiple_scenes))scene_connect_binding(binding);
        if(binding->restore_legacy_windows && !scene_info(bundle_info(),"UIApplicationSceneManifest"))restore_legacy_windows();
        binding->restore_legacy_windows=0;
        scene_update_application();
    }else binding->connecting=0;
    may_unwind=0;scene_scope_leave(&scope);
    return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_resizeSceneHost)(JNIEnv *env,jobject instance,jlong host,jint width,jint height,jfloat scale) {
    struct SceneBinding *b=scene_binding(host);
    if(!b || width<=0 || height<=0 || scale<=0)return NULL;
    if(b->width==width && b->height==height && b->scale==scale)return NULL;
    struct WindowScene *scene=attached_scene(b);
    struct GuestRect previous;
    // The first surface size can arrive before UIKit publishes its display snapshot.
    if(scene)previous=scene_bounds(b);
    b->width=width;b->height=height;b->scale=scale;
    if(!scene)return NULL;
    struct GuestRect next=scene_bounds(b);
    struct SceneScope scope=scene_scope_enter(host);
    may_unwind=1;int failed=setjmp(boundary);
    if(!failed){
        for(struct ViewState *v=view_states;v;v=v->next){
            if(v->window_scene==(Word)scene && !memcmp(&v->frame,&previous,sizeof(previous)))
                view_set_frame(v->object,"Window scene resize",next);
        }
    }
    may_unwind=0;scene_scope_leave(&scope);
    return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_updateSceneHost)(JNIEnv *env,jobject instance,jlong host,jint state) {
    struct SceneBinding *binding=scene_binding(host);
    if(!binding || state<0 || state>2)return NULL;
    int previous=binding->state;
    binding->state=state;
    struct SceneScope scope=scene_scope_enter(host);
    may_unwind=1;int failed=setjmp(boundary);
    if(!failed){
        if(state==0 && (previous!=0 || !active_scene_host))active_scene_host=host;
        ui_scene_lifecycle(attached_scene(binding),state);
        scene_update_application();
    }
    may_unwind=0;scene_scope_leave(&scope);
    return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
JNIEXPORT void JNICALL HOST_JNI(HostActivity_focusSceneHost)(JNIEnv *env,jobject instance,jlong host) {
    struct SceneBinding *binding=scene_binding(host);
    if(!binding || binding->state!=0)return;
    active_scene_host=host;
    struct WindowScene *scene=attached_scene(binding);
    if(scene){
        key_window=scene->key;
        root_controller=key_window ? view_state(key_window)->controller : 0;
    }
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_unbindSceneHost)(JNIEnv *env,jobject instance,jlong host,jboolean discard) {
    struct SceneBinding *binding=scene_binding(host);
    if(!binding)return NULL;
    struct SceneScope scope=scene_scope_enter(host);
    may_unwind=1;int failed=setjmp(boundary);
    if(!failed)scene_disconnect(binding,discard);
    scene_scope_leave(&scope);
    binding->host=0;binding->state=2;binding->connecting=0;
    (*env)->DeleteGlobalRef(env,binding->instance);binding->instance=NULL;
    if(discard || !binding->session)scene_forget_binding(binding);
    if(active_scene_host==(Word)host)active_scene_host=0;
    if(launch_host==(Word)host){
        launch_host=0;
        for(struct SceneBinding *b=scene_bindings;b;b=b->next)if(b->instance){launch_host=b->host;break;}
        replace_process_host(env,launch_host ? scene_binding(launch_host)->instance : NULL);
    }
    if(!failed){
        failed=setjmp(boundary);
        if(!failed)scene_update_application();
    }
    may_unwind=0;return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
static void scene_request_error(Word block,const char *operation,const char *message) {
    if(!block)return;
    Word info=empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set((void *)info,operation,copy_string(message),copy_string("NSLocalizedDescription"));
    Word error=error_with_domain(external_class("_OBJC_CLASS_$_NSError"),operation,copy_string("UISceneErrorDomain"),1,info);
    ((void (*)(Word,Word))read_word(block+16))(block,error);
}
static int scene_task_call(const char *method,const char *identifier,int existing,Word error) {
    JNIEnv *env=attached_environment(method);
    int open=!strcmp(method,"openSceneTask");
    jobject host=scene_activity_for_host(callback_scene_host ? callback_scene_host : active_scene_host);
    if(!host)host=scene_activity_for_host(launch_host);
    if(!host){scene_request_error(error,method,"No Activity is available");return 0;}
    jclass cls=(*env)->GetObjectClass(env,host);
    jmethodID action=(*env)->GetMethodID(env,cls,method,open ? "(Ljava/lang/String;Z)Ljava/lang/String;" : "(Ljava/lang/String;)Ljava/lang/String;");
    jstring name=(*env)->NewStringUTF(env,identifier);
    jstring failure=open ? (*env)->CallObjectMethod(env,host,action,name,(jboolean)existing) : (*env)->CallObjectMethod(env,host,action,name);
    (*env)->DeleteLocalRef(env,name);(*env)->DeleteLocalRef(env,cls);
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);scene_request_error(error,method,"Android scene task operation failed");return 0;}
    if(!failure)return 1;
    char detail[256];const char *text=(*env)->GetStringUTFChars(env,failure,NULL);
    snprintf(detail,sizeof(detail),"%s",text ? text : "Android scene task unavailable");
    if(text)(*env)->ReleaseStringUTFChars(env,failure,text);
    (*env)->DeleteLocalRef(env,failure);scene_request_error(error,method,detail);return 0;
}
static struct SceneBinding *scene_for_session(Word session) {
    for(struct SceneBinding *b=scene_bindings;b;b=b->next)if(b->session==session && !b->discarding)return b;
    return NULL;
}
static void scene_request_activation(Word app,const char *selector,Word session,Word user_activity,Word options,Word error) {
    if(gettid()!=getpid())stop("Scene activation requires the main thread",selector);
    struct SceneBinding *binding=session ? scene_for_session(session) : NULL;
    if(session && !binding){scene_request_error(error,selector,"Unknown scene session");return;}
    if(!session && !multiple_scenes){scene_request_error(error,selector,"Application does not support multiple scenes");return;}
    if(!binding){Word name=process_unique(app,selector);binding=scene_allocate_binding(string_bytes(name,selector));}
    if(!binding){scene_request_error(error,selector,"Could not allocate a scene session");return;}
    if(!attached_scene(binding))store_strong(&binding->user_activity,user_activity);
    if(!scene_task_call("openSceneTask",binding->identifier,session!=0,error)){if(!session)scene_forget_binding(binding);return;}
    struct WindowScene *scene=attached_scene(binding);
    if(scene && user_activity && scene->delegate){Method resume=find_implementation(scene->delegate,"scene:continueUserActivity:");if(resume)resume(scene->delegate,"scene:continueUserActivity:",(Word)scene,user_activity,0,0);}
}
static void scene_request_destruction(Word app,const char *selector,Word session,Word options,Word error) {
    if(gettid()!=getpid())stop("Scene destruction requires the main thread",selector);
    struct SceneBinding *binding=scene_for_session(session);
    if(!binding){scene_request_error(error,selector,"Unknown scene session");return;}
    if(scene_task_call("closeSceneTask",binding->identifier,0,error) && !binding->host){
        scene_disconnect(binding,1);scene_forget_binding(binding);
    }
}
static Word scene_supports_multiple(void) { return multiple_scenes; }
static Method scene_request_method(const char *selector) {
    if(!strcmp(selector,"supportsMultipleScenes"))return (Method)scene_supports_multiple;
    if(!strcmp(selector,"requestSceneSessionActivation:userActivity:options:errorHandler:"))return (Method)scene_request_activation;
    if(!strcmp(selector,"requestSceneSessionDestruction:options:errorHandler:"))return (Method)scene_request_destruction;
    return NULL;
}
