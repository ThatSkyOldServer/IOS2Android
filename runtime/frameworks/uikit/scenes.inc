/* Session identity survives Surface and Activity replacement. */
struct SceneConfiguration { Word isa,name,role,scene_class,delegate_class,storyboard; };
struct SceneSession { Word isa,identifier,role,configuration,scene,user_info,restoration; };
struct WindowScene { Word isa,session,delegate;long activation;Word host,key; };
struct SceneBinding {
    char *identifier;
    Word host,session,user_activity;
    int state,width,height,connecting,discarding;
    int restore_legacy_windows,external_display;
    double scale;
    jobject instance;
    plist_t saved;
    struct SceneBinding *next;
};
static struct SceneBinding *scene_bindings;
static int multiple_scenes;
static struct SceneBinding *scene_binding(Word host) {
    for(struct SceneBinding *b=scene_bindings;b;b=b->next)if(host && b->host==host)return b;
    return NULL;
}
static struct SceneBinding *scene_named(const char *identifier) {
    for(struct SceneBinding *b=scene_bindings;b;b=b->next)if(!strcmp(identifier,b->identifier))return b;
    return NULL;
}
static jobject scene_activity_for_host(Word host) {
    if(gettid()!=getpid())return NULL;
    struct SceneBinding *b=scene_binding(host);
    return b ? b->instance : NULL;
}
static struct WindowScene *attached_scene(struct SceneBinding *b) {
    return b && b->session ? (void *)((struct SceneSession *)b->session)->scene : NULL;
}
static void scene_session_destroy(Word object) {
    struct SceneSession *session=(void *)object;
    Word fields[]={session->identifier,session->role,session->configuration,session->scene,session->user_info,session->restoration};
    for(size_t i=0;i<COUNT(fields);++i)metal_object_release(fields[i]);
    free(session);
}
static void scene_native_dispose(Word object) {
    if(!class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIScene")))return;
    struct WindowScene *scene=(void *)object;
    store_strong(&scene->delegate,0);
    store_strong(&scene->session,0);
}
static void window_scene_destroy(Word object) {
    scene_native_dispose(object);
    free((void *)object);
}
static Word window_scene_init(Word object,const char *selector,Word session,Word options) {
    struct WindowScene *scene=(void *)object;
    struct SceneBinding *binding=scene_bindings;
    while(binding && binding->session!=session)binding=binding->next;
    if(!session || !binding || !binding->host)stop("Missing scene session",selector);
    store_strong(&scene->session,session);
    scene->host=binding->host;
    scene->activation=-1;
    return object;
}
static void scene_configuration_destroy(Word object) {
    struct SceneConfiguration *config=(void *)object;
    metal_object_release(config->name);metal_object_release(config->role);metal_object_release(config->storyboard);free(config);
}
static Word scene_window_host(Word window) {
    struct ViewState *v=window ? existing_view_state(window) : NULL;
    return v && v->window_scene ? ((struct WindowScene *)v->window_scene)->host : launch_host;
}
static Word scene_host_for_receiver(Word object) {
    for(struct ViewState *v=existing_view_state(object);v;v=v->parent ? existing_view_state(v->parent) : NULL){
        if(v->window_scene)return ((struct WindowScene *)v->window_scene)->host;
        if(v->owner_window)return scene_window_host(v->owner_window);
    }
    return callback_scene_host;
}
static void scene_store_key(Word window,int make_key) {
    struct WindowScene *scene=(void *)view_state(window)->window_scene;
    if(scene && (make_key || scene->key==window))scene->key=make_key ? window : 0;
}
static Word scene_key_for_window(Word window) {
    struct WindowScene *scene=(void *)view_state(window)->window_scene;
    return scene ? scene->key : key_window;
}
static void scene_activity_restore(struct SceneBinding *,struct SceneSession *);
static Word scene_connection_options(Word);
static Word scene_property(Word object,const char *selector) {
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIScene"))){struct WindowScene *scene=(void *)object;
        if(!strcmp(selector,"session"))return scene->session;if(!strcmp(selector,"delegate"))return scene->delegate;if(!strcmp(selector,"activationState"))return scene->activation;if(!strcmp(selector,"keyWindow"))return scene->key;
        if(!strcmp(selector,"screen"))return main_screen(external_class("_OBJC_CLASS_$_UIScreen"));if(!strcmp(selector,"coordinateSpace"))return main_screen(external_class("_OBJC_CLASS_$_UIScreen"));
        if(!strcmp(selector,"windows")){Word result=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));for(struct ViewState *v=view_states;v;v=v->next)if(v->window_scene==object && class_inherits(read_word(v->object),external_class("_OBJC_CLASS_$_UIWindow")))sequence_add((void *)result,selector,v->object);return metal_object_autorelease(result);}
    }else if(read_word(object)==external_class("_OBJC_CLASS_$_UISceneSession")){struct SceneSession *session=(void *)object;
        if(!strcmp(selector,"persistentIdentifier"))return session->identifier;if(!strcmp(selector,"role"))return session->role;if(!strcmp(selector,"configuration"))return session->configuration;if(!strcmp(selector,"scene"))return session->scene;if(!strcmp(selector,"userInfo"))return session->user_info;if(!strcmp(selector,"stateRestorationActivity"))return session->restoration;
    }else{struct SceneConfiguration *configuration=(void *)object;if(!strcmp(selector,"name"))return configuration->name;if(!strcmp(selector,"role"))return configuration->role;if(!strcmp(selector,"sceneClass"))return configuration->scene_class;if(!strcmp(selector,"delegateClass"))return configuration->delegate_class;if(!strcmp(selector,"storyboard"))return configuration->storyboard;}
    return 0;
}
static Word scene_info(Word dictionary,const char *key) {
    if(!dictionary)return 0;
    Word name=copy_string(key);
    Word value=map_get((void *)dictionary,"Scene manifest",name);
    metal_object_release(name);
    return value;
}
static Word scene_manifest_configuration(Word role,Word name) {
    Word manifest=scene_info(bundle_info(),"UIApplicationSceneManifest");
    Word configurations=scene_info(manifest,"UISceneConfigurations");
    Word entries=configurations ? map_get((void *)configurations,"Scene role",role) : 0;
    if(!entries)return 0;
    struct ArrayView choices=array_view(entries,"Scene configurations");
    for(size_t i=0;i<choices.count;++i){
        Word entry=array_view_at(&choices,i,"Scene configurations");
        Word candidate=scene_info(entry,"UISceneConfigurationName");
        if(!name || (candidate && !strcmp(string_bytes(name,"Scene name"),string_bytes(candidate,"Scene name"))))return entry;
    }
    return 0;
}
static void scene_read_manifest(void) {
    Word manifest=scene_info(bundle_info(),"UIApplicationSceneManifest");
    Word supports=scene_info(manifest,"UIApplicationSupportsMultipleScenes");
    multiple_scenes=supports && numeric_integer((void *)supports);
}
static Word scene_configuration_init(Word object,const char *selector,Word name,Word role) {
    if(!metal_object_lifetime(object) && read_word(object)==external_class("_OBJC_CLASS_$_UISceneConfiguration"))allocation_lifetime_init(object,scene_configuration_destroy,MANAGED_ASSOCIATIONS);
    struct SceneConfiguration *value=(void *)object;
    value->role=role ? text_copy(role,"copy") : copy_string("UIWindowSceneSessionRoleApplication");
    Word entry=scene_manifest_configuration(value->role,name);
    if(!name)name=scene_info(entry,"UISceneConfigurationName");
    value->name=name ? text_copy(name,"copy") : 0;
    Word scene_class=scene_info(entry,"UISceneClassName"),delegate=scene_info(entry,"UISceneDelegateClassName");
    value->scene_class=scene_class ? class_from_string(scene_class) : external_class("_OBJC_CLASS_$_UIWindowScene");
    if(!value->scene_class)stop("Unknown scene class",string_bytes(scene_class,selector));
    if(delegate){
        value->delegate_class=class_from_string(delegate);
        if(!value->delegate_class)stop("Unknown scene delegate",string_bytes(delegate,selector));
    }
    Word storyboard=scene_info(entry,"UISceneStoryboardFile");
    if(storyboard)value->storyboard=storyboard_create(external_class("_OBJC_CLASS_$_UIStoryboard"),selector,storyboard,(Word)&bundle);
    return object;
}
static Word scene_configuration_create(Word cls,const char *selector,Word name,Word role) { struct SceneConfiguration *value=calloc(1,sizeof(*value));if(!value)stop("Allocation failed",selector);value->isa=cls;return scene_configuration_init((Word)value,selector,name,role); }
static void scene_configuration_set(Word object,const char *selector,Word value) {
    struct SceneConfiguration *configuration=(void *)object;if(!strcmp(selector,"setSceneClass:"))configuration->scene_class=value;else if(!strcmp(selector,"setDelegateClass:"))configuration->delegate_class=value;else store_strong(&configuration->storyboard,value);
}
static void scene_set_delegate(Word object,const char *selector,Word delegate) { store_strong(&((struct WindowScene *)object)->delegate,delegate); }
static Word scene_connection_option(Word object,const char *selector) {
    if(!strcmp(selector,"userActivities"))return ((struct HostObject *)object)->content[0];
    if(!strcmp(selector,"URLContexts"))return metal_object_autorelease(sequence_empty(external_class("_OBJC_CLASS_$_NSSet")));
    return 0;
}
static void scene_session_user_info(Word object,const char *selector,Word info) { if(info && !class_inherits(read_word(info),external_class("_OBJC_CLASS_$_NSDictionary")))stop("Invalid scene session user info",selector);store_strong(&((struct SceneSession *)object)->user_info,info); }
static Word scene_collection(Word object,const char *selector) {
    int connected=!strcmp(selector,"connectedScenes");
    Word set=sequence_empty(external_class("_OBJC_CLASS_$_NSSet"));
    for(struct SceneBinding *b=scene_bindings;b;b=b->next){
        Word value=connected ? (Word)attached_scene(b) : b->session;
        if(value && !b->discarding)sequence_add((void *)set,selector,value);
    }
    return metal_object_autorelease(set);
}
static Word window_scene(Word object) { return view_state(object)->window_scene; }
static void window_set_scene(Word object,const char *selector,Word scene) {
    if(scene && !class_inherits(read_word(scene),external_class("_OBJC_CLASS_$_UIWindowScene")))stop("UIWindow requires a window scene",selector);
    struct SceneBinding *b=scene_bindings;
    while(b && (Word)attached_scene(b)!=scene)b=b->next;
    if(scene && !b)stop("Scene has no Android activity",selector);
    struct ViewState *v=view_state(object);
    if(v->window_scene==scene)return;
    if(v->window_scene && !v->hidden)window_set_hidden(object,selector,1);
    store_strong(&v->window_scene,scene);
    if(scene)view_sync_subtree(object);
}
static struct GuestRect scene_bounds(struct SceneBinding *b) {
    if(b && b->width>0 && b->height>0 && b->scale>0)return (struct GuestRect){0,0,b->width/b->scale,b->height/b->scale};
    return screen_bounds();
}
static Word window_init_scene(Word object,const char *selector,Word scene) { window_set_scene(object,selector,scene);return view_init_frame(object,selector,scene_bounds(scene_binding(scene_window_host(object)))); }
static void ui_scene_lifecycle(struct WindowScene *main_scene,int next) {
    if(!main_scene || main_scene->activation==next)return;
    int previous=main_scene->activation;
    Word delegate=main_scene->delegate;const char *before=previous==0 ? "sceneWillResignActive:" : (previous==2 || previous==-1) && next!=2 ? "sceneWillEnterForeground:" : NULL;
    if(before){main_scene->activation=1;Method method=delegate ? find_implementation(delegate,before) : NULL;if(method)method(delegate,before,(Word)main_scene,0,0,0);
        platform_notification(previous==0 ? "UISceneWillDeactivateNotification" : "UISceneWillEnterForegroundNotification",(Word)main_scene,0);}
    main_scene->activation=next;const char *after=next==0 ? "sceneDidBecomeActive:" : next==2 ? "sceneDidEnterBackground:" : NULL;
    if(after){delegate=main_scene->delegate;Method method=delegate ? find_implementation(delegate,after) : NULL;if(method)method(delegate,after,(Word)main_scene,0,0,0);
        platform_notification(next==0 ? "UISceneDidActivateNotification" : "UISceneDidEnterBackgroundNotification",(Word)main_scene,0);}
}
static void scene_connect_binding(struct SceneBinding *binding) {
    if(!binding || binding->connecting || attached_scene(binding))return;
    Word manifest=scene_info(bundle_info(),"UIApplicationSceneManifest");if(!manifest)return;
    binding->connecting=1;
    const char *role_name="UIWindowSceneSessionRoleApplication";
    if(binding->external_display){
        Word configs=scene_info(manifest,"UISceneConfigurations");
        if(scene_info(configs,"UIWindowSceneSessionRoleExternalDisplayNonInteractive"))
            role_name="UIWindowSceneSessionRoleExternalDisplayNonInteractive";
        else role_name="UIWindowSceneSessionRoleExternalDisplay";
    }
    plist_t saved_role=binding->saved ? plist_dict_get_item(binding->saved,"sessionRole") : NULL;
    if(saved_role && plist_get_node_type(saved_role)==PLIST_STRING)role_name=plist_get_string_ptr(saved_role,NULL);
    Word role=binding->session ? metal_object_retain(((struct SceneSession *)binding->session)->role) : copy_string(role_name);
    struct SceneSession *session=(void *)binding->session;
    if(!session){session=calloc(1,sizeof(*session));if(!session)stop("Allocation failed","Scene session");session->isa=external_class("_OBJC_CLASS_$_UISceneSession");session->identifier=copy_string(binding->identifier);session->role=metal_object_retain(role);binding->session=(Word)session;allocation_lifetime_init((Word)session,scene_session_destroy,MANAGED_ASSOCIATIONS);}
    int reconnecting=session->configuration!=0;
    if(!reconnecting){
        plist_t saved_name=binding->saved ? plist_dict_get_item(binding->saved,"configurationName") : NULL;
        Word name=saved_name && plist_get_node_type(saved_name)==PLIST_STRING ? plist_object(saved_name,0) : 0;
        session->configuration=scene_configuration_create(external_class("_OBJC_CLASS_$_UISceneConfiguration"),"Scene configuration",name,role);
        metal_object_release(name);
    }
    struct SceneConfiguration *configuration=(void *)session->configuration;
    metal_object_release(role);
    scene_activity_restore(binding,session);
    Word options=scene_connection_options(binding->user_activity);
    store_strong(&binding->user_activity,0);
    Method choose=app_delegate && !reconnecting ? find_implementation(app_delegate,"application:configurationForConnectingSceneSession:options:") : NULL;
    if(choose){
        Word chosen=choose(app_delegate,"application:configurationForConnectingSceneSession:options:",application_object,(Word)session,options,0);
        if(chosen){
            if(read_word(chosen)!=configuration->isa)stop("Invalid scene configuration","UIApplication");
            store_strong(&session->configuration,chosen);
            configuration=(void *)chosen;
        }
    }
    Word window_class=external_class("_OBJC_CLASS_$_UIWindowScene");
    Word cls=configuration->scene_class ? configuration->scene_class : window_class;
    Word scene_class=external_class("_OBJC_CLASS_$_UIScene");
    if(!class_inherits(cls,scene_class))stop("Expected a UIScene subclass","UISceneConfiguration");
    if(configuration->storyboard && !class_inherits(cls,window_class))stop("Window storyboard requires a UIWindowScene","UISceneConfiguration");
    Word allocated=host_allocate(cls);
    if(cls==window_class || cls==scene_class)allocation_lifetime_init(allocated,window_scene_destroy,MANAGED_ASSOCIATIONS|MANAGED_WEAK);
    else if(!metal_object_lifetime(allocated))stop("Unsupported scene subclass ownership",class_name(cls));
    const char *initializer="initWithSession:connectionOptions:";
    Method initialize=find_implementation(allocated,initializer);
    struct WindowScene *main_scene=initialize ? (void *)initialize(allocated,initializer,(Word)session,options,0,0) : NULL;
    if(!main_scene || !class_inherits(main_scene->isa,cls) || main_scene->session!=(Word)session)
        stop("Invalid window scene initializer result",class_name(cls));
    session->scene=(Word)main_scene;
    if(configuration->delegate_class)main_scene->delegate=new_object(configuration->delegate_class);
    if(!application_ready && binding->host==launch_host && class_inherits(cls,window_class))for(struct ViewState *view=view_states;view;view=view->next)if(!view->window_scene && class_inherits(read_word(view->object),external_class("_OBJC_CLASS_$_UIWindow")))window_set_scene(view->object,"Initial scene",(Word)main_scene);
    if(configuration->storyboard){Word controller=storyboard_initial((void *)configuration->storyboard,"Scene initial controller"),window=host_allocate(external_class("_OBJC_CLASS_$_UIWindow"));window_init_scene(window,"initWithWindowScene:",(Word)main_scene);window_set_controller(window,"setRootViewController:",controller);Method setter=main_scene->delegate ? find_implementation(main_scene->delegate,"setWindow:") : NULL;if(setter)setter(main_scene->delegate,"setWindow:",window,0,0,0);window_make_visible(window,"Scene window");}
    Method connect=main_scene->delegate ? find_implementation(main_scene->delegate,"scene:willConnectToSession:options:") : NULL;if(connect)connect(main_scene->delegate,"scene:willConnectToSession:options:",(Word)main_scene,(Word)session,options,0);
    if(session->restoration && main_scene->delegate){
        Method restore=find_implementation(main_scene->delegate,"scene:restoreInteractionStateWithUserActivity:");
        if(restore)restore(main_scene->delegate,"scene:restoreInteractionStateWithUserActivity:",(Word)main_scene,session->restoration,0,0);
    }
    binding->connecting=0;
    platform_notification("UISceneWillConnectNotification",(Word)main_scene,0);
    ui_scene_lifecycle(main_scene,binding->state);
}
static void ui_scene_connect(void) { scene_connect_binding(scene_binding(launch_host)); }
#include "scene_sessions.inc"
#include "scene_restoration.inc"
static Method scenes_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(receiver && !strcmp(receiver,"_OBJC_CLASS_$_NSUserActivity") && !class_receiver)return scene_user_activity_method(selector);
    if(!receiver)return NULL;if(!strcmp(receiver,"_OBJC_CLASS_$_UISceneConfiguration")){
        if(class_receiver && !strcmp(selector,"configurationWithName:sessionRole:"))return (Method)scene_configuration_create;
        if(!class_receiver){if(!strcmp(selector,"initWithName:sessionRole:"))return (Method)scene_configuration_init;if(!strcmp(selector,"setSceneClass:") || !strcmp(selector,"setDelegateClass:") || !strcmp(selector,"setStoryboard:"))return (Method)scene_configuration_set;return (strcmp(selector,"name") && strcmp(selector,"role") && strcmp(selector,"sceneClass") && strcmp(selector,"delegateClass") && strcmp(selector,"storyboard")) ? NULL : (Method)scene_property;}}
    if(class_receiver)return NULL;
    if(object==application_object){Method method=scene_request_method(selector);if(method)return method;}
    if(!strcmp(receiver,"_OBJC_CLASS_$_UISceneConnectionOptions")){const char *names[]={"URLContexts","userActivities","notificationResponse","shortcutItem","handoffUserActivityType","cloudKitShareMetadata"};for(unsigned i=0;i<COUNT(names);++i)if(!strcmp(selector,names[i]))return (Method)scene_connection_option;}
    if(object==application_object && (!strcmp(selector,"connectedScenes") || !strcmp(selector,"openSessions")))return (Method)scene_collection;
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIWindow"))){if(!strcmp(selector,"windowScene"))return (Method)window_scene;if(!strcmp(selector,"setWindowScene:"))return (Method)window_set_scene;if(!strcmp(selector,"initWithWindowScene:"))return (Method)window_init_scene;}
    if(class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIScene"))){if(!strcmp(selector,"initWithSession:connectionOptions:"))return (Method)window_scene_init;if(!strcmp(selector,"setDelegate:"))return (Method)scene_set_delegate;const char *names[]={"session","delegate","activationState","screen","coordinateSpace","windows","keyWindow"};for(unsigned i=0;i<COUNT(names);++i)if(!strcmp(selector,names[i]))return (Method)scene_property;}
    if(!strcmp(receiver,"_OBJC_CLASS_$_UISceneSession")){if(!strcmp(selector,"setUserInfo:"))return (Method)scene_session_user_info;const char *names[]={"persistentIdentifier","role","configuration","scene","userInfo","stateRestorationActivity"};for(unsigned i=0;i<COUNT(names);++i)if(!strcmp(selector,names[i]))return (Method)scene_property;}
    return NULL;
}
