struct SecurityKey { Word tag,data; jobject java; size_t bits; int private_key; unsigned references;int ec; };
static int ec_raw_sign(struct SecurityKey *,uint32_t,const void *,size_t,void *,size_t *);
static int ec_raw_verify(struct SecurityKey *,uint32_t,const void *,size_t,const void *,size_t);
static void security_key_retain(Word object) { security_count_retain(&((struct SecurityKey *)object)->references); }
static void security_key_release(Word object) {
    struct SecurityKey *key=(void *)object;
    if(!security_count_release(&key->references))return;
    JNIEnv *env=attached_environment("SecKey release");
    if(key->java)(*env)->DeleteGlobalRef(env,key->java);
    free(key);
}
static Word security_key_create(Word data,int private_key,int ec) {
    if(!data)return 0;struct DataView view=data_view(data,"SecKey import");if(view.length>INT32_MAX)return 0;
    JNIEnv *env=attached_environment("SecKey import"); jclass type=host_class_local(env);
    jmethodID import=(*env)->GetMethodID(env,type,"importSecurityKey","([BZZ)Ljava/security/Key;");
    jbyteArray bytes=import ? (*env)->NewByteArray(env,(jsize)view.length) : NULL;
    if(bytes && view.length)(*env)->SetByteArrayRegion(env,bytes,0,(jsize)view.length,(const jbyte *)view.bytes);
    jobject java=bytes && !(*env)->ExceptionCheck(env) ? host_call_object(env,import,bytes,(jboolean)private_key,(jboolean)ec) : NULL;
    if(bytes)(*env)->DeleteLocalRef(env,bytes);
    if ((*env)->ExceptionCheck(env) || !java) { (*env)->ExceptionClear(env);if(java)(*env)->DeleteLocalRef(env,java);(*env)->DeleteLocalRef(env,type); return 0; }
    jmethodID bits=(*env)->GetMethodID(env,type,"securityKeyBits","(Ljava/security/Key;)I");
    jint size=bits ? host_call_int(env,bits,java) : 0;
    struct SecurityKey *key=size>0 && !(*env)->ExceptionCheck(env) ? calloc(1,sizeof(*key)) : NULL;
    if(key)*key=(struct SecurityKey){(Word)&security_key_tag,0,(*env)->NewGlobalRef(env,java),(size_t)size,private_key,1,ec};
    (*env)->DeleteLocalRef(env,java);(*env)->DeleteLocalRef(env,type);
    int failed=(*env)->ExceptionCheck(env);if(failed)(*env)->ExceptionClear(env);if(key && (failed || !key->java)){security_key_release((Word)key);key=NULL;}return (Word)key;
}
static Word trust_copy_public_key(struct Trust *trust) {
    struct Certificate *certificate=trust_certificate_at(trust,0);
    if(!certificate)return 0;
    JNIEnv *env=attached_environment("SecTrustCopyPublicKey");
    jclass type=(*env)->GetObjectClass(env,certificate->certificate);
    jmethodID get=(*env)->GetMethodID(env,type,"getPublicKey","()Ljava/security/PublicKey;");
    jobject java=get ? (*env)->CallObjectMethod(env,certificate->certificate,get) : NULL;
    (*env)->DeleteLocalRef(env,type);
    if((*env)->ExceptionCheck(env) || !java){(*env)->ExceptionClear(env);return 0;}
    jclass rsa=(*env)->FindClass(env,"java/security/interfaces/RSAKey");
    int supported=rsa && (*env)->IsInstanceOf(env,java,rsa);
    if(rsa)(*env)->DeleteLocalRef(env,rsa);
    type=host_class_local(env);
    jmethodID bits=(*env)->GetMethodID(env,type,"securityKeyBits","(Ljava/security/Key;)I");
    jint size=bits ? host_call_int(env,bits,java) : 0;
    struct SecurityKey *key=size>0 ? calloc(1,sizeof(*key)) : NULL;
    if(key)*key=(struct SecurityKey){(Word)&security_key_tag,0,(*env)->NewGlobalRef(env,java),(size_t)size,0,1,!supported};
    (*env)->DeleteLocalRef(env,java);(*env)->DeleteLocalRef(env,type);
    if((*env)->ExceptionCheck(env) || !key || !key->java){
        if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);
        if(key && key->java)(*env)->DeleteGlobalRef(env,key->java);
        free(key);return 0;
    }
    return (Word)key;
}
static Word security_key_from_item(plist_t item) {
    plist_t data=plist_dict_get_item(item,"v_Data"),type=plist_dict_get_item(item,"kcls");
    if (plist_get_node_type(data)!=PLIST_DATA || (!keychain_text(type,"0") && !keychain_text(type,"1"))) return 0;
    plist_t algorithm=plist_dict_get_item(item,"type");
    if(!keychain_text(algorithm,"42") && !keychain_text(algorithm,"73"))return 0;
    Word encoded=plist_object(data,0),result=security_key_create(encoded,keychain_text(type,"1"),keychain_text(algorithm,"73"));cf_release(encoded);return result;
}
static int rsa_generate_pair(struct GuestMap *parameters,Word *public_key,Word *private_key) {
    if (public_key) *public_key=0; if (private_key) *private_key=0;
    if(!parameters)return -50;
    for(size_t i=0;i<parameters->count;++i){const char *name=string_bytes(parameters->entries[i].key,"SecKeyGeneratePair");
        if(strcmp(name,"type") && strcmp(name,"bsiz") && strcmp(name,"public") && strcmp(name,"private"))return -4;}
    Word attributes=map_get(parameters,"SecKeyGeneratePair",copy_string("type"));
    if (!attributes) return -50;
    const char *kind=string_bytes(attributes,"Key type");int ec=!strcmp(kind,"73");
    if(!ec && strcmp(kind,"42"))return -4;
    Word size_value=map_get(parameters,"SecKeyGeneratePair",copy_string("bsiz"));
    size_t bits=size_value ? numeric_integer((void *)size_value) : ec ? 256 : 2048;
    if (ec ? (bits!=256 && bits!=384 && bits!=521) : (bits<512 || bits>8192 || bits%8)) return -50;
    JNIEnv *env=attached_environment("SecKeyGeneratePair"); jclass type=host_class_local(env);
    jmethodID generate=(*env)->GetMethodID(env,type,"generateSecurityPair","(IZ)[[B");
    jobjectArray pair=host_call_object(env,generate,(jint)bits,(jboolean)ec);
    if ((*env)->ExceptionCheck(env) || !pair) { (*env)->ExceptionDescribe(env); (*env)->ExceptionClear(env); (*env)->DeleteLocalRef(env,type); return -2070; }
    plist_t items[2]={0,0}; Word data[2]={0,0}; int permanent[2]={0,0};
    int result=0;
    for (unsigned i=0;i<2;++i) {
        jbyteArray bytes=(*env)->GetObjectArrayElement(env,pair,i);
        jbyte *source=(*env)->GetByteArrayElements(env,bytes,NULL);
        data[i]=data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"Generated RSA DER",source,(*env)->GetArrayLength(env,bytes));
        (*env)->ReleaseByteArrayElements(env,bytes,source,JNI_ABORT); (*env)->DeleteLocalRef(env,bytes);
        Word child=map_get(parameters,"SecKey attributes",copy_string(i ? "private" : "public"));
        Word ancestors[64]; items[i]=child ? object_property_list(child,ancestors,0) : plist_new_dict();
        if (!items[i] || plist_get_node_type(items[i])!=PLIST_DICT) { result=-50; break; }
        permanent[i]=keychain_boolean(plist_dict_get_item(items[i],"perm"));
        plist_dict_set_item(items[i],"class",plist_new_string("keys")); plist_dict_set_item(items[i],"type",plist_new_string(ec ? "73" : "42"));
        plist_dict_set_item(items[i],"kcls",plist_new_string(i ? "1" : "0")); plist_dict_set_item(items[i],"bsiz",plist_new_uint(bits));
        plist_dict_set_item(items[i],"v_Data",plist_new_data((void *)data_buffer((void *)data[i]),read_word(data[i]+8)));
        keychain_default(items[i],"agrp",plist_new_string(BUNDLE_ID)); keychain_default(items[i],"pdmn",plist_new_string("ak"));
        plist_dict_set_item(items[i],"cdat",property_list_new_date(scheduling_now())); plist_dict_set_item(items[i],"mdat",property_list_new_date(scheduling_now()));
        result=keychain_options(items[i],0); if (result) break;
        if (permanent[i] && !plist_dict_get_item(items[i],"atag")) { result=-4; break; }
    }
    (*env)->DeleteLocalRef(env,pair);
    Word pub=0,priv=0;
    if(!result){pub=security_key_create(data[0],0,ec);priv=security_key_create(data[1],1,ec);if(!pub || !priv)result=-26275;}
    if (!result && (permanent[0] || permanent[1])) {
        plist_t selected=plist_dict_get_item(items[permanent[0] ? 0 : 1],"agrp");
        if(permanent[0] && permanent[1] && !plist_compare_node_value(plist_dict_get_item(items[0],"agrp"),plist_dict_get_item(items[1],"agrp")))result=-4;
        pthread_mutex_lock(&keychain_mutex);
        if(!result)result=keychain_begin(env,type,selected);
        plist_t root=result ? NULL : keychain_load(env,type);
        if (!root && !result) result=-2070;
        for (unsigned i=0;!result && i<2;++i) if (permanent[i]) {
            for (uint32_t j=0;j<plist_array_get_size(root);++j) if (keychain_match(plist_array_get_item(root,j),items[i],1)) { result=-25299; break; }
            if (!result) plist_array_append_item(root,plist_copy(items[i]));
        }
        if (!result) result=keychain_save(env,type,root);
        plist_free(root);keychain_end(env,type);if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);if(!result)result=-2070;}pthread_mutex_unlock(&keychain_mutex);
    }
    if (!result) {if(public_key){*public_key=pub;pub=0;}if(private_key){*private_key=priv;priv=0;}}
    if(pub)security_key_release(pub);if(priv)security_key_release(priv);
    plist_free(items[0]); plist_free(items[1]); (*env)->DeleteLocalRef(env,type);
    if(data[0])cf_release(data[0]);if(data[1])cf_release(data[1]);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); result=-2070; }
    LOG("SecKey %s generation bits=%zu persistent=%d/%d result=%d",ec ? "EC" : "RSA",bits,permanent[0],permanent[1],result);
    return result;
}
static size_t rsa_block_size(struct SecurityKey *key) { return key && key->tag==(Word)&security_key_tag ? (key->bits+7)/8 : 0; }
static int rsa_crypt(struct SecurityKey *key,uint32_t padding,const void *data,size_t length,void *output,size_t *output_length,int decrypt) {
    if(!output_length)return -50;
    size_t capacity=*output_length;*output_length=0;
    if(!key || key->tag!=(Word)&security_key_tag || key->private_key!=decrypt || (!data && length) || length>INT32_MAX)return -50;
    if(key->ec)return -4;
    if(padding>2)return -4;
    size_t block=rsa_block_size(key),overhead=padding==1 ? 11 : padding==2 ? 42 : 0;
    if(!block || length>block || (decrypt && !length) || (!decrypt && (block<overhead || length>block-overhead)))return -50;
    if(!decrypt && (!output || capacity<block)){*output_length=block;return -25301;}
    JNIEnv *env=attached_environment(decrypt ? "SecKeyDecrypt" : "SecKeyEncrypt");
    jclass type=host_class_local(env);
    jmethodID crypt=(*env)->GetMethodID(env,type,"rsaCrypt","(Ljava/security/Key;I[BZ)[B");
    jbyteArray input=(*env)->NewByteArray(env,(jsize)length);
    if(input && length)(*env)->SetByteArrayRegion(env,input,0,(jsize)length,data);
    jbyteArray result=crypt && input && !(*env)->ExceptionCheck(env) ? host_call_object(env,crypt,key->java,(jint)padding,input,(jboolean)decrypt) : NULL;
    int status=0;
    if((*env)->ExceptionCheck(env) || !result){if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);status=-26275;}
    else {
        size_t count=(size_t)(*env)->GetArrayLength(env,result);*output_length=count;
        if(count>capacity || (count && !output))status=-25301;
        else if(count)(*env)->GetByteArrayRegion(env,result,0,(jsize)count,output);
    }
    if(result)(*env)->DeleteLocalRef(env,result);
    if(input)(*env)->DeleteLocalRef(env,input);
    (*env)->DeleteLocalRef(env,type);return status;
}
static int rsa_encrypt(struct SecurityKey *key,uint32_t padding,const void *input,size_t length,void *output,size_t *output_length) { return rsa_crypt(key,padding,input,length,output,output_length,0); }
static int rsa_decrypt(struct SecurityKey *key,uint32_t padding,const void *input,size_t length,void *output,size_t *output_length) { return rsa_crypt(key,padding,input,length,output,output_length,1); }
static int rsa_sign(struct SecurityKey *key,uint32_t padding,const void *data,size_t length,void *signature,size_t *signature_length) {
    if(key && key->tag==(Word)&security_key_tag && key->ec)return ec_raw_sign(key,padding,data,length,signature,signature_length);
    if (!key || key->tag!=(Word)&security_key_tag || !key->private_key || !signature_length || (!data && length) || length>INT32_MAX) return -50;
    size_t required=rsa_block_size(key),capacity=*signature_length; *signature_length=required;
    if (!signature || capacity<required) return -25301;
    if (padding!=0 && padding!=1 && (padding<0x8001 || padding>0x8006)) return -4;
    JNIEnv *env=attached_environment("SecKeyRawSign"); jclass type=host_class_local(env);
    jmethodID sign=(*env)->GetMethodID(env,type,"rsaSign","(Ljava/security/Key;I[B)[B");
    jbyteArray input=(*env)->NewByteArray(env,length); (*env)->SetByteArrayRegion(env,input,0,length,data);
    jbyteArray output=host_call_object(env,sign,key->java,(jint)padding,input);
    int result=0;
    if ((*env)->ExceptionCheck(env) || !output) { (*env)->ExceptionClear(env); result=-2070; }
    else {
        size_t count=(*env)->GetArrayLength(env,output); *signature_length=count;
        if (count>capacity) result=-25301; else (*env)->GetByteArrayRegion(env,output,0,count,signature);
        (*env)->DeleteLocalRef(env,output);
    }
    (*env)->DeleteLocalRef(env,input); (*env)->DeleteLocalRef(env,type); return result;
}
static int rsa_verify(struct SecurityKey *key,uint32_t padding,const void *data,size_t length,const void *signature,size_t signature_length) {
    if(key && key->tag==(Word)&security_key_tag && key->ec)return ec_raw_verify(key,padding,data,length,signature,signature_length);
    if (!key || key->tag!=(Word)&security_key_tag || key->private_key || (!data && length) || (!signature && signature_length) || length>INT32_MAX || signature_length>INT32_MAX) return -50;
    if (padding!=0 && padding!=1 && (padding<0x8001 || padding>0x8006)) return -4;
    JNIEnv *env=attached_environment("SecKeyRawVerify"); jclass type=host_class_local(env);
    jmethodID verify=(*env)->GetMethodID(env,type,"rsaVerify","(Ljava/security/Key;I[B[B)Z");
    jbyteArray input=(*env)->NewByteArray(env,length),signed_data=(*env)->NewByteArray(env,signature_length);
    (*env)->SetByteArrayRegion(env,input,0,length,data); (*env)->SetByteArrayRegion(env,signed_data,0,signature_length,signature);
    int accepted=host_call_boolean(env,verify,key->java,(jint)padding,input,signed_data);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); accepted=0; }
    (*env)->DeleteLocalRef(env,input); (*env)->DeleteLocalRef(env,signed_data); (*env)->DeleteLocalRef(env,type);
    return accepted ? 0 : -67808;
}
static Word resolve_rsa_import(const char *name) {
    if (!strcmp(name,"_SecTrustCopyPublicKey")) return (Word)trust_copy_public_key;
    if (!strcmp(name,"_SecKeyGeneratePair")) return (Word)rsa_generate_pair;
    if (!strcmp(name,"_SecKeyGetBlockSize")) return (Word)rsa_block_size;
    if (!strcmp(name,"_SecKeyEncrypt")) return (Word)rsa_encrypt;
    if (!strcmp(name,"_SecKeyDecrypt")) return (Word)rsa_decrypt;
    if (!strcmp(name,"_SecKeyRawSign")) return (Word)rsa_sign;
    if (!strcmp(name,"_SecKeyRawVerify")) return (Word)rsa_verify;
    return 0;
}
