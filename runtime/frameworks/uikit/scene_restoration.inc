struct SceneUserActivity { Word isa,type,title,info,target,url; };
static void scene_user_activity_destroy(Word object) {
    struct SceneUserActivity *a=(void *)object;
    Word fields[]={a->type,a->title,a->info,a->target,a->url};
    for(size_t i=0;i<COUNT(fields);++i)metal_object_release(fields[i]);
    free(a);
}
static Word scene_user_activity_init(Word object,const char *selector,Word type) {
    if(!type)stop("Missing activity type",selector);
    struct SceneUserActivity *a=(void *)object;
    store_strong(&a->type,type);
    if(read_word(object)==external_class("_OBJC_CLASS_$_NSUserActivity") && !metal_object_lifetime(object))
        allocation_lifetime_init(object,scene_user_activity_destroy,MANAGED_WEAK|MANAGED_ASSOCIATIONS);
    return object;
}
static Word scene_user_activity_get(Word object,const char *selector) {
    struct SceneUserActivity *a=(void *)object;
    if(!strcmp(selector,"activityType"))return a->type;
    if(!strcmp(selector,"title"))return a->title;
    if(!strcmp(selector,"userInfo"))return a->info;
    if(!strcmp(selector,"webpageURL"))return a->url;
    return a->target;
}
static void scene_user_activity_set(Word object,const char *selector,Word value) {
    struct SceneUserActivity *a=(void *)object;
    Word *slot=!strcmp(selector,"setTitle:") ? &a->title : !strcmp(selector,"setUserInfo:") ? &a->info :
               !strcmp(selector,"setWebpageURL:") ? &a->url : &a->target;
    store_strong(slot,value);
}
static Method scene_user_activity_method(const char *selector) {
    if(!strcmp(selector,"initWithActivityType:"))return (Method)scene_user_activity_init;
    const char *properties[]={"activityType","title","userInfo","targetContentIdentifier","webpageURL"};
    const char *setters[]={"setTitle:","setUserInfo:","setTargetContentIdentifier:","setWebpageURL:"};
    for(unsigned i=0;i<COUNT(properties);++i)if(!strcmp(selector,properties[i]))return (Method)scene_user_activity_get;
    for(unsigned i=0;i<COUNT(setters);++i)if(!strcmp(selector,setters[i]))return (Method)scene_user_activity_set;
    return NULL;
}
static void scene_options_destroy(Word object) {
    metal_object_release(((struct HostObject *)object)->content[0]);
    free((void *)object);
}
static Word scene_connection_options(Word user_activity) {
    struct HostObject *options=(void *)host_allocate(external_class("_OBJC_CLASS_$_UISceneConnectionOptions"));
    allocation_lifetime_init((Word)options,scene_options_destroy,MANAGED_ASSOCIATIONS);
    options->content[0]=new_array(external_class("_OBJC_CLASS_$_NSSet"),"Scene options",&user_activity,user_activity ? 1 : 0);
    return metal_object_autorelease((Word)options);
}
static void scene_save_property(plist_t dict,const char *name,Word object) {
    if(!object)return;
    Word ancestors[64];
    plist_t value=object_property_list(object,ancestors,0);
    if(value)plist_dict_set_item(dict,name,value);
}
static void scene_activity_restore(struct SceneBinding *binding,struct SceneSession *session) {
    plist_t saved=binding->saved;
    if(!saved)return;
    plist_t info=plist_dict_get_item(saved,"sessionInfo"),type=plist_dict_get_item(saved,"type");
    if(plist_get_node_type(info)==PLIST_DICT)store_strong(&session->user_info,plist_object(info,0));
    if(plist_get_node_type(type)==PLIST_STRING){
        Word object=scene_user_activity_init(host_allocate(external_class("_OBJC_CLASS_$_NSUserActivity")),"Scene restoration",plist_object(type,0));
        struct SceneUserActivity *a=(void *)object;
        const char *names[]={"title","info","target"};
        Word *slots[]={&a->title,&a->info,&a->target};
        for(unsigned i=0;i<COUNT(names);++i){
            plist_t field=plist_dict_get_item(saved,names[i]);
            if(plist_get_node_type(field)==(i==1 ? PLIST_DICT : PLIST_STRING))store_strong(slots[i],plist_object(field,0));
        }
        plist_t url=plist_dict_get_item(saved,"url");
        if(plist_get_node_type(url)==PLIST_STRING)store_strong(&a->url,url_from_string(external_class("_OBJC_CLASS_$_NSURL"),"Scene restoration",plist_object(url,0)));
        store_strong(&session->restoration,object);metal_object_release(object);
    }
    plist_free(saved);binding->saved=NULL;
}
JNIEXPORT jbyteArray JNICALL HOST_JNI(HostActivity_saveSceneState)(JNIEnv *env,jobject instance,jlong host) {
    struct SceneBinding *binding=scene_binding(host);
    struct WindowScene *scene=attached_scene(binding);
    if(!scene)return NULL;
    struct SceneScope scope=scene_scope_enter(host);
    plist_t saved=plist_new_dict();
    may_unwind=1;int failed=setjmp(boundary);jbyteArray result=NULL;
    if(!failed){
        struct SceneSession *session=(void *)scene->session;
        scene_save_property(saved,"sessionRole",session->role);
        Method save=scene->delegate ? find_implementation(scene->delegate,"stateRestorationActivityForScene:") : NULL;
        if(save)store_strong(&session->restoration,save(scene->delegate,"stateRestorationActivityForScene:",(Word)scene,0,0,0));
        struct SceneConfiguration *configuration=(void *)session->configuration;
        if(configuration)scene_save_property(saved,"configurationName",configuration->name);
        scene_save_property(saved,"sessionInfo",session->user_info);
        if(session->restoration){
            const char *keys[]={"type","title","info","target","url"};
            const char *selectors[]={"activityType","title","userInfo","targetContentIdentifier","webpageURL"};
            for(unsigned i=0;i<COUNT(keys);++i){
                Method get=find_implementation(session->restoration,selectors[i]);
                Word value=get ? get(session->restoration,selectors[i],0,0,0,0) : 0;
                if(i==4 && value)value=url_absolute((void *)value,"Scene restoration");
                scene_save_property(saved,keys[i],value);
            }
        }
        char *bytes=NULL;uint32_t size=0;
        if(plist_to_bin(saved,&bytes,&size)==PLIST_ERR_SUCCESS && size<=INT_MAX){
            result=(*env)->NewByteArray(env,(jsize)size);
            if(result)(*env)->SetByteArrayRegion(env,result,0,size,(const jbyte *)bytes);
        }
        plist_mem_free(bytes);
    }
    may_unwind=0;plist_free(saved);scene_scope_leave(&scope);
    return result;
}
JNIEXPORT void JNICALL HOST_JNI(HostActivity_restoreSceneState)(JNIEnv *env,jobject instance,jlong host,jbyteArray bytes) {
    struct SceneBinding *b=scene_binding(host);
    if(!b || !bytes || attached_scene(b))return;
    jsize size=(*env)->GetArrayLength(env,bytes);
    jbyte *buffer=(*env)->GetByteArrayElements(env,bytes,NULL);
    if(!buffer)return;
    plist_t saved=NULL;plist_err_t err=plist_from_memory((const char *)buffer,(uint32_t)size,&saved,NULL);
    (*env)->ReleaseByteArrayElements(env,bytes,buffer,JNI_ABORT);
    if(err==PLIST_ERR_SUCCESS && plist_get_node_type(saved)==PLIST_DICT){
        if(b->saved)plist_free(b->saved);
        b->saved=saved;
    }else if(saved)plist_free(saved);
}
