static pthread_key_t attached_java_key;
static pthread_once_t attached_java_once=PTHREAD_ONCE_INIT;
static void detach_java_thread(void *token) { if (token && java_vm) (*java_vm)->DetachCurrentThread(java_vm); }
static void attached_java_key_init(void) { pthread_key_create(&attached_java_key,detach_java_thread); }
static JNIEnv *attached_environment(const char *operation) {
    JNIEnv *env=NULL;
    jint result=(*java_vm)->GetEnv(java_vm,(void **)&env,JNI_VERSION_1_6);
    if (result==JNI_EDETACHED) {
        if ((*java_vm)->AttachCurrentThread(java_vm,&env,NULL)!=JNI_OK) stop("JNI thread attachment failed",operation);
        pthread_once(&attached_java_once,attached_java_key_init);
        pthread_setspecific(attached_java_key,(void *)1);
    } else if (result!=JNI_OK) stop("JNI environment unavailable",operation);
    return env;
}

/* Security handles own their JNI references and immutable input snapshots. */
struct Certificate { Word tag; jobject certificate; unsigned references; size_t length; unsigned char *bytes; };
struct SecurityPolicy { Word tag;unsigned references;int ssl,server;Word hostname;unsigned revocation,revocation_flags; };
struct SecurityList { unsigned references;size_t count;Word items[]; };
struct Trust { Word tag;jobjectArray chain;Word anchors;int anchors_only;struct Certificate **certificates;unsigned managed_references;Word policies; };
static pthread_mutex_t security_mutex=PTHREAD_MUTEX_INITIALIZER;
static void security_key_retain(Word),security_key_release(Word);
static const struct SecurityPolicy basic_x509_policy_object={.tag=(Word)&security_policy_tag};
static Word basic_x509_policy(void) { return (Word)&basic_x509_policy_object; }
static void security_count_retain(unsigned *references) {
    unsigned previous=__atomic_fetch_add(references,1,__ATOMIC_RELAXED);
    if(!previous || previous==UINT_MAX)stop("Invalid Security retain count","retain");
}
static int security_count_release(unsigned *references) {
    unsigned previous=__atomic_fetch_sub(references,1,__ATOMIC_ACQ_REL);
    if(!previous)stop("Unbalanced Security release","release");return previous==1;
}
static void certificate_release(Word object) {
    struct Certificate *certificate=(void *)object;if(!security_count_release(&certificate->references))return;
    JNIEnv *env=attached_environment("SecCertificate release");if(certificate->certificate)(*env)->DeleteGlobalRef(env,certificate->certificate);
    free(certificate->bytes);free(certificate);
}
static void security_policy_retain(Word object) { if(object!=basic_x509_policy())security_count_retain(&((struct SecurityPolicy *)object)->references); }
static void security_policy_release(Word object) {
    if(object==basic_x509_policy())return;struct SecurityPolicy *policy=(void *)object;
    if(security_count_release(&policy->references)){dictionary_reference(policy->hostname,"release");free(policy);}
}
static Word ssl_policy(unsigned char server,Word hostname) {
    if(hostname && !class_inherits(read_word(hostname),external_class("_OBJC_CLASS_$_NSString")))return 0;
    struct SecurityPolicy *policy=calloc(1,sizeof(*policy));if(!policy)return 0;
    *policy=(struct SecurityPolicy){.tag=(Word)&security_policy_tag,.references=1,.ssl=1,.server=server!=0};
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && hostname)policy->hostname=text_copy(hostname,"copy");
    active_guest_call_boundary=call.previous;if(failed){security_policy_release((Word)policy);propagate_guest_failure();}return (Word)policy;
}
static Word revocation_policy(Word flags) {
    if(flags&~(Word)31)return 0;
    struct SecurityPolicy *policy=calloc(1,sizeof(*policy));if(!policy)return 0;
    *policy=(struct SecurityPolicy){.tag=(Word)&security_policy_tag,.references=1,.revocation=1,.revocation_flags=(unsigned)flags};return (Word)policy;
}
static void security_list_release(struct SecurityList *list) {
    if(!list || !security_count_release(&list->references))return;
    for(size_t i=0;i<list->count;++i)cf_release(list->items[i]);free(list);
}
static struct SecurityList *security_list_create(Word input,Word tag,int singleton,int empty) {
    if(!input)return NULL;int single=singleton && read_word(input)==tag;size_t count=1;Method at=NULL;
    if(!single){if(!class_inherits(read_word(input),external_class("_OBJC_CLASS_$_NSArray")))return NULL;
        Method size=find_implementation(input,"count");at=find_implementation(input,"objectAtIndex:");if(!size || !at)return NULL;count=size(input,"count",0,0,0,0);}
    if((!count && !empty) || count>INT32_MAX || count>(SIZE_MAX-sizeof(struct SecurityList))/sizeof(Word))return NULL;
    struct SecurityList *list=calloc(1,sizeof(*list)+count*sizeof(Word));if(!list)return NULL;list->references=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);volatile int valid=1;
    if(!failed)for(size_t i=0;i<count;++i){Word item=single ? input : at(input,"objectAtIndex:",i,0,0,0);if(!item || read_word(item)!=tag){valid=0;break;}Word held=cf_retain(item);list->items[list->count++]=held;}
    active_guest_call_boundary=call.previous;if(failed || !valid){security_list_release(list);if(failed)propagate_guest_failure();return NULL;}return list;
}
static struct Certificate *certificate_from_java(JNIEnv *env,jobject java) {
    if(!java)return NULL;jclass type=(*env)->GetObjectClass(env,java);jmethodID encode=type ? (*env)->GetMethodID(env,type,"getEncoded","()[B") : NULL;
    jbyteArray bytes=encode ? (*env)->CallObjectMethod(env,java,encode) : NULL;if(type)(*env)->DeleteLocalRef(env,type);
    struct Certificate *result=NULL;
    if(bytes && !(*env)->ExceptionCheck(env)){
        size_t length=(size_t)(*env)->GetArrayLength(env,bytes);result=calloc(1,sizeof(*result));
        if(result){result->tag=(Word)&certificate_tag;result->references=1;result->length=length;result->bytes=malloc(length ? length : 1);
            if(result->bytes){(*env)->GetByteArrayRegion(env,bytes,0,(jsize)length,(jbyte *)result->bytes);result->certificate=(*env)->NewGlobalRef(env,java);}}
    }
    if(bytes)(*env)->DeleteLocalRef(env,bytes);
    int failed=(*env)->ExceptionCheck(env);if(failed)(*env)->ExceptionClear(env);
    if(result && (failed || !result->bytes || !result->certificate)){certificate_release((Word)result);result=NULL;}return result;
}
static struct Certificate *certificate_create(Word allocator,Word data) {
    if(allocator || !data)return NULL;struct DataView view=data_view(data,"SecCertificateCreateWithData");if(view.length>INT32_MAX)return NULL;
    JNIEnv *env=attached_environment("SecCertificateCreateWithData");jbyteArray bytes=(*env)->NewByteArray(env,(jsize)view.length);
    if(bytes && view.length)(*env)->SetByteArrayRegion(env,bytes,0,(jsize)view.length,(const jbyte *)view.bytes);
    jobject java=bytes && !(*env)->ExceptionCheck(env) ? host_call_object(env,certificate_method,bytes) : NULL;
    if(bytes)(*env)->DeleteLocalRef(env,bytes);struct Certificate *result=NULL;
    if(!(*env)->ExceptionCheck(env))result=certificate_from_java(env,java);else (*env)->ExceptionClear(env);
    if(java)(*env)->DeleteLocalRef(env,java);return result;
}
static Word certificate_copy_data(struct Certificate *certificate) {
    return certificate && certificate->tag==(Word)&certificate_tag ? data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"Certificate DER",certificate->bytes,certificate->length) : 0;
}
static jobjectArray security_java_certificates(JNIEnv *env,const struct SecurityList *list) {
    jclass type=(*env)->FindClass(env,"java/security/cert/X509Certificate");jobjectArray values=type ? (*env)->NewObjectArray(env,list ? (jsize)list->count : 0,type,NULL) : NULL;
    if(type)(*env)->DeleteLocalRef(env,type);
    if(values && list)for(size_t i=0;i<list->count && !(*env)->ExceptionCheck(env);++i)(*env)->SetObjectArrayElement(env,values,(jsize)i,((struct Certificate *)list->items[i])->certificate);
    return values;
}
static int trust_set_policies(struct Trust *trust,Word policies) {
    if(!trust || trust->tag!=(Word)&trust_tag || !policies)return -50;
    struct SecurityList *list=security_list_create(policies,(Word)&security_policy_tag,1,0);if(!list)return -50;
    pthread_mutex_lock(&security_mutex);Word previous=trust->policies;trust->policies=(Word)list;pthread_mutex_unlock(&security_mutex);security_list_release((void *)previous);return 0;
}
static int trust_anchors(struct Trust *trust,Word certificates) {
    if(!trust || trust->tag!=(Word)&trust_tag)return -50;
    struct SecurityList *list=certificates ? security_list_create(certificates,(Word)&certificate_tag,0,1) : NULL;if(certificates && !list)return -50;
    pthread_mutex_lock(&security_mutex);Word previous=trust->anchors;trust->anchors=(Word)list;trust->anchors_only=certificates!=0;pthread_mutex_unlock(&security_mutex);security_list_release((void *)previous);return 0;
}
static int trust_only_anchors(struct Trust *trust,unsigned char only) {
    if(!trust || trust->tag!=(Word)&trust_tag)return -50;pthread_mutex_lock(&security_mutex);trust->anchors_only=only!=0;pthread_mutex_unlock(&security_mutex);return 0;
}
static int trust_create(Word certificates,Word policies,struct Trust **output) {
    if(!output)return -50;*output=NULL;struct SecurityList *list=security_list_create(certificates,(Word)&certificate_tag,1,0);if(!list)return -50;
    JNIEnv *env=attached_environment("SecTrustCreateWithCertificates");jobjectArray chain=security_java_certificates(env,list);
    struct Trust *trust=calloc(1,sizeof(*trust));if(trust){trust->tag=(Word)&trust_tag;trust->managed_references=1;if(chain)trust->chain=(*env)->NewGlobalRef(env,chain);}
    if(chain)(*env)->DeleteLocalRef(env,chain);security_list_release(list);
    int result=0;if((*env)->ExceptionCheck(env) || !trust || !trust->chain){if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);result=-2070;}
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed && !result)result=trust_set_policies(trust,policies ? policies : basic_x509_policy());
    active_guest_call_boundary=call.previous;if(failed || result){if(trust)trust_release((Word)trust);if(failed)propagate_guest_failure();return result;}
    *output=trust;return 0;
}
static Word trust_certificate_count(struct Trust *trust) {
    if(!trust || trust->tag!=(Word)&trust_tag || !trust->chain)return 0;JNIEnv *env=attached_environment("SecTrustGetCertificateCount");return (*env)->GetArrayLength(env,trust->chain);
}
static struct Certificate *trust_certificate_at(struct Trust *trust,intptr_t index) {
    size_t count=trust_certificate_count(trust);if(index<0 || (size_t)index>=count)return NULL;
    pthread_mutex_lock(&security_mutex);struct Certificate *found=trust->certificates ? trust->certificates[index] : NULL;pthread_mutex_unlock(&security_mutex);if(found)return found;
    JNIEnv *env=attached_environment("SecTrustGetCertificateAtIndex");jobject java=(*env)->GetObjectArrayElement(env,trust->chain,(jsize)index);struct Certificate *fresh=certificate_from_java(env,java);if(java)(*env)->DeleteLocalRef(env,java);if(!fresh)return NULL;
    pthread_mutex_lock(&security_mutex);if(!trust->certificates)trust->certificates=calloc(count,sizeof(*trust->certificates));
    if(trust->certificates){found=trust->certificates[index];if(!found){found=fresh;trust->certificates[index]=fresh;fresh=NULL;}}
    pthread_mutex_unlock(&security_mutex);if(fresh)certificate_release((Word)fresh);return found;
}
static int trust_evaluate(struct Trust *trust,uint32_t *result) {
    if(!trust || trust->tag!=(Word)&trust_tag || !result || !trust->chain)return -50;*result=6;
    pthread_mutex_lock(&security_mutex);struct SecurityList *anchors=(void *)trust->anchors,*policies=(void *)trust->policies;int only=trust->anchors_only;
    if(anchors)security_count_retain(&anchors->references);if(policies)security_count_retain(&policies->references);pthread_mutex_unlock(&security_mutex);
    /* Reject cache-only policy before any path builder can fetch an issuer. */
    if(policies)for(size_t i=0;i<policies->count;++i){struct SecurityPolicy *policy=(void *)policies->items[i];
        if(policy->revocation && (policy->revocation_flags&16)){security_list_release(anchors);security_list_release(policies);return -4;}}
    JNIEnv *env=attached_environment("SecTrustEvaluate");
    if((*env)->PushLocalFrame(env,32)<0){(*env)->ExceptionClear(env);security_list_release(anchors);security_list_release(policies);return -2070;}
    volatile int accepted=0,backend_status=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
        jobjectArray java_anchors=security_java_certificates(env,anchors);jclass type=NULL;jmethodID evaluate=trust_method;
        if(policies){type=host_class_local(env);evaluate=type ? (*env)->GetMethodID(env,type,"validateBasicTrust","([Ljava/security/cert/X509Certificate;[Ljava/security/cert/X509Certificate;Z)Z") : NULL;}
        if(evaluate && java_anchors && !(*env)->ExceptionCheck(env))accepted=host_call_boolean(env,evaluate,trust->chain,java_anchors,(jboolean)only);
        jmethodID ssl=accepted && policies && !(*env)->ExceptionCheck(env) ? (*env)->GetMethodID(env,type,"validateSslPolicy","([Ljava/security/cert/X509Certificate;Ljava/lang/String;Z)Z") : NULL;
        for(size_t i=0;accepted && policies && i<policies->count && !(*env)->ExceptionCheck(env);++i){struct SecurityPolicy *policy=(void *)policies->items[i];if(!policy->ssl)continue;
            struct TextView text=policy->hostname ? text_view(policy->hostname,"TLS policy hostname") : (struct TextView){0};jstring hostname=policy->hostname ? java_string(env,text,"TLS policy hostname") : NULL;free(text.owned);
            accepted=ssl && !(*env)->ExceptionCheck(env) ? host_call_boolean(env,ssl,trust->chain,hostname,(jboolean)policy->server) : 0;if(hostname)(*env)->DeleteLocalRef(env,hostname);
        }
        jmethodID revoke=accepted && policies && !(*env)->ExceptionCheck(env) ? (*env)->GetMethodID(env,type,"validateRevocation","([Ljava/security/cert/X509Certificate;[Ljava/security/cert/X509Certificate;ZI)I") : NULL;
        for(size_t i=0;accepted && policies && i<policies->count && !(*env)->ExceptionCheck(env);++i){struct SecurityPolicy *policy=(void *)policies->items[i];if(!policy->revocation)continue;
            int checked=revoke ? host_call_int(env,revoke,trust->chain,java_anchors,(jboolean)only,(jint)policy->revocation_flags) : -4;
            accepted=checked==1;if(checked<0)backend_status=checked;
        }
    }
    active_guest_call_boundary=call.previous;(*env)->PopLocalFrame(env,NULL);security_list_release(anchors);security_list_release(policies);
    if(failed)propagate_guest_failure();if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);return -2070;}*result=accepted ? 4 : 5;return backend_status;
}
/* Existing HTTP challenge handles retain their borrowed lifetime. */
static void trust_retain(struct Trust *trust) { if(trust->managed_references)security_count_retain(&trust->managed_references); }
static void trust_release(Word object) {
    struct Trust *trust=(void *)object;if(!trust->managed_references || !security_count_release(&trust->managed_references))return;
    JNIEnv *env=attached_environment("SecTrust release");if(trust->certificates){size_t count=trust_certificate_count(trust);for(size_t i=0;i<count;++i)if(trust->certificates[i])certificate_release((Word)trust->certificates[i]);free(trust->certificates);}
    security_list_release((void *)trust->anchors);security_list_release((void *)trust->policies);if(trust->chain)(*env)->DeleteGlobalRef(env,trust->chain);free(trust);
}
static int security_reference(Word object,int retain) {
    if(object<4096 || (object&(sizeof(Word)-1)))return 0;Word tag=read_word(object);
    if(tag==(Word)&certificate_tag){if(retain)security_count_retain(&((struct Certificate *)object)->references);else certificate_release(object);}
    else if(tag==(Word)&security_policy_tag){if(retain)security_policy_retain(object);else security_policy_release(object);}
    else if(tag==(Word)&security_key_tag){if(retain)security_key_retain(object);else security_key_release(object);}
    else if(tag==(Word)&trust_tag){if(retain)trust_retain((void *)object);else trust_release(object);}
    else return 0;return 1;
}
static int security_object(Word object) {
    if(object<4096 || (object&(sizeof(Word)-1)))return 0;Word tag=read_word(object);
    return tag==(Word)&certificate_tag || tag==(Word)&security_policy_tag || tag==(Word)&security_key_tag || tag==(Word)&trust_tag;
}
