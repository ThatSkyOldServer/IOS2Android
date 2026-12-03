static Word security_error(Word *error,int code,const char *description) {
    if(error){Word info=empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));map_set((void *)info,"Security error",copy_string(description),copy_string("NSLocalizedDescription"));
        *error=error_with_domain(external_class("_OBJC_CLASS_$_NSError"),"Security error",copy_string("NSOSStatusErrorDomain"),code,info);metal_object_release(info);}return 0;
}
static int security_valid_key(struct SecurityKey *key) { return key && key->tag==(Word)&security_key_tag; }
static Word security_key_with_data(Word data,struct GuestMap *attributes,Word *error) {
    if(error)*error=0;if(!data || !attributes)return security_error(error,-50,"Missing key data or attributes");
    Word kind=map_get(attributes,"SecKeyCreateWithData",copy_string("type")),role=map_get(attributes,"SecKeyCreateWithData",copy_string("kcls"));
    if(!kind || !role)return security_error(error,-50,"Key type and class are required");
    const char *type=string_bytes(kind,"Key type"),*cls=string_bytes(role,"Key class");int ec=!strcmp(type,"73"),private_key=!strcmp(cls,"1");
    if((!ec && strcmp(type,"42")) || (!private_key && strcmp(cls,"0")))return security_error(error,-4,"Unsupported key type or class");
    Word result=security_key_create(data,private_key,ec);if(!result)return security_error(error,-26275,"Invalid key representation");
    Word size=map_get(attributes,"SecKeyCreateWithData",copy_string("bsiz"));
    if(size && numeric_integer((void *)size)!=((struct SecurityKey *)result)->bits){security_key_release(result);return security_error(error,-50,"Key size does not match data");}return result;
}
static Word security_random_key(struct GuestMap *attributes,Word *error) {
    if(error)*error=0;if(!attributes)return security_error(error,-50,"Missing key attributes");
    Word parameters=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary")),child=empty_map(external_class("_OBJC_CLASS_$_NSMutableDictionary"));int invalid=0;
    Word nested=map_get(attributes,"SecKeyCreateRandomKey",copy_string("private"));if(nested)dictionary_merge((void *)child,"Private key attributes",(void *)nested);
    for(size_t i=0;i<attributes->count;++i){struct MapEntry entry=attributes->entries[i];const char *name=string_bytes(entry.key,"Key attribute");
        if(!strcmp(name,"type") || !strcmp(name,"bsiz"))map_set((void *)parameters,"Key parameters",entry.value,entry.key);
        else if(!strcmp(name,"perm") || !strcmp(name,"atag") || !strcmp(name,"agrp") || !strcmp(name,"pdmn") || !strcmp(name,"labl"))map_set((void *)child,"Key attributes",entry.value,entry.key);
        else if(strcmp(name,"private"))invalid=1;
    }
    map_set((void *)parameters,"Private key attributes",child,copy_string("private"));metal_object_release(child);
    Word pub=0,priv=0;int status=invalid ? -4 : rsa_generate_pair((void *)parameters,&pub,&priv);metal_object_release(parameters);if(pub)security_key_release(pub);
    if(status)return security_error(error,status,"Key generation failed");return priv;
}
static Word security_key_export(struct SecurityKey *key,Word *error) {
    if(error)*error=0;if(!security_valid_key(key))return security_error(error,-50,"Invalid key");
    JNIEnv *env=attached_environment("SecKeyCopyExternalRepresentation");if((*env)->PushLocalFrame(env,8)<0){(*env)->ExceptionClear(env);return security_error(error,-2070,"JNI allocation failed");}
    jclass type=host_class_local(env);jmethodID method=type ? (*env)->GetMethodID(env,type,"securityExportKey","(Ljava/security/Key;)[B") : NULL;
    jbyteArray bytes=method ? host_call_object(env,method,key->java) : NULL;Word result=0;
    if(bytes && !(*env)->ExceptionCheck(env)){jsize count=(*env)->GetArrayLength(env,bytes);jbyte *data=(*env)->GetByteArrayElements(env,bytes,NULL);
        if(data){result=data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"Key representation",data,count);(*env)->ReleaseByteArrayElements(env,bytes,data,JNI_ABORT);}}
    if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);(*env)->PopLocalFrame(env,NULL);return result ? result : security_error(error,-2070,"Key export failed");
}
static Word security_copy_public_key(struct SecurityKey *key) {
    if(!security_valid_key(key))return 0;if(!key->private_key){security_key_retain((Word)key);return (Word)key;}
    JNIEnv *env=attached_environment("SecKeyCopyPublicKey");if((*env)->PushLocalFrame(env,8)<0){(*env)->ExceptionClear(env);return 0;}
    jclass type=host_class_local(env);jmethodID method=type ? (*env)->GetMethodID(env,type,"securityPublicKey","(Ljava/security/Key;)Ljava/security/Key;") : NULL;
    jobject java=method ? host_call_object(env,method,key->java) : NULL;
    struct SecurityKey *copy=java && !(*env)->ExceptionCheck(env) ? calloc(1,sizeof(*copy)) : NULL;
    if(copy)*copy=(struct SecurityKey){(Word)&security_key_tag,0,(*env)->NewGlobalRef(env,java),key->bits,0,1,key->ec};
    int failed=(*env)->ExceptionCheck(env);if(failed)(*env)->ExceptionClear(env);(*env)->PopLocalFrame(env,NULL);
    if(copy && (failed || !copy->java)){security_key_release((Word)copy);copy=NULL;}return (Word)copy;
}
static Word security_key_attributes(struct SecurityKey *key) {
    if(!security_valid_key(key))return 0;Word result=empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set((void *)result,"Key attributes",copy_string(key->ec ? "73" : "42"),copy_string("type"));
    map_set((void *)result,"Key attributes",copy_string(key->private_key ? "1" : "0"),copy_string("kcls"));
    map_set((void *)result,"Key attributes",number_integer(key->bits),copy_string("bsiz"));return result;
}
static int ec_algorithm(const char *name) {
    if(!strcmp(name,"algid:sign:ECDSA:RFC4754"))return 1;
    const char *prefixes[]={"algid:sign:ECDSA:digest-X962","algid:sign:ECDSA:digest-RFC4754","algid:sign:ECDSA:message-X962","algid:sign:ECDSA:message-RFC4754"};
    const char *hashes[]={":SHA1",":SHA224",":SHA256",":SHA384",":SHA512"};
    for(unsigned i=0;i<COUNT(prefixes);++i){size_t n=strlen(prefixes[i]);if(strncmp(name,prefixes[i],n))continue;if(i<2 && !name[n])return 1;for(unsigned h=0;h<COUNT(hashes);++h)if(!strcmp(name+n,hashes[h]))return 1;}
    return 0;
}
static int ec_exchange_algorithm(const char *name) { return !strcmp(name,"algid:keyexchange:ECDH") || !strcmp(name,"algid:keyexchange:ECDHC"); }
static unsigned char security_algorithm_supported(struct SecurityKey *key,Word operation,Word algorithm) {
    if(!security_valid_key(key) || !key->ec || !algorithm)return 0;const char *name=string_bytes(algorithm,"SecKey algorithm");
    if(operation==4)return key->private_key && ec_exchange_algorithm(name);
    return operation<2 && key->private_key==(operation==0) && ec_algorithm(name);
}
static int ec_signature(struct SecurityKey *key,const char *algorithm,const void *bytes,size_t count,const void *signature,size_t signature_count,void *output,size_t *output_count,int verify) {
    if(!security_valid_key(key) || !key->ec || key->private_key==verify || (!bytes && count) || (!signature && signature_count) || count>INT32_MAX || signature_count>INT32_MAX || (!verify && !output_count))return -50;
    if(!ec_algorithm(algorithm))return -4;
    JNIEnv *env=attached_environment("SecKey ECDSA");if((*env)->PushLocalFrame(env,12)<0){(*env)->ExceptionClear(env);return -2070;}
    jclass type=host_class_local(env);jmethodID method=type ? (*env)->GetMethodID(env,type,verify ? "ecVerify" : "ecSign",verify ? "(Ljava/security/Key;Ljava/lang/String;[B[B)Z" : "(Ljava/security/Key;Ljava/lang/String;[B)[B") : NULL;
    jstring name=method ? (*env)->NewStringUTF(env,algorithm) : NULL;jbyteArray data=name ? (*env)->NewByteArray(env,(jsize)count) : NULL;
    if(data && count)(*env)->SetByteArrayRegion(env,data,0,(jsize)count,bytes);int status=-2070;
    if(data && !(*env)->ExceptionCheck(env)){
        if(verify){jbyteArray signed_data=(*env)->NewByteArray(env,(jsize)signature_count);if(signed_data && signature_count)(*env)->SetByteArrayRegion(env,signed_data,0,(jsize)signature_count,signature);
            if(signed_data && !(*env)->ExceptionCheck(env))status=host_call_boolean(env,method,key->java,name,data,signed_data) ? 0 : -67808;
        }else{jbyteArray signed_data=host_call_object(env,method,key->java,name,data);
            if(signed_data && !(*env)->ExceptionCheck(env)){size_t size=(*env)->GetArrayLength(env,signed_data),capacity=*output_count;*output_count=size;
                status=!output || size>capacity ? -25301 : 0;if(!status)(*env)->GetByteArrayRegion(env,signed_data,0,(jsize)size,output);}}
    }
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);status=verify ? -67808 : -2070;}(*env)->PopLocalFrame(env,NULL);return status;
}
static int ec_raw_sign(struct SecurityKey *key,uint32_t padding,const void *data,size_t length,void *signature,size_t *count) {
    if(padding!=0 && padding!=0x4000)return -4;
    return ec_signature(key,padding ? "algid:sign:ECDSA:digest-RFC4754" : "algid:sign:ECDSA:digest-X962",data,length,NULL,0,signature,count,0);
}
static int ec_raw_verify(struct SecurityKey *key,uint32_t padding,const void *data,size_t length,const void *signature,size_t count) {
    if(padding!=0 && padding!=0x4000)return -4;
    return ec_signature(key,padding ? "algid:sign:ECDSA:digest-RFC4754" : "algid:sign:ECDSA:digest-X962",data,length,signature,count,NULL,NULL,1);
}
static Word security_create_signature(struct SecurityKey *key,Word algorithm,Word data,Word *error) {
    if(error)*error=0;if(!security_algorithm_supported(key,0,algorithm) || !data)return security_error(error,-4,"Unsupported signature operation");
    struct DataView view=data_view(data,"SecKeyCreateSignature");unsigned char bytes[144];size_t size=sizeof(bytes);
    int code=ec_signature(key,string_bytes(algorithm,"ECDSA algorithm"),view.bytes,view.length,NULL,0,bytes,&size,0);
    return code ? security_error(error,code,"Signing failed") : data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"ECDSA signature",bytes,size);
}
static unsigned char security_verify_signature(struct SecurityKey *key,Word algorithm,Word data,Word signature,Word *error) {
    if(error)*error=0;if(!security_algorithm_supported(key,1,algorithm) || !data || !signature)return (unsigned char)security_error(error,-4,"Unsupported verification operation");
    struct DataView view=data_view(data,"SecKeyVerifySignature"),signed_data=data_view(signature,"SecKeyVerifySignature");
    int code=ec_signature(key,string_bytes(algorithm,"ECDSA algorithm"),view.bytes,view.length,signed_data.bytes,signed_data.length,NULL,NULL,1);
    if(code)security_error(error,code,"Signature verification failed");return code==0;
}
static Word security_exchange(struct SecurityKey *key,Word algorithm,struct SecurityKey *peer,struct GuestMap *parameters,Word *error) {
    if(error)*error=0;if(!security_algorithm_supported(key,4,algorithm) || !security_valid_key(peer) || !peer->ec || peer->private_key || key->bits!=peer->bits)return security_error(error,-50,"Invalid key exchange");
    if(parameters && parameters->count)return security_error(error,-4,"KDF parameters require an implemented KDF algorithm");
    JNIEnv *env=attached_environment("SecKeyCopyKeyExchangeResult");if((*env)->PushLocalFrame(env,8)<0){(*env)->ExceptionClear(env);return security_error(error,-2070,"JNI allocation failed");}
    jclass type=host_class_local(env);jmethodID method=type ? (*env)->GetMethodID(env,type,"ecExchange","(Ljava/security/Key;Ljava/security/Key;)[B") : NULL;
    jbyteArray bytes=method ? host_call_object(env,method,key->java,peer->java) : NULL;Word result=0;
    if(bytes && !(*env)->ExceptionCheck(env)){jsize count=(*env)->GetArrayLength(env,bytes);unsigned char secret[66];if(count>0 && count<=(jsize)sizeof(secret)){(*env)->GetByteArrayRegion(env,bytes,0,count,(void *)secret);
        if(!(*env)->ExceptionCheck(env))result=data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"ECDH shared secret",secret,count);memset(secret,0,sizeof(secret));}}
    if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);(*env)->PopLocalFrame(env,NULL);return result ? result : security_error(error,-2070,"Key exchange failed");
}
static Word resolve_ec_import(const char *name) {
    if(!strcmp(name,"_SecKeyCreateWithData"))return (Word)security_key_with_data;
    if(!strcmp(name,"_SecKeyCreateRandomKey"))return (Word)security_random_key;
    if(!strcmp(name,"_SecKeyCopyPublicKey"))return (Word)security_copy_public_key;
    if(!strcmp(name,"_SecKeyCopyExternalRepresentation"))return (Word)security_key_export;
    if(!strcmp(name,"_SecKeyCopyAttributes"))return (Word)security_key_attributes;
    if(!strcmp(name,"_SecKeyIsAlgorithmSupported"))return (Word)security_algorithm_supported;
    if(!strcmp(name,"_SecKeyCreateSignature"))return (Word)security_create_signature;
    if(!strcmp(name,"_SecKeyVerifySignature"))return (Word)security_verify_signature;
    if(!strcmp(name,"_SecKeyCopyKeyExchangeResult"))return (Word)security_exchange;
    if(!strcmp(name,"_SecTrustCopyKey"))return (Word)trust_copy_public_key;
    return 0;
}
