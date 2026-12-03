struct ParagraphState { Word object,tabs; long integers[3]; double metrics[12]; float hyphen; struct ParagraphState *next; };
static struct ParagraphState *paragraph_states;
static const char *const paragraph_integers[]={"alignment","lineBreakMode","baseWritingDirection"};
static const char *const paragraph_metrics[]={"lineSpacing","paragraphSpacing","firstLineHeadIndent","headIndent","tailIndent","minimumLineHeight","maximumLineHeight","lineHeightMultiple","paragraphSpacingBefore","defaultTabInterval","minimumLineSpacing","maximumLineSpacing"};
static struct ParagraphState *paragraph_state(Word object) {
    for (struct ParagraphState *s=paragraph_states;s;s=s->next) if (s->object==object) return s;
    struct ParagraphState *s=calloc(1,sizeof(*s)); if (!s) stop("Allocation failed","NSParagraphStyle");
    s->object=object; s->integers[0]=4; s->integers[2]=-1; s->tabs=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));
    s->next=paragraph_states; paragraph_states=s; return s;
}
static int paragraph_property(const char *selector,const char *const *names,unsigned count,int setter) {
    for (unsigned i=0;i<count;++i) {
        const char *name=names[i]; size_t n=strlen(name);
        if (!setter && !strcmp(selector,name)) return i;
        if (setter && strlen(selector)==n+4 && !strncmp(selector,"set",3) && selector[3]==name[0]-'a'+'A' && !memcmp(selector+4,name+1,n-1) && selector[n+3]==':') return i;
    }
    return -1;
}
static void paragraph_set_integer(Word object,const char *selector,long value) { paragraph_state(object)->integers[paragraph_property(selector,paragraph_integers,COUNT(paragraph_integers),1)]=value; }
static Word paragraph_get_integer(Word object,const char *selector) { return paragraph_state(object)->integers[paragraph_property(selector,paragraph_integers,COUNT(paragraph_integers),0)]; }
static void paragraph_set_metric(Word object,const char *selector,double value) { paragraph_state(object)->metrics[paragraph_property(selector,paragraph_metrics,COUNT(paragraph_metrics),1)]=value; }
static double paragraph_get_metric(Word object,const char *selector) { return paragraph_state(object)->metrics[paragraph_property(selector,paragraph_metrics,COUNT(paragraph_metrics),0)]; }
static void paragraph_set_hyphen(Word object,const char *selector,float value) { paragraph_state(object)->hyphen=value; }
static float paragraph_get_hyphen(Word object) { return paragraph_state(object)->hyphen; }
static void paragraph_set_tabs(Word object,const char *selector,Word tabs) { paragraph_state(object)->tabs=tabs ? sequence_copy((void *)tabs,"copy") : sequence_empty(external_class("_OBJC_CLASS_$_NSArray")); }
static Word paragraph_get_tabs(Word object) { return paragraph_state(object)->tabs; }
static Word paragraph_copy(Word object,const char *selector) {
    Word copy=host_allocate(external_class(!strncmp(selector,"mutable",7) ? "_OBJC_CLASS_$_NSMutableParagraphStyle" : "_OBJC_CLASS_$_NSParagraphStyle"));
    struct ParagraphState *source=paragraph_state(object),*dest=paragraph_state(copy); struct ParagraphState *next=dest->next;
    *dest=*source; dest->object=copy; dest->next=next; return copy;
}
static Word paragraph_default(Word cls) { Word object=host_allocate(cls); paragraph_state(object); return object; }
static Method ui_paragraph_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver || (strcmp(receiver,"_OBJC_CLASS_$_NSParagraphStyle") && strcmp(receiver,"_OBJC_CLASS_$_NSMutableParagraphStyle"))) return NULL;
    if (class_receiver) return !strcmp(selector,"defaultParagraphStyle") ? (Method)paragraph_default : NULL;
    if (!strcmp(selector,"copy") || !strcmp(selector,"mutableCopy") || !strcmp(selector,"copyWithZone:") || !strcmp(selector,"mutableCopyWithZone:")) return (Method)paragraph_copy;
    if (paragraph_property(selector,paragraph_integers,COUNT(paragraph_integers),0)>=0) return (Method)paragraph_get_integer;
    if (paragraph_property(selector,paragraph_metrics,COUNT(paragraph_metrics),0)>=0) return (Method)paragraph_get_metric;
    if (!strcmp(selector,"hyphenationFactor")) return (Method)paragraph_get_hyphen;
    if (!strcmp(selector,"tabStops")) return (Method)paragraph_get_tabs;
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSMutableParagraphStyle")) {
        if (paragraph_property(selector,paragraph_integers,COUNT(paragraph_integers),1)>=0) return (Method)paragraph_set_integer;
        if (paragraph_property(selector,paragraph_metrics,COUNT(paragraph_metrics),1)>=0) return (Method)paragraph_set_metric;
        if (!strcmp(selector,"setHyphenationFactor:")) return (Method)paragraph_set_hyphen;
        if (!strcmp(selector,"setTabStops:")) return (Method)paragraph_set_tabs;
    }
    return NULL;
}

struct TextContainer { Word isa,owner,manager;double padding;struct GuestSize size;Word maximum_lines,line_break;unsigned width_tracks,height_tracks;struct MetalLifetime lifetime; };
struct TextFieldState;
static void textkit_container_changed(struct TextContainer *,const char *);
static void textkit_editor_connect(Word,Word),textkit_editor_disconnect(struct TextFieldState *);
static void textkit_editor_plain(Word,const char *,Word),textkit_editor_attributed(Word,const char *,Word);
static void textkit_editor_edit(Word,struct GuestRange,Word);
static void ui_dynamic_text_changed(Word);
static void textkit_editor_style(struct TextFieldState *,int,const char *);
static Word textkit_editor_storage(Word),textkit_editor_manager(Word);
static void textkit_edited(Word,unsigned,struct GuestRange,int64_t);
static struct GuestSize text_container_size(struct TextContainer *);
static void textkit_editor_geometry(struct TextFieldState *,const char *);
static Method textkit_method(Word,const char *,const char *,int);
static void text_container_destroy(Word object) { key_observers_remove_object(object);free((void *)object); }
static Word text_container_allocate(Word cls) {
    struct TextContainer *container=calloc(1,sizeof(*container));
    if(!container)stop("Allocation failed","NSTextContainer");
    if(cls!=external_class("_OBJC_CLASS_$_NSTextContainer")){free(container);stop("Native text container layout unavailable","alloc");}
    container->isa=cls;container->padding=5;container->size=(struct GuestSize){0,0};
    metal_lifetime_init((Word)container,offsetof(struct TextContainer,lifetime),text_container_destroy);
    return (Word)container;
}
struct TextFieldState {
    Word object,properties[17],attributed,detection,synced_owner,search_owner,link_attributes,storage;
    Word accessories[2],alert_owner;
    unsigned accessory_modes[2],accessory_layout;
    struct GuestInsets insets;
    struct GuestRange selection;
    struct TextContainer *container;
    unsigned multiline,editable,selectable,revision,synced_revision,synced,closed,delegate_epoch,delegate_cached,visual,dynamic_type;
    Method callbacks[8];
    float metrics[21];int options[26];
    struct TextFieldState *next;
};
static struct TextFieldState *text_fields;
static Word text_first_responder;
static void text_field_sync(Word);
static void ui_alert_field_sync(Word,int);
struct NamedImageState { Word image,asset,traits,original,frames; double scale,duration; Word mode,orientation; struct NamedImageState *next; };
static pthread_mutex_t image_state_mutex;static pthread_once_t image_state_once=PTHREAD_ONCE_INIT;
static void image_state_initialize(void) { pthread_mutexattr_t attr;pthread_mutexattr_init(&attr);pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE);pthread_mutex_init(&image_state_mutex,&attr);pthread_mutexattr_destroy(&attr); }
static void image_state_unlock(void *unused) { pthread_mutex_unlock(&image_state_mutex); }
#define IMAGE_STATE_SCOPE() \
    pthread_once(&image_state_once,image_state_initialize);pthread_mutex_lock(&image_state_mutex); \
    GUEST_CALL_BOUNDARY(image_call)={.previous=active_guest_call_boundary,.unwind_cleanup=image_state_unlock};active_guest_call_boundary=&image_call; \
    if(setjmp(image_call.environment)){active_guest_call_boundary=image_call.previous;pthread_mutex_unlock(&image_state_mutex);propagate_guest_failure();}
static struct NamedImageState *named_images;
static Word ui_image_named_bundle(Word,const char *,Word,Word,Word);
static Word ui_image_catalogue(Word,const char *,Word,Word,Word);
static double traits_scale(Word);
static struct NamedImageState *named_image_state(Word image) {
    IMAGE_STATE_SCOPE();
    for (struct NamedImageState *state=named_images;state;state=state->next) if (state->image==image) return state;
    struct NamedImageState *state=calloc(1,sizeof(*state)); if (!state) stop("Allocation failed","UIImage metadata");
    state->image=image; state->scale=1; state->next=named_images; named_images=state; return state;
}
#include "image_catalogue.inc"
static Word ui_image_named_resource(Word cls,const char *selector,Word name,Word source,Word traits) {
    if (!name) return 0;
    Word catalogued=ui_image_catalogue(cls,selector,name,source,traits);if(catalogued)return catalogued;
    const char *text=string_bytes(name,selector); const char *extension=strrchr(text,'.');
    if (extension && strchr(extension,'/')) extension=NULL;
    size_t prefix=extension ? (size_t)(extension-text) : strlen(text);
    unsigned preferred=screen_scale()>2 ? 3 : screen_scale()>1 ? 2 : 1;
    long idiom=(long)device_idiom();
    if(traits){Method scale=find_implementation(traits,"displayScale"),interface=find_implementation(traits,"userInterfaceIdiom");
        if(scale){double value=((double (*)(Word,const char *))scale)(traits,"displayScale");if(isfinite(value) && value>0)preferred=value>2 ? 3 : value>1 ? 2 : 1;}
        if(interface){long value=(long)interface(traits,"userInterfaceIdiom",0,0,0,0);if(value>=0)idiom=value;}
    }
    const char *device=idiom==1 ? "~ipad" : idiom==0 ? "~iphone" : "";
    const char *formats[]={extension ? extension : ".png",".jpg",".jpeg",".heic",".webp",".gif"};
    const char *at=strrchr(text,'@');unsigned explicit_scale=0;
    if(at && at<text+prefix){char *end=NULL;unsigned long value=strtoul(at+1,&end,10);if(end && *end=='x' && end<text+prefix && (end+1==text+prefix || end[1]=='~') && value && value<=UINT_MAX)explicit_scale=(unsigned)value;}
    const char *device_at=strrchr(text,'~');int explicit_device=device_at && device_at<text+prefix && (!strncmp(device_at,"~iphone",7) || !strncmp(device_at,"~ipad",5));
    size_t stem=explicit_device ? (size_t)(device_at-text) : prefix,device_length=explicit_device ? prefix-stem : strlen(device);
    unsigned scales[3]={preferred,preferred==3 ? 2 : preferred==2 ? 3 : 2,preferred==1 ? 3 : 1};
    for(unsigned format=0;format<(extension ? 1 : COUNT(formats));++format)for(unsigned i=0;i<(explicit_scale ? 1 : 3);++i)for(unsigned variant=0;variant<(*device && !explicit_device ? 2 : 1);++variant){
        char filename[PATH_MAX],density[32]={0};unsigned scale=explicit_scale ? explicit_scale : scales[i];
        if(!explicit_scale && scale>1)snprintf(density,sizeof(density),"@%ux",scale);
        int length=snprintf(filename,sizeof(filename),"%.*s%s%.*s%s",(int)stem,text,density,(int)(explicit_device || variant==0 ? device_length : 0),explicit_device ? device_at : device,formats[format]);
        if(length<0 || (size_t)length>=sizeof(filename))return 0;
        Word path=bundle_resource(source ? source : (Word)&bundle,selector,copy_string(filename),0);if(!path)continue;
        Word data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,path),image=image_from_data(cls,selector,(void *)data);
        if(image){named_image_state(image)->scale=scale;LOG("Original named image loaded: %s",filename);return image;}
    }
    LOG_LIMITED(24,"Named image resource unavailable: %s",text);
    return 0;
}
static Word ui_image_named(Word cls,const char *selector,Word name) { return ui_image_named_bundle(cls,selector,name,0,0); }
static int traits_contains_values(Word,Word);
static Word traits_equal(Word,const char *,Word);
struct ImageAssetEntry { Word image,traits,resolved;struct ImageAssetEntry *next; };
struct ImageAsset { Word isa,name,bundle;struct ImageAssetEntry *entries;struct ImageAsset *next; };
static struct ImageAsset *named_image_assets;
static void image_variant_destroy(Word object) {
    IMAGE_STATE_SCOPE();
    struct NamedImageState **slot=&named_images;while(*slot && (*slot)->image!=object)slot=&(*slot)->next;
    struct NamedImageState *state=*slot;if(state)*slot=state->next;
    if(state){metal_object_release(state->asset);metal_object_release(state->traits);metal_object_release(state->original);metal_object_release(state->frames);free(state);}
    struct HostObject *image=(void *)object;if(image->content[3]!=image->content[0])metal_object_release(image->content[3]);metal_object_release(image->content[0]);free((void *)object);
}
static Word image_variant_copy(Word object,Word asset,Word traits,Word mode) {
    IMAGE_STATE_SCOPE();
    struct HostObject *copy=malloc(sizeof(*copy));if(!copy)stop("Allocation failed","UIImage variant");*copy=*(struct HostObject *)object;
    metal_object_retain(copy->content[0]);if(copy->content[3]!=copy->content[0])metal_object_retain(copy->content[3]);struct NamedImageState *source=named_image_state(object),*state=named_image_state((Word)copy);
    state->scale=source->scale;state->mode=mode;state->asset=metal_object_retain(asset);state->traits=metal_object_retain(traits);state->original=metal_object_retain(source->original);state->orientation=source->orientation;state->frames=metal_object_retain(source->frames);state->duration=source->duration;
    allocation_lifetime_init((Word)copy,image_variant_destroy,0);return metal_object_autorelease((Word)copy);
}
static void image_asset_destroy(Word object) {
    IMAGE_STATE_SCOPE();
    struct ImageAsset *asset=(void *)object;while(asset->entries){struct ImageAssetEntry *entry=asset->entries;asset->entries=entry->next;destroy_weak(&entry->resolved);metal_object_release(entry->image);metal_object_release(entry->traits);free(entry);}
    metal_object_release(asset->name);metal_object_release(asset->bundle);free(asset);
}
static Word image_asset_allocate(Word cls) {
    struct ImageAsset *asset=calloc(1,sizeof(*asset));if(!asset)stop("Allocation failed","UIImageAsset");asset->isa=cls;allocation_lifetime_init((Word)asset,image_asset_destroy,0);return (Word)asset;
}
static void image_asset_register(Word object,const char *selector,Word image,Word traits) {
    IMAGE_STATE_SCOPE();
    if(!image || !class_inherits(read_word(image),external_class("_OBJC_CLASS_$_UIImage")) || !traits || read_word(traits)!=external_class("_OBJC_CLASS_$_UITraitCollection"))stop("Invalid image asset registration",selector);
    struct ImageAsset *asset=(void *)object;struct ImageAssetEntry *entry=asset->entries;
    while(entry && !traits_equal(entry->traits,"isEqual:",traits))entry=entry->next;
    /* Neutral image copies prevent asset/variant ownership cycles. */
    Word copy=metal_object_retain(image_variant_copy(image,0,traits,named_image_state(image)->mode));
    if(!entry){entry=calloc(1,sizeof(*entry));if(!entry){metal_object_release(copy);stop("Allocation failed",selector);}entry->traits=metal_object_retain(traits);entry->next=asset->entries;asset->entries=entry;}
    Word old=entry->image;entry->image=copy;destroy_weak(&entry->resolved);metal_object_release(old);
}
static void image_asset_unregister(Word object,const char *selector,Word traits) {
    IMAGE_STATE_SCOPE();
    struct ImageAssetEntry **slot=&((struct ImageAsset *)object)->entries;
    while(*slot){struct ImageAssetEntry *entry=*slot;if(traits_equal(entry->traits,"isEqual:",traits)){*slot=entry->next;destroy_weak(&entry->resolved);metal_object_release(entry->image);metal_object_release(entry->traits);free(entry);return;}slot=&entry->next;}
}
static Word image_asset_image(Word object,const char *selector,Word traits) {
    IMAGE_STATE_SCOPE();
    struct ImageAsset *asset=(void *)object;if(!traits)traits=traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),selector);
    if(read_word(traits)!=external_class("_OBJC_CLASS_$_UITraitCollection"))stop("Unsupported image traits",selector);
    struct ImageAssetEntry *best=NULL;unsigned score=0;
    for(struct ImageAssetEntry *entry=asset->entries;entry;entry=entry->next)if(traits_contains_values(traits,entry->traits)){
        struct HostObject *value=(void *)entry->traits;unsigned specificity=(value->content[0]!=0)+(value->content[1]!=0);
        for(unsigned i=0;i<10;++i)specificity+=((value->content[2]>>(i*4))&15)!=0;
        if(!best || specificity>score){best=entry;score=specificity;}
    }
    if(best){Word cached=load_weak_retained(&best->resolved);if(cached){struct NamedImageState *state=named_image_state(cached);if(traits_equal(state->traits,"isEqual:",traits))return metal_object_autorelease(cached);metal_object_release(cached);}}
    Word image=best ? best->image : asset->name ? ui_image_named_resource(external_class("_OBJC_CLASS_$_UIImage"),selector,asset->name,asset->bundle,traits) : 0;
    if(image && !best && asset->name)image_asset_register(object,selector,image,traits);
    Word result=image ? image_variant_copy(image,object,traits,named_image_state(image)->mode) : 0;if(best && result)store_weak(&best->resolved,result);if(image && !best && asset->name)metal_object_release(image);return result;
}
static Word ui_image_resolved(Word object,Word traits) {
    if(!object)return 0;struct NamedImageState *state=named_image_state(object);
    if(!state->asset || (state->traits && traits_equal(state->traits,"isEqual:",traits)))return object;
    Word resolved=image_asset_image(state->asset,"Image trait resolution",traits);
    if(resolved && named_image_state(resolved)->mode!=state->mode)resolved=image_variant_copy(resolved,state->asset,traits,state->mode);
    return resolved ? resolved : object;
}
static Word ui_image_named_bundle(Word cls,const char *selector,Word name,Word source,Word traits) {
    IMAGE_STATE_SCOPE();
    if(!name)return 0;if(!source)source=(Word)&bundle;struct ImageAsset *asset=named_image_assets;
    while(asset && (asset->bundle!=source || !same_objects(asset->name,name)))asset=asset->next;
    if(!asset){asset=(void *)image_asset_allocate(external_class("_OBJC_CLASS_$_UIImageAsset"));asset->name=text_copy(name,"copy");asset->bundle=metal_object_retain(source);asset->next=named_image_assets;named_image_assets=asset;}
    Word result=image_asset_image((Word)asset,selector,traits);
    unsigned count=0;struct ImageAsset **slot=&named_image_assets;while(*slot){++count;if(count>64 && *slot!=asset){struct ImageAsset *old=*slot;*slot=old->next;old->next=NULL;metal_object_release((Word)old);}else slot=&(*slot)->next;}
    return result;
}
static Word ui_image_asset(Word object) { return named_image_state(object)->asset; }
static Word ui_image_traits(Word object,const char *selector) { Word traits=named_image_state(object)->traits;return traits ? traits : traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),selector); }
static Word ui_image_rendering(Word object,const char *selector,Word mode) {
    if (mode>2) stop("Invalid UIImage rendering mode",selector);
    struct NamedImageState *source=named_image_state(object);return image_variant_copy(object,source->asset,source->traits,mode);
}
static Word ui_image_mode(Word object) { return named_image_state(object)->mode; }
static double ui_image_scale(Word object) { return named_image_state(object)->scale; }
static struct ImageSize ui_image_size(Word object) {
    struct ImageSize size=image_size((void *)object); double scale=ui_image_scale(object);
    return (struct ImageSize){size.width/scale,size.height/scale};
}
static void image_context_begin(struct GuestSize,unsigned char,double);
static void image_context_end(void);
static Word image_context_current(void),image_context_image(void);
static void drawing_fill_color(Word,Word),drawing_stroke_color(Word,Word);
static void drawing_translate(Word,double,double);
static void drawing_image_command(Word,struct GuestRect,Word,unsigned,unsigned);
static void ui_color_set(Word object,const char *selector) {
    Word c=image_context_current(); if (!c) return;
    if (strcmp(selector,"setStroke")) drawing_fill_color(c,object);
    if (strcmp(selector,"setFill")) drawing_stroke_color(c,object);
}
static void ui_image_draw(Word object,const char *selector,struct GuestRect rect) { Word c=image_context_current(); if (c) drawing_image_command(c,rect,object,27,0); }
static void ui_image_draw_point(Word object,const char *selector,struct GuestPoint point) { struct ImageSize size=ui_image_size(object); ui_image_draw(object,selector,(struct GuestRect){point.x,point.y,size.width,size.height}); }
static Word ui_image_data_scale(Word cls,const char *selector,Word data,double scale) {
    if (!isfinite(scale) || scale<=0) return 0;
    Word image=image_from_data(cls,selector,(void *)data); if (image) named_image_state(image)->scale=scale; return image;
}
static Word ui_image_init_data_scale(Word object,const char *selector,Word data,double scale) { Word result=ui_image_data_scale(read_word(object),selector,data,scale); free((void *)object); return result; }
static Word ui_image_init_data(Word object,const char *selector,Word data) { return ui_image_init_data_scale(object,selector,data,1); }
static Word ui_image_init_cg(Word object,const char *selector,struct HostObject *image) {
    Word data=image && image->isa==external_class("_OBJC_CLASS_$_UIImage") ? image->content[0] : 0;
    return ui_image_init_data_scale(object,selector,data,1);
}
static Word ui_image_cg(Word object) { IMAGE_STATE_SCOPE();Word original=named_image_state(object)->original;return original ? original : object; }
static Word drawing_data_from_java(JNIEnv *,jbyteArray,const char *);
static Word ui_image_orientation(Word object) { IMAGE_STATE_SCOPE();return named_image_state(object)->orientation; }
static Word ui_image_cg_scale(Word cls,const char *selector,Word original,double scale,Word orientation) {
    if(!original || !class_inherits(read_word(original),external_class("_OBJC_CLASS_$_UIImage")) || !isfinite(scale) || scale<=0 || orientation>7)return 0;
    Word data=image_png((void *)original);if(!data)return 0;Word converted=data;
    if(orientation){struct DataView bytes=data_view(data,selector);if(bytes.length>INT_MAX)return 0;JNIEnv *env=attached_environment(selector);jclass type=host_class_local(env);jmethodID method=(*env)->GetMethodID(env,type,"orientGuestImage","([BI)[B");(*env)->DeleteLocalRef(env,type);jbyteArray input=(*env)->NewByteArray(env,(jsize)bytes.length);if(!input)stop("Allocation failed",selector);(*env)->SetByteArrayRegion(env,input,0,(jsize)bytes.length,(const jbyte *)bytes.bytes);jbyteArray output=host_call_object(env,method,input,(jint)orientation);(*env)->DeleteLocalRef(env,input);converted=drawing_data_from_java(env,output,selector);}
    Word image=converted ? image_from_data(cls,selector,(void *)converted) : 0;if(image){IMAGE_STATE_SCOPE();struct NamedImageState *state=named_image_state(image);state->scale=scale;state->orientation=orientation;state->original=metal_object_retain(original);}if(converted!=data)metal_object_release(converted);return metal_object_autorelease(image);
}
static Word ui_image_cg_plain(Word cls,const char *selector,Word image) { return ui_image_cg_scale(cls,selector,image,1,0); }
static Word ui_image_init_cg_scale(Word object,const char *selector,Word image,double scale,Word orientation) { Word result=metal_object_retain(ui_image_cg_scale(read_word(object),selector,image,scale,orientation));free((void *)object);return result; }
static Word ui_image_file(Word cls,const char *selector,Word file) { Word data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,file); return image_from_data(cls,selector,(void *)data); }
static Word ui_image_hash(Word object) { return object>>4; }
static Word ui_image_frames(Word object) { IMAGE_STATE_SCOPE();return named_image_state(object)->frames; }
static double ui_image_duration(Word object) { IMAGE_STATE_SCOPE();return named_image_state(object)->duration; }
static Word ui_image_animated(Word cls,const char *selector,Word frames,double duration) {
    if(!isfinite(duration) || duration<=0)return 0;struct ArrayView values=array_view(frames,selector);if(!values.count)return 0;
    for(size_t i=0;i<values.count;++i){Word image=array_view_at(&values,i,selector);if(!image || !class_inherits(read_word(image),external_class("_OBJC_CLASS_$_UIImage")))stop("Invalid animated image frame",selector);}
    Word first=array_view_at(&values,0,selector),result=image_variant_copy(first,0,0,named_image_state(first)->mode);
    IMAGE_STATE_SCOPE();struct NamedImageState *state=named_image_state(result);Word copy=(Word)ui_array_snapshot(frames,selector);metal_object_release(state->frames);state->frames=copy;state->duration=duration;return result;
}
static Word ui_image_animated_named(Word cls,const char *selector,Word name,double duration) {
    if(!name || !isfinite(duration) || duration<=0)return 0;Word frames=sequence_empty(external_class("_OBJC_CLASS_$_NSArray"));const char *prefix=string_bytes(name,selector);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=collection_unwind,.unwind_state=(void *)frames};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word result=0;
    if(!failed){for(unsigned i=0;i<10000;++i){char file[PATH_MAX];int n=snprintf(file,sizeof(file),"%s%u",prefix,i);if(n<0 || (size_t)n>=sizeof(file))stop("Animated image name too long",selector);Word image=ui_image_named(cls,selector,copy_string(file));if(!image)break;sequence_add((void *)frames,selector,image);}result=ui_image_animated(cls,selector,frames,duration);}
    active_guest_call_boundary=call.previous;metal_object_release(frames);if(failed)propagate_guest_failure();return result;
}
struct TextAttachmentState { Word object,data,type,image; struct TextAttachmentState *next; };
static struct TextAttachmentState *text_attachments;
static struct TextAttachmentState *text_attachment(Word object) {
    for (struct TextAttachmentState *state=text_attachments;state;state=state->next) if (state->object==object) return state;
    struct TextAttachmentState *state=calloc(1,sizeof(*state)); if (!state) stop("Allocation failed","NSTextAttachment");
    state->object=object; state->next=text_attachments; text_attachments=state; return state;
}
static Word ui_attachment_init(Word object,const char *selector,Word data,Word type) {
    struct TextAttachmentState *state=text_attachment(object); state->data=data; state->type=type; return object;
}
static void ui_attachment_image(Word object,const char *selector,Word image) { store_strong(&text_attachment(object)->image,image); }
static Word ui_attachment_get_image(Word object) { return text_attachment(object)->image; }
static const char *const text_field_properties[]={"text","placeholder","textColor","font","borderStyle","clearButtonMode","returnKeyType",
    "contentVerticalAlignment","contentHorizontalAlignment","autocapitalizationType","autocorrectionType","textAlignment","delegate",
    "keyboardType","spellCheckingType","secureTextEntry","enabled"};
static Word ui_font_system(Word,const char *,double);
static Word ui_attributes_copy(Word source,const char *selector) { return source ? map_copy((void *)source,"copy") : 0; }
static Word ui_color_black(Word,const char *);
static Word attributed_string(Word);
static Word attributed_init(Word,const char *,Word,Word);
static Word attributed_copy(Word,const char *);
static void input_selection_changed(Word);
static Word text_resign(Word);
static struct TextFieldState *text_field_state(Word object) {
    struct TextFieldState *existing=view_state(object)->input;if(existing)return existing;
    for (struct TextFieldState *field=text_fields;field;field=field->next) if (field->object==object) return field;
    struct TextFieldState *field=calloc(1,sizeof(*field));
    if (!field) stop("Allocation failed","UITextField attributes");
    field->object=object; field->properties[0]=copy_string(""); field->properties[9]=2; field->properties[16]=1;
    field->multiline=class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UITextView"));field->revision=1;
    if(field->multiline){field->editable=field->selectable=1;field->insets=(struct GuestInsets){8,0,8,0};field->properties[11]=4;
        field->properties[2]=ui_color_black(external_class("_OBJC_CLASS_$_UIColor"),"blackColor");field->properties[3]=ui_font_system(external_class("_OBJC_CLASS_$_UIFont"),"systemFontOfSize:",12);view_state(object)->input=field;}
    view_state(object)->input=field;
    field->next=text_fields; text_fields=field; return field;
}
static int text_accessory_visible(struct TextFieldState *field,unsigned side) {
    unsigned mode=field->accessory_modes[side];int editing=text_first_responder==field->object;
    return field->accessories[side] && (mode==3 || (mode==1 && editing) || (mode==2 && !editing));
}
static struct GuestRect text_accessory_rect(Word object,const char *selector,struct GuestRect bounds) {
    unsigned side=!strcmp(selector,"rightViewRectForBounds:");Word accessory=text_field_state(object)->accessories[side];
    struct GuestRect frame=accessory ? view_state(accessory)->frame : (struct GuestRect){0};
    return (struct GuestRect){bounds.x+(side ? bounds.width-frame.width : 0),bounds.y+(bounds.height-frame.height)*.5,frame.width,frame.height};
}
static struct GuestRect text_content_rect(Word object,const char *selector,struct GuestRect bounds) {
    struct TextFieldState *field=text_field_state(object);double left=bounds.x,right=bounds.x+bounds.width;
    for(unsigned side=0;side<2;++side)if(text_accessory_visible(field,side)){
        const char *name=side ? "rightViewRectForBounds:" : "leftViewRectForBounds:";Method method=find_implementation(object,name);
        struct GuestRect rect=((struct GuestRect (*)(Word,const char *,struct GuestRect))method)(object,name,bounds);
        if(side)right=fmin(right,rect.x);else left=fmax(left,rect.x+rect.width);
    }
    bounds.x=left;bounds.width=fmax(0,right-left);return bounds;
}
static void text_accessories_layout(struct TextFieldState *field) {
    if(field->multiline || field->accessory_layout || (!field->accessories[0] && !field->accessories[1]))return;
    field->accessory_layout=1;
    for(unsigned side=0;side<2;++side){Word accessory=field->accessories[side];if(!accessory)continue;
        const char *name=side ? "rightViewRectForBounds:" : "leftViewRectForBounds:";Method method=find_implementation(field->object,name);
        struct GuestRect frame=((struct GuestRect (*)(Word,const char *,struct GuestRect))method)(field->object,name,view_state(field->object)->bounds);
        if(memcmp(&view_state(accessory)->frame,&frame,sizeof(frame)))view_set_frame(accessory,name,frame);
        int hidden=!text_accessory_visible(field,side);if(view_state(accessory)->hidden!=hidden)view_hidden(accessory,"Text field accessory visibility",hidden);
    }
    field->accessory_layout=0;
}
static Word text_accessory_get(Word object,const char *selector) {
    struct TextFieldState *field=text_field_state(object);unsigned side=!strncmp(selector,"right",5);
    return strstr(selector,"Mode") ? field->accessory_modes[side] : field->accessories[side];
}
static void text_accessory_set(Word object,const char *selector,Word value) {
    struct TextFieldState *field=text_field_state(object);unsigned side=!strncmp(selector,"setRight",8);
    if(strstr(selector,"Mode")){if(value>3)stop("Invalid text field accessory mode",selector);field->accessory_modes[side]=value;}
    else {
        if(value && !class_inherits(read_word(value),external_class("_OBJC_CLASS_$_UIView")))stop("Invalid text field accessory view",selector);
        if(value==field->accessories[side])return;
        Word old=field->accessories[side];field->accessories[side]=metal_object_retain(value);
        if(old && view_state(old)->parent==object)view_remove(old);
        if(value)view_add(object,selector,value);metal_object_release(old);
    }
    ++field->revision;text_accessories_layout(field);ui_input_sync(object);
}
static Word text_editor_container(Word object) {
    struct TextFieldState *field=text_field_state(object);
    if(!field->container)textkit_editor_connect(object,0);
    return (Word)field->container;
}
static double text_container_padding(struct TextContainer *container) { return container->padding; }
static void text_container_set_padding(struct TextContainer *container,const char *selector,double padding) {
    if(!isfinite(padding) || padding<0)stop("Invalid line fragment padding",selector);
    if(container->padding==padding)return;
    container->padding=padding;
    textkit_container_changed(container,selector);
}
static int text_field_property(const char *selector,int setter) {
    size_t length=strlen(selector);
    for (unsigned i=0;i<COUNT(text_field_properties);++i) {
        const char *name=text_field_properties[i];
        if (!setter && !strcmp(selector,name)) return (int)i;
        if (setter && length==strlen(name)+4 && !strncmp(selector,"set",3) && selector[length-1]==':' &&
            selector[3]==(char)(name[0]>='a' && name[0]<='z' ? name[0]-'a'+'A' : name[0]) && !memcmp(selector+4,name+1,strlen(name)-1)) return (int)i;
    }
    return -1;
}
static Word text_field_get(Word object,const char *selector) { return text_field_state(object)->properties[text_field_property(selector,0)]; }
static void text_field_set(Word object,const char *selector,Word value) {
    struct TextFieldState *field=text_field_state(object);
    int index=text_field_property(selector,1);
    if(index==0 && field->multiline){textkit_editor_plain(object,selector,value);return;}
    if (index==0 || index==1) value=value ? text_copy(value,"copy") : index==0 ? copy_string("") : 0;
    if(index==2)store_strong(&field->properties[index],value);else field->properties[index]=value;++field->revision;
    if(index==0){field->attributed=0;size_t length=string_length(value,"Text input");if(field->selection.location>length)field->selection=(struct GuestRange){length,0};else if(field->selection.length>length-field->selection.location)field->selection.length=length-field->selection.location;}
    if(index==12){field->delegate_cached=0;if(field->multiline)ui_scroll_input_delegate(object,value);}
    if(field->multiline && (index==2 || index==3 || index==11))textkit_editor_style(field,index,selector);
    if(field->multiline || field->visual || field->alert_owner)ui_input_sync(object);else if (text_first_responder==object) text_field_sync(object);if(field->search_owner)ui_search_field_sync(field->search_owner);
}
static Word text_editor_init(Word object,const char *selector,struct GuestRect frame,Word container) {
    view_init_frame(object,selector,frame);text_field_state(object);textkit_editor_connect(object,container);ui_input_sync(object);return object;
}
static Word text_editor_frame(Word object,const char *selector,struct GuestRect frame){return text_editor_init(object,selector,frame,0);}
static Word text_editor_plain(Word object,const char *selector){return text_editor_init(object,selector,(struct GuestRect){0},0);}
static void text_editor_attributed(Word object,const char *selector,Word value){textkit_editor_attributed(object,selector,value);}
static void text_editor_link_attributes(Word object,const char *selector,Word value) {
    struct TextFieldState *field=text_field_state(object);Word copy=ui_attributes_copy(value,selector);
    struct GuestMap *old=(void *)field->link_attributes;field->link_attributes=copy;++field->revision;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)ui_input_sync(object);
    active_guest_call_boundary=call.previous;map_destroy(old);if(failed)propagate_guest_failure();
}
/* Public attributes are independent snapshots; the editor may destroy its private map. */
static Word text_editor_get_link_attributes(Word object) { return ui_attributes_copy(text_field_state(object)->link_attributes,"linkTextAttributes"); }
static Word text_editor_get_attributed(Word object){return metal_object_autorelease(attributed_copy(textkit_editor_storage(object),"copy"));}
static struct GuestInsets text_editor_insets(Word object){return text_field_state(object)->insets;}
static void text_editor_set_insets(Word object,const char *selector,struct GuestInsets insets){if(!isfinite(insets.top)||!isfinite(insets.left)||!isfinite(insets.bottom)||!isfinite(insets.right))stop("Invalid text container insets",selector);text_field_state(object)->insets=insets;ui_input_sync(object);}
static struct GuestRange text_editor_selection(Word object){return text_field_state(object)->selection;}
static void text_editor_set_selection(Word object,const char *selector,struct GuestRange range){struct TextFieldState *field=text_field_state(object);size_t length=string_length(field->properties[0],selector);if(range.location>length || range.length>length-range.location)stop("Text selection exceeds content",selector);if(!memcmp(&range,&field->selection,sizeof(range)))return;field->selection=range;ui_input_sync(object);input_selection_changed(object);}
static Word text_editor_property(Word object,const char *selector){struct TextFieldState *field=text_field_state(object);return !strcmp(selector,"isEditable") || !strcmp(selector,"editable") ? field->editable : !strcmp(selector,"isSelectable") || !strcmp(selector,"selectable") ? field->selectable : field->detection;}
static void text_editor_set_property(Word object,const char *selector,Word value){struct TextFieldState *field=text_field_state(object);if(!strcmp(selector,"setEditable:")){if(!value && text_first_responder==object && !text_resign(object))return;field->editable=value!=0;}else if(!strcmp(selector,"setSelectable:")){if(!value && !field->editable && text_first_responder==object && !text_resign(object))return;field->selectable=value!=0;}else{if(value!=UINTPTR_MAX && (value&~(Word)7))stop("Unsupported text data detectors",selector);field->detection=value;}++field->revision;ui_input_sync(object);}
struct UIKitColor { Word isa; double red,green,blue,alpha; Word pattern; };
static Word ui_color_resolved(Word,Word);
static int ui_color_same(Word first,Word second) {
    if(first==second)return 1;Word cls=external_class("_OBJC_CLASS_$_UIColor");
    return first && second && read_word(first)==cls && read_word(second)==cls && !memcmp((char *)first+sizeof(Word),(char *)second+sizeof(Word),sizeof(struct UIKitColor)-sizeof(Word));
}
static Word ui_color_rgba(Word cls,const char *selector,double red,double green,double blue,double alpha) {
    struct UIKitColor *color=calloc(1,sizeof(*color));
    if (!color) stop("Allocation failed",selector);
    *color=(struct UIKitColor){.isa=cls,.red=red,.green=green,.blue=blue,.alpha=alpha}; return (Word)color;
}
static Word ui_color_pattern_image(Word object) { object=ui_color_resolved(object,0);return object && read_word(object)==external_class("_OBJC_CLASS_$_UIColor") ? ((struct UIKitColor *)object)->pattern : 0; }
static double ui_color_opacity(Word object) { object=ui_color_resolved(object,0);return object ? ((struct UIKitColor *)object)->alpha : 0; }
static Word ui_color_pattern(Word cls,const char *selector,Word image) {
    if(!image || !class_inherits(read_word(image),external_class("_OBJC_CLASS_$_UIImage")))stop("Invalid pattern image",selector);
    struct UIKitColor *color=(void *)ui_color_rgba(cls,selector,0,0,0,1);color->pattern=metal_object_retain(image);return (Word)color;
}
static Word ui_color_init_pattern(Word object,const char *selector,Word image) { Word color=ui_color_pattern(read_word(object),selector,image);free((void *)object);return color; }
static Word ui_color_white(Word cls,const char *selector,double white,double alpha) { return ui_color_rgba(cls,selector,white,white,white,alpha); }
static Word ui_color_init_rgba(Word object,const char *selector,double red,double green,double blue,double alpha) { Word result=ui_color_rgba(read_word(object),selector,red,green,blue,alpha);free((void *)object);return result; }
static Word ui_color_init_white(Word object,const char *selector,double white,double alpha) { return ui_color_init_rgba(object,selector,white,white,white,alpha); }
static unsigned char ui_color_get_rgba(struct UIKitColor *color,const char *selector,double *red,double *green,double *blue,double *alpha) {
    color=(void *)ui_color_resolved((Word)color,0);
    if(color->pattern)return 0;
    if (red) *red=color->red; if (green) *green=color->green;
    if (blue) *blue=color->blue; if (alpha) *alpha=color->alpha;
    return 1;  
}
static Word ui_color_alpha(struct UIKitColor *color,const char *selector,double alpha) {
    color=(void *)ui_color_resolved((Word)color,0);
    struct UIKitColor *copy=(void *)ui_color_rgba(color->isa,selector,color->red,color->green,color->blue,alpha);copy->pattern=color->pattern;return (Word)copy;
}
static Word ui_color_black(Word cls,const char *selector) { return ui_color_white(cls,selector,0,1); }
static Word ui_color_named(Word cls,const char *selector) {
    const struct { const char *name; double r,g,b,a; } colors[]={
        {"whiteColor",1,1,1,1},{"lightGrayColor",2.0/3,2.0/3,2.0/3,1},{"grayColor",0.5,0.5,0.5,1},
        {"darkGrayColor",1.0/3,1.0/3,1.0/3,1},{"redColor",1,0,0,1},{"greenColor",0,1,0,1},
        {"blueColor",0,0,1,1},{"yellowColor",1,1,0,1},{"cyanColor",0,1,1,1},{"magentaColor",1,0,1,1},
        {"orangeColor",1,0.5,0,1},{"purpleColor",0.5,0,0.5,1},{"brownColor",0.6,0.4,0.2,1}};
    for (unsigned i=0;i<COUNT(colors);++i) if (!strcmp(selector,colors[i].name)) return ui_color_rgba(cls,selector,colors[i].r,colors[i].g,colors[i].b,colors[i].a);
    return 0;
}
static Word ui_color_clear(Word cls,const char *selector) { return ui_color_white(cls,selector,0,0); }
static Word ui_color_from_cg(Word cls,const char *selector,Word object) {
    object=ui_color_resolved(object,0);
    if (!object || read_word(object)!=external_class("_OBJC_CLASS_$_UIColor")) return 0;
    struct UIKitColor *color=(void *)object,*copy=(void *)ui_color_alpha(color,selector,color->alpha);copy->isa=cls;return (Word)copy;
}
static Word ui_color_init_cg(Word object,const char *selector,Word color) { Word result=ui_color_from_cg(read_word(object),selector,color);free((void *)object);return result; }
struct UIKitFontDescriptor { Word isa,attributes; };
struct UIKitFont { Word isa,descriptor; double size; double metrics[6]; int metrics_ready;Word text_style;double unscaled_size,maximum_size; };
static double traits_font_scale(Word);
static Word traits_category(Word,const char *);
static pthread_mutex_t ui_font_metrics_mutex=PTHREAD_MUTEX_INITIALIZER;
struct UIKitShadow { Word isa,color; struct GuestSize offset; double blur; };
static void ui_shadow_color(struct UIKitShadow *shadow,const char *selector,Word color) { shadow->color=color; }
static Word ui_shadow_get_color(struct UIKitShadow *shadow) { return shadow->color; }
static void ui_shadow_offset(struct UIKitShadow *shadow,const char *selector,struct GuestSize offset) { shadow->offset=offset; }
static struct GuestSize ui_shadow_get_offset(struct UIKitShadow *shadow) { return shadow->offset; }
static void ui_shadow_blur(struct UIKitShadow *shadow,const char *selector,double blur) { shadow->blur=blur; }
static double ui_shadow_get_blur(struct UIKitShadow *shadow) { return shadow->blur; }
static Word ui_font_descriptor(Word cls,const char *selector,struct GuestMap *attributes) {
    if (!attributes) return 0;
    struct UIKitFontDescriptor *descriptor=calloc(1,sizeof(*descriptor));
    if (!descriptor) stop("Allocation failed",selector);
    *descriptor=(struct UIKitFontDescriptor){cls,map_copy(attributes,"copy")}; return (Word)descriptor;
}
static Word ui_font_attribute(struct UIKitFontDescriptor *descriptor,const char *selector,Word key) { return map_get((void *)descriptor->attributes,selector,key); }
static Word ui_font_attributes(struct UIKitFontDescriptor *descriptor) { return descriptor->attributes; }
static Word ui_font_symbolic_traits(struct UIKitFontDescriptor *descriptor) {
    Word traits=ui_font_attribute(descriptor,"symbolicTraits",copy_string("NSFontTraitsAttribute"));
    Word symbolic=traits ? map_get((void *)traits,"symbolicTraits",copy_string("NSCTFontSymbolicTrait")) : 0;
    return symbolic ? numeric_integer((void *)symbolic) : 0;
}
static Word ui_font_with_attributes(struct UIKitFontDescriptor *descriptor,const char *selector,struct GuestMap *added) {
    if (!added) return 0;
    struct GuestMap *attributes=(void *)map_copy((void *)descriptor->attributes,"copy");
    dictionary_merge(attributes,selector,added);
    Word result=ui_font_descriptor(descriptor->isa,selector,attributes);
    map_destroy(attributes); return result;
}
static Word ui_font_with_traits(struct UIKitFontDescriptor *descriptor,const char *selector,Word symbolic) {
    struct GuestMap *attributes=(void *)map_copy((void *)descriptor->attributes,"copy");
    Word key=copy_string("NSFontTraitsAttribute"),old=map_get(attributes,selector,key);
    struct GuestMap *traits=old ? (void *)map_copy((void *)old,"copy") : (void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set(traits,selector,number_integer(symbolic),copy_string("NSCTFontSymbolicTrait"));
    map_set(attributes,selector,(Word)traits,key);
    Word result=ui_font_descriptor(descriptor->isa,selector,attributes);
    map_destroy(attributes); return result;
}
static Word ui_font_with_size(struct UIKitFontDescriptor *descriptor,const char *selector,double size) {
    struct GuestMap *attributes=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set(attributes,selector,real_number_factory(0,selector,size),copy_string("NSFontSizeAttribute"));
    Word result=ui_font_with_attributes(descriptor,selector,attributes);
    map_destroy(attributes); return result;
}
static double ui_font_descriptor_size(struct UIKitFontDescriptor *descriptor) {
    Word number=ui_font_attribute(descriptor,"pointSize",copy_string("NSFontSizeAttribute"));
    return number ? numeric_double((void *)number) : 0;
}
static Word ui_font_create(Word cls,const char *selector,struct UIKitFontDescriptor *descriptor,double size) {
    if (!descriptor) return 0;
    if (!size) size=ui_font_descriptor_size(descriptor);
    if (!(size>0) || !isfinite(size)) return 0;
    struct UIKitFont *font=calloc(1,sizeof(*font));
    if (!font) stop("Allocation failed",selector);
    *font=(struct UIKitFont){.isa=cls,.descriptor=(Word)descriptor,.size=size}; return (Word)font;
}
static Word ui_font_get_descriptor(struct UIKitFont *font) { return font->descriptor; }
static double ui_font_size(struct UIKitFont *font) { return font->size; }
static Word ui_font_name(struct UIKitFont *font,const char *selector) {
    struct UIKitFontDescriptor *descriptor=(void *)font->descriptor;
    Word name=ui_font_attribute(descriptor,selector,copy_string(!strcmp(selector,"familyName") ? "NSFontFamilyAttribute" : "NSFontNameAttribute"));
    if (!name) name=ui_font_attribute(descriptor,selector,copy_string("NSFontFamilyAttribute"));
    return name ? name : copy_string("sans-serif");
}
static Word ui_font_resize(struct UIKitFont *font,const char *selector,double size) {
    return ui_font_create(font->isa,selector,(void *)font->descriptor,size);
}
static double ui_font_metric(struct UIKitFont *font,const char *selector) {
    const char *names[]={"lineHeight","ascender","descender","leading","capHeight","xHeight"};
    unsigned index=0; while (index<COUNT(names) && strcmp(selector,names[index])) ++index;
    if (index==COUNT(names)) stop("Invalid UIFont metric",selector);
    if (!__atomic_load_n(&font->metrics_ready,__ATOMIC_ACQUIRE)) {
        pthread_mutex_lock(&ui_font_metrics_mutex);
        if (!font->metrics_ready) {
            struct UIKitFontDescriptor *descriptor=(void *)font->descriptor;
            Word name=ui_font_name(font,"fontName");
            JNIEnv *env=attached_environment(selector); jclass cls=host_class_local(env);
            jmethodID method=(*env)->GetMethodID(env,cls,"guestFontMetrics","(Ljava/lang/String;IF)[F");
            jstring family=http_java_string(env,name);
            jfloatArray values=host_call_object(env,method,family,(jint)ui_font_symbolic_traits(descriptor),(jfloat)font->size);
            jfloat metrics[6]={0};
            int valid=!(*env)->ExceptionCheck(env) && values && (*env)->GetArrayLength(env,values)==6;
            if (valid) (*env)->GetFloatArrayRegion(env,values,0,6,metrics);
            if (values) (*env)->DeleteLocalRef(env,values);
            (*env)->DeleteLocalRef(env,family); (*env)->DeleteLocalRef(env,cls);
            if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); valid=0; }
            for (unsigned i=0;i<6;++i) { if (!isfinite(metrics[i])) valid=0; font->metrics[i]=metrics[i]; }
            if (!valid || metrics[0]<=0) { pthread_mutex_unlock(&ui_font_metrics_mutex); stop("Android UIFont measurement failed",selector); }
            __atomic_store_n(&font->metrics_ready,1,__ATOMIC_RELEASE);
        }
        pthread_mutex_unlock(&ui_font_metrics_mutex);
    }
    return font->metrics[index];
}
static Word ui_font_named(Word cls,const char *selector,Word name,double size) {
    struct GuestMap *attributes=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set(attributes,selector,name,copy_string("NSFontNameAttribute"));
    Word descriptor=ui_font_descriptor(external_class("_OBJC_CLASS_$_UIFontDescriptor"),selector,attributes);
    return ui_font_create(cls,selector,(void *)descriptor,size>0 ? size : 17);
}
static Word ui_font_system(Word cls,const char *selector,double size) { return ui_font_named(cls,selector,copy_string(!strcmp(selector,"boldSystemFontOfSize:") ? ".SFUI-Bold" : !strcmp(selector,"italicSystemFontOfSize:") ? ".SFUI-Italic" : ".SFUI-Regular"),size); }
static Word ui_font_system_weight(Word cls,const char *selector,double size,double weight) {
    if(!isfinite(weight))stop("Invalid font weight",selector);
    static const struct { double weight; const char *name; } styles[]={
        {-0.8,".SFUI-Ultralight"},{-0.6,".SFUI-Thin"},{-0.4,".SFUI-Light"},{0,".SFUI-Regular"},
        {0.23,".SFUI-Medium"},{0.3,".SFUI-Semibold"},{0.4,".SFUI-Bold"},{0.56,".SFUI-Heavy"},{0.62,".SFUI-Black"}};
    unsigned nearest=0;for(unsigned i=1;i<COUNT(styles);++i)if(fabs(styles[i].weight-weight)<fabs(styles[nearest].weight-weight))nearest=i;
    struct GuestMap *attributes=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    struct GuestMap *traits=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set(traits,selector,real_number_factory(0,selector,weight),copy_string("NSCTFontWeightTrait"));
    map_set(traits,selector,number_integer(nearest>=5 ? 2 : 0),copy_string("NSCTFontSymbolicTrait"));
    map_set(attributes,selector,(Word)traits,copy_string("NSFontTraitsAttribute"));
    map_set(attributes,selector,copy_string(styles[nearest].name),copy_string("NSFontNameAttribute"));
    map_set(attributes,selector,copy_string(".AppleSystemUIFont"),copy_string("NSFontFamilyAttribute"));
    Word descriptor=ui_font_descriptor(external_class("_OBJC_CLASS_$_UIFontDescriptor"),selector,attributes);
    map_destroy(attributes);return ui_font_create(cls,selector,(void *)descriptor,size>0 ? size : 17);
}
static double ui_font_standard_size(Word cls,const char *selector) { return !strcmp(selector,"buttonFontSize") ? 18 : !strcmp(selector,"smallSystemFontSize") ? 12 : 17; }
static Word ui_font_preferred_descriptor(Word cls,const char *selector,Word style) {
    const struct { const char *style; double size; int bold; } styles[]={
        {"UICTFontTextStyleBody",17,0},{"UICTFontTextStyleHeadline",17,1},{"UICTFontTextStyleSubhead",15,0},
        {"UICTFontTextStyleFootnote",13,0},{"UICTFontTextStyleCaption1",12,0},{"UICTFontTextStyleCaption2",11,0},
        {"UICTFontTextStyleTitle1",28,0},{"UICTFontTextStyleTitle2",22,0},{"UICTFontTextStyleTitle3",20,0},
        {"UICTFontTextStyleCallout",16,0},{"UICTFontTextStyleLargeTitle",34,0}};
    if (!style) return 0; const char *name=string_bytes(style,selector); unsigned index=0;
    while (index<COUNT(styles) && strcmp(name,styles[index].style)) ++index;
    if (index==COUNT(styles)) return 0;
    double scale=traits_font_scale(current_color_traits);
    struct GuestMap *attributes=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    map_set(attributes,selector,copy_string(styles[index].bold ? ".SFUI-Bold" : ".SFUI-Regular"),copy_string("NSFontNameAttribute"));
    map_set(attributes,selector,real_number_factory(0,selector,styles[index].size*scale),copy_string("NSFontSizeAttribute"));
    map_set(attributes,selector,style,copy_string("NSCTFontTextStyleAttribute"));
    map_set(attributes,selector,real_number_factory(0,selector,styles[index].size),copy_string("I2AUnscaledFontSize"));
    Word result=ui_font_descriptor(cls,selector,attributes); map_destroy(attributes); return result;
}
static Word ui_font_preferred(Word cls,const char *selector,Word style) {
    Word descriptor=ui_font_preferred_descriptor(external_class("_OBJC_CLASS_$_UIFontDescriptor"),selector,style);
    struct UIKitFont *font=descriptor ? (void *)ui_font_create(cls,selector,(void *)descriptor,0) : NULL;
    if(font){font->text_style=text_copy(style,"copy");Word size=ui_font_attribute((void *)descriptor,selector,copy_string("I2AUnscaledFontSize"));font->unscaled_size=numeric_double((void *)size);}return (Word)font;
}
static Word ui_preferred_content_category(Word object,const char *selector) { return traits_category(traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),selector),selector); }
static Word ui_font_preferred_traits(Word cls,const char *selector,Word style,Word traits) {
    Word previous=current_color_traits;current_color_traits=traits;GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);Word font=0;
    if(!failed)font=ui_font_preferred(cls,selector,style);active_guest_call_boundary=call.previous;current_color_traits=previous;if(failed)propagate_guest_failure();return font;
}
static Word ui_font_rescaled(Word object,Word traits) {
    if(!object || read_word(object)!=external_class("_OBJC_CLASS_$_UIFont"))return object;struct UIKitFont *source=(void *)object;
    if(!source->text_style || source->unscaled_size<=0)return object;double size=source->unscaled_size*traits_font_scale(traits);if(source->maximum_size>0)size=fmin(size,source->maximum_size);if(fabs(size-source->size)<1e-6)return object;
    struct UIKitFont *font=(void *)ui_font_create(source->isa,"Dynamic Type",(void *)source->descriptor,size);font->text_style=source->text_style;font->unscaled_size=source->unscaled_size;font->maximum_size=source->maximum_size;return (Word)font;
}
static Word text_dynamic_type(Word object) { return text_field_state(object)->dynamic_type; }
static void text_set_dynamic_type(Word object,const char *selector,Word enabled) { text_field_state(object)->dynamic_type=enabled!=0;ui_dynamic_text_changed(object);text_field_sync(object); }
static Word ui_font_metrics_factory(Word cls,const char *selector,Word style) {
    if(!strcmp(selector,"defaultMetrics"))style=copy_string("UICTFontTextStyleBody");
    if(!ui_font_preferred_descriptor(external_class("_OBJC_CLASS_$_UIFontDescriptor"),selector,style))stop("Unknown font text style",selector);
    Word object=host_allocate(cls);((struct HostObject *)object)->content[0]=text_copy(style,"copy");return object;
}
static double ui_font_metrics_value(Word object,const char *selector,double value,Word traits) { if(!isfinite(value))stop("Invalid scaled font metric",selector);return value*traits_font_scale(traits); }
static double ui_font_metrics_plain_value(Word object,const char *selector,double value) { return ui_font_metrics_value(object,selector,value,0); }
static Word ui_font_metrics_font(Word object,const char *selector,Word value,double maximum,Word traits) {
    if(!value || read_word(value)!=external_class("_OBJC_CLASS_$_UIFont") || !isfinite(maximum) || maximum<=0)stop("Invalid font scaling request",selector);
    struct UIKitFont *source=(void *)value,*font=(void *)ui_font_create(source->isa,selector,(void *)source->descriptor,fmin(maximum,source->size*traits_font_scale(traits)));
    font->text_style=((struct HostObject *)object)->content[0];font->unscaled_size=source->size;font->maximum_size=maximum;return (Word)font;
}
static Word ui_font_metrics_traits(Word object,const char *selector,Word value,Word traits) { return ui_font_metrics_font(object,selector,value,DBL_MAX,traits); }
static Word ui_font_metrics_plain(Word object,const char *selector,Word value) { return ui_font_metrics_traits(object,selector,value,0); }
static Word ui_font_metrics_maximum(Word object,const char *selector,Word value,double maximum) { return ui_font_metrics_font(object,selector,value,maximum,0); }
static Word ui_interface_color(unsigned index) { JNIEnv *env=attached_environment("Interface palette");static jmethodID method;if(!method){jclass cls=host_class_local(env);method=(*env)->GetMethodID(env,cls,"guestInterfaceColors","()[I");(*env)->DeleteLocalRef(env,cls);}jintArray colors=host_call_object(env,method);jint palette[]={0xfff8f5fc,0xff211e28,0xff57515e,0xff6750a4,0xffe8e2ec};if(colors && (*env)->GetArrayLength(env,colors)==5)(*env)->GetIntArrayRegion(env,colors,0,5,palette);if(colors)(*env)->DeleteLocalRef(env,colors);if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);unsigned value=palette[index<5 ? index : 0];return ui_color_rgba(external_class("_OBJC_CLASS_$_UIColor"),"Interface palette",((value>>16)&255)/255.0,((value>>8)&255)/255.0,(value&255)/255.0,1); }
struct SearchBarState {
    Word object,field,controller,delegate,prompt,prompt_view,tint,bar_tint,cancel,scope_titles,scope_buttons,surface;
    unsigned shows_cancel,shows_scope,selected_scope,bar_style,style,translucent,closed,layout_running,cached,epoch;
    Method callbacks[10];
};
struct SearchControllerState {
    Word object,bar,results,delegate,updater,cached_updater,original_bar_parent,hidden_navigation,borrowed_view,borrowed_parent;struct GuestRect original_bar_frame,borrowed_frame;unsigned navigation_hidden,updater_epoch;Method updater_method;
    unsigned active,dims,hides_navigation,transition,layout_running,cached,epoch,focus_requested;
    Method callbacks[5];
};
static struct SearchBarState *search_bar_state(Word object) {
    struct ViewState *view=view_state(object);if(view->search)return view->search;struct SearchBarState *bar=calloc(1,sizeof(*bar));if(!bar)stop("Allocation failed","UISearchBar");bar->object=object;bar->translucent=1;view->search=bar;return bar;
}
static struct SearchControllerState *search_controller_state(Word object) {
    struct ViewState *view=view_state(object);if(view->search)return view->search;struct SearchControllerState *state=calloc(1,sizeof(*state));if(!state)stop("Allocation failed","UISearchController");state->object=object;state->dims=state->hides_navigation=1;view->search=state;return state;
}
static Word control_factory(Word,const char *,Word);
static void control_set_content(Word,const char *,Word,Word);
static void control_add_target(Word,const char *,Word,const char *,Word);
static void ui_control_sync(Word);
static Word text_become(Word);
static Word input_replace(Word,Word);
static void search_controller_active(Word,const char *,Word);
static void search_bar_cache(struct SearchBarState *bar) {
    if(bar->cached && bar->epoch==method_cache_epoch)return;const char *names[]={"searchBarShouldBeginEditing:","searchBarTextDidBeginEditing:","searchBarShouldEndEditing:","searchBarTextDidEndEditing:","searchBar:textDidChange:","searchBar:shouldChangeTextInRange:replacementText:","searchBarSearchButtonClicked:","searchBarCancelButtonClicked:","searchBar:selectedScopeButtonIndexDidChange:",NULL};Word delegate=load_weak_retained(&bar->delegate);for(unsigned i=0;i<COUNT(names);++i)bar->callbacks[i]=delegate && names[i] ? find_implementation(delegate,names[i]) : NULL;metal_object_release(delegate);bar->cached=1;bar->epoch=method_cache_epoch;
}
static void search_bar_notify(struct SearchBarState *bar,unsigned index,Word argument) {
    search_bar_cache(bar);Word delegate=load_weak_retained(&bar->delegate);Method method=delegate ? bar->callbacks[index] : NULL;const char *names[]={"searchBarShouldBeginEditing:","searchBarTextDidBeginEditing:","searchBarShouldEndEditing:","searchBarTextDidEndEditing:","searchBar:textDidChange:","searchBar:shouldChangeTextInRange:replacementText:","searchBarSearchButtonClicked:","searchBarCancelButtonClicked:","searchBar:selectedScopeButtonIndexDidChange:"};if(method)method(delegate,names[index],bar->object,argument,0,0);metal_object_release(delegate);
}
static void search_results_update(struct SearchControllerState *state) {
    Word updater=load_weak_retained(&state->updater);if(updater){if(state->cached_updater!=updater || state->updater_epoch!=method_cache_epoch){state->cached_updater=updater;state->updater_epoch=method_cache_epoch;state->updater_method=find_implementation(updater,"updateSearchResultsForSearchController:");}if(state->updater_method)state->updater_method(updater,"updateSearchResultsForSearchController:",state->object,0,0,0);}metal_object_release(updater);
}
static void search_controller_notify(struct SearchControllerState *state,unsigned event) {
    if(!state->cached || state->epoch!=method_cache_epoch){const char *names[]={"willPresentSearchController:","didPresentSearchController:","willDismissSearchController:","didDismissSearchController:","presentSearchController:"};Word delegate=load_weak_retained(&state->delegate);for(unsigned i=0;i<COUNT(names);++i)state->callbacks[i]=delegate ? find_implementation(delegate,names[i]) : NULL;metal_object_release(delegate);state->cached=1;state->epoch=method_cache_epoch;}
    Word delegate=load_weak_retained(&state->delegate);Method method=delegate ? state->callbacks[event] : NULL;const char *names[]={"willPresentSearchController:","didPresentSearchController:","willDismissSearchController:","didDismissSearchController:","presentSearchController:"};if(method)method(delegate,names[event],state->object,0,0,0);metal_object_release(delegate);
}
static Word search_bar_field(struct SearchBarState *bar) {
    if(bar->field)return bar->field;Word field=host_allocate(external_class("_OBJC_CLASS_$_UITextField"));struct TextFieldState *input=text_field_state(field);input->visual=input->editable=input->selectable=1;input->properties[6]=6;input->properties[9]=0;input->properties[10]=1;input->properties[14]=1;input->search_owner=bar->object;view_state(field)->input=input;
    JNIEnv *env=attached_environment("Search palette");jclass cls=host_class_local(env);jmethodID colors=(*env)->GetMethodID(env,cls,"guestInterfaceColors","()[I");jintArray palette=host_call_object(env,colors);jint values[]={0xfff8f5fc,0xff211e28,0xff57515e,0xff6750a4,0xffe8e2ec};if(palette && (*env)->GetArrayLength(env,palette)==5)(*env)->GetIntArrayRegion(env,palette,0,5,values);if(palette)(*env)->DeleteLocalRef(env,palette);(*env)->DeleteLocalRef(env,cls);if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);
    Word color_class=external_class("_OBJC_CLASS_$_UIColor");input->properties[2]=ui_color_rgba(color_class,"Search text",((values[1]>>16)&255)/255.0,((values[1]>>8)&255)/255.0,(values[1]&255)/255.0,1);input->properties[3]=ui_font_system(external_class("_OBJC_CLASS_$_UIFont"),"systemFontOfSize:",17);
    view_state(field)->background=ui_color_rgba(color_class,"Search field",((values[4]>>16)&255)/255.0,((values[4]>>8)&255)/255.0,(values[4]&255)/255.0,1);bar->tint=ui_color_rgba(color_class,"Search tint",((values[3]>>16)&255)/255.0,((values[3]>>8)&255)/255.0,(values[3]&255)/255.0,1);
    bar->surface=ui_color_rgba(color_class,"Search surface",((values[0]>>16)&255)/255.0,((values[0]>>8)&255)/255.0,(values[0]&255)/255.0,1);bar->field=field;view_add(bar->object,"Search input",field);return field;
}
static Word search_bar_initialize(Word object,const char *selector,struct GuestRect frame) { view_init_frame(object,selector,frame);search_bar_field(search_bar_state(object));ui_search_sync(object);return object; }
static Word search_bar_initialize_plain(Word object,const char *selector) { return search_bar_initialize(object,selector,(struct GuestRect){0,0,0,56}); }
static int ui_search_input_should(Word object,unsigned index) {
    struct SearchBarState *bar=search_bar_state(object);search_bar_cache(bar);unsigned event=index==0 ? 0 : index==2 ? 2 : 6;Word delegate=load_weak_retained(&bar->delegate);Method method=delegate ? bar->callbacks[event] : NULL;int allowed=1;
    if(index==7){metal_object_release(delegate);search_bar_notify(bar,6,0);return 1;}if(method)allowed=method(delegate,event==0 ? "searchBarShouldBeginEditing:" : "searchBarShouldEndEditing:",object,0,0,0)&255;metal_object_release(delegate);return allowed;
}
static int ui_search_input_replace(Word object,struct GuestRange range,Word replacement) {
    struct SearchBarState *bar=search_bar_state(object);search_bar_cache(bar);Word delegate=load_weak_retained(&bar->delegate);Method method=delegate ? bar->callbacks[5] : NULL;int allowed=!method || (((Word (*)(Word,const char *,Word,struct GuestRange,Word))method)(delegate,"searchBar:shouldChangeTextInRange:replacementText:",object,range,replacement)&255);metal_object_release(delegate);return allowed;
}
static void ui_search_input_notify(Word object,unsigned event) {
    if(event!=1 && event!=3)return;struct SearchBarState *bar=search_bar_state(object);search_bar_notify(bar,event,0);if(event==1 && bar->controller && !search_controller_state(bar->controller)->active){search_controller_state(bar->controller)->focus_requested=1;search_controller_active(bar->controller,"setActive:",1);}
}
static void ui_search_input_changed(Word object) { struct SearchBarState *bar=search_bar_state(object);search_bar_notify(bar,4,text_field_state(bar->field)->properties[0]);if(bar->controller)search_results_update(search_controller_state(bar->controller)); }
static void ui_search_field_sync(Word object) { ui_search_sync(object); }
static void search_bar_cancel(Word object,const char *selector,Word sender) { struct SearchBarState *bar=search_bar_state(object);search_bar_notify(bar,7,0);if(bar->controller)search_controller_active(bar->controller,"setActive:",0);else text_resign(bar->field); }
static void search_scope_action(Word object,const char *selector,Word sender) { struct SearchBarState *bar=search_bar_state(object);struct Sequence *buttons=(void *)bar->scope_buttons;for(size_t i=0;buttons && i<buttons->count;++i)if(buttons->items[i]==sender){bar->selected_scope=(unsigned)i;ui_search_sync(object);search_bar_notify(bar,8,i);if(bar->controller)search_results_update(search_controller_state(bar->controller));return;} }
static Word search_bar_get(Word object,const char *selector) {
    struct SearchBarState *bar=search_bar_state(object);if(!strcmp(selector,"searchTextField"))return search_bar_field(bar);if(!strcmp(selector,"text"))return text_field_state(search_bar_field(bar))->properties[0];if(!strcmp(selector,"placeholder"))return text_field_state(search_bar_field(bar))->properties[1];if(!strcmp(selector,"delegate"))return load_weak(&bar->delegate);if(!strcmp(selector,"prompt"))return bar->prompt;if(!strcmp(selector,"tintColor"))return bar->tint;if(!strcmp(selector,"barTintColor"))return bar->bar_tint;if(!strcmp(selector,"showsCancelButton"))return bar->shows_cancel;if(!strcmp(selector,"showsScopeBar"))return bar->shows_scope;if(!strcmp(selector,"scopeButtonTitles"))return bar->scope_titles;if(!strcmp(selector,"selectedScopeButtonIndex"))return bar->selected_scope;if(!strcmp(selector,"barStyle"))return bar->bar_style;if(!strcmp(selector,"searchBarStyle"))return bar->style;return bar->translucent;
}
static void search_bar_set(Word object,const char *selector,Word value) {
    struct SearchBarState *bar=search_bar_state(object);if(!strcmp(selector,"setDelegate:")){store_weak(&bar->delegate,value);bar->cached=0;return;}if(!strcmp(selector,"setText:") || !strcmp(selector,"setPlaceholder:")){text_field_set(search_bar_field(bar),selector,value);return;}
    if(!strcmp(selector,"setPrompt:"))bar->prompt=value ? text_copy(value,"copy") : 0;else if(!strcmp(selector,"setTintColor:"))bar->tint=value;else if(!strcmp(selector,"setBarTintColor:")){bar->bar_tint=value;view_state(object)->background=value;}else if(!strncmp(selector,"setShowsCancelButton:",21))bar->shows_cancel=value!=0;
    else if(!strcmp(selector,"setShowsScopeBar:"))bar->shows_scope=value!=0;else if(!strcmp(selector,"setSelectedScopeButtonIndex:")){struct Sequence *titles=(void *)bar->scope_titles;if(!titles || value>=titles->count)stop("Invalid search scope index",selector);bar->selected_scope=value;}
    else if(!strcmp(selector,"setScopeButtonTitles:")){if(value && !class_inherits(read_word(value),external_class("_OBJC_CLASS_$_NSArray")))stop("Invalid search scopes",selector);struct Sequence *titles=(void *)value;if(titles)for(size_t i=0;i<titles->count;++i)if(!class_inherits(read_word(titles->items[i]),external_class("_OBJC_CLASS_$_NSString")))stop("Invalid search scope title",selector);Word copy=value ? sequence_copy(titles,"copy") : 0;if(bar->scope_titles){struct Sequence *old=(void *)bar->scope_titles;sequence_destroy(old);}bar->scope_titles=copy;bar->selected_scope=0;if(bar->scope_buttons){struct Sequence *buttons=(void *)bar->scope_buttons;for(size_t i=0;i<buttons->count;++i)view_remove(buttons->items[i]);sequence_destroy(buttons);bar->scope_buttons=0;}}
    else if(!strcmp(selector,"setBarStyle:")){if(value>1)stop("Unsupported search bar style",selector);bar->bar_style=value;Word cls=external_class("_OBJC_CLASS_$_UIColor");struct TextFieldState *field=text_field_state(search_bar_field(bar));field->properties[2]=ui_color_white(cls,"Search text",value ? 1 : 0,1);view_state(bar->field)->background=ui_color_white(cls,"Search field",value ? .2 : .9,1);bar->surface=ui_color_white(cls,"Search surface",value ? .1 : 1,1);++field->revision;}else if(!strcmp(selector,"setSearchBarStyle:")){if(value>2)stop("Invalid search bar style",selector);bar->style=value;}else bar->translucent=value!=0;ui_search_sync(object);
}
static Word search_bar_input_get(Word object,const char *selector) { return text_field_get(search_bar_field(search_bar_state(object)),selector); }
static void search_bar_input_set(Word object,const char *selector,Word value) { text_field_set(search_bar_field(search_bar_state(object)),selector,value); }
static Word search_bar_first(Word object,const char *selector) { Word field=search_bar_field(search_bar_state(object));return !strcmp(selector,"becomeFirstResponder") ? text_become(field) : !strcmp(selector,"resignFirstResponder") ? text_resign(field) : !strcmp(selector,"isFirstResponder") ? text_first_responder==field : 1; }
static struct GuestSize search_bar_size(Word object,const char *selector,struct GuestSize limit) { struct SearchBarState *bar=search_bar_state(object);return (struct GuestSize){limit.width,56+(bar->prompt ? 24 : 0)+(bar->shows_scope ? 44 : 0)}; }
static Word search_controller_init(Word object,const char *selector,Word results) {
    if(results && !class_inherits(read_word(results),external_class("_OBJC_CLASS_$_UIViewController")))stop("Invalid search results controller",selector);struct SearchControllerState *state=search_controller_state(object);state->results=metal_object_retain(results);
    if(!state->bar){state->bar=search_bar_initialize_plain(host_allocate(external_class("_OBJC_CLASS_$_UISearchBar")),"init");search_bar_state(state->bar)->controller=object;}view_state(object)->modal_style=6;return object;
}
static Word search_controller_plain(Word object,const char *selector) { return search_controller_init(object,selector,0); }
static Word ui_search_controller_load(Word object) {
    if(!class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UISearchController")))return 0;struct SearchControllerState *state=search_controller_state(object);if(!state->bar)search_controller_init(object,"initWithSearchResultsController:",0);Word root=view_state(object)->view;if(!root)return 0;view_add(root,"Search bar presentation",state->bar);
    if(state->results){controller_add_child(object,"Search results containment",state->results);Word results=controller_view(state->results);view_add(root,"Search results presentation",results);Method did=find_implementation(state->results,"didMoveToParentViewController:");if(did)did(state->results,"didMoveToParentViewController:",object,0,0,0);}ui_search_geometry(object);return root;
}
static void ui_search_geometry(Word object) {
    if(!class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UISearchController")))return;struct SearchControllerState *state=search_controller_state(object);Word root=controller_loaded_view(object);if(!root || !state->bar || state->layout_running)return;state->layout_running=1;struct GuestRect bounds=view_state(root)->bounds;struct GuestSize bar_size=search_bar_size(state->bar,"sizeThatFits:",(struct GuestSize){bounds.width,bounds.height});
    if(view_state(state->bar)->parent==root)view_set_frame(state->bar,"Search bar layout",(struct GuestRect){0,0,bounds.width,bar_size.height});Word results=state->results ? controller_loaded_view(state->results) : state->borrowed_view;if(results)view_set_frame(results,"Search results layout",(struct GuestRect){0,bar_size.height,bounds.width,fmax(0,bounds.height-bar_size.height)});state->layout_running=0;
}
static void ui_search_modal_event(Word object,unsigned event) {
    if(!class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UISearchController")))return;struct SearchControllerState *state=search_controller_state(object);if(event==2 && state->bar)text_resign(search_bar_state(state->bar)->field);if(event==1){state->active=1;state->transition=0;}if(event>=3)state->active=state->transition=0;
    if(event==1){state->active=1;state->transition=0;search_results_update(state);if(state->focus_requested && state->bar){state->focus_requested=0;text_become(search_bar_state(state->bar)->field);}}if(event>=3){state->active=state->transition=state->focus_requested=0;if(state->borrowed_view){Word view=state->borrowed_view;view_remove(view);view_set_frame(view,"Search content restoration",state->borrowed_frame);if(state->borrowed_parent)view_add(state->borrowed_parent,"Search content restoration",view);state->borrowed_view=state->borrowed_parent=0;}if(state->hidden_navigation){view_hidden(state->hidden_navigation,"Search navigation restoration",state->navigation_hidden);state->hidden_navigation=0;}if(state->bar){struct SearchBarState *bar=search_bar_state(state->bar);bar->shows_cancel=0;ui_search_sync(state->bar);if(state->original_bar_parent){view_remove(state->bar);view_set_frame(state->bar,"Search bar restoration",state->original_bar_frame);view_add(state->original_bar_parent,"Search bar restoration",state->bar);state->original_bar_parent=0;}}}
    if(event<4){if(state->results){const char *names[]={"viewWillAppear:","viewDidAppear:","viewWillDisappear:","viewDidDisappear:"};Method method=find_implementation(state->results,names[event]);if(method)method(state->results,names[event],1,0,0,0);}search_controller_notify(state,event);}
}
static Word search_controller_get(Word object,const char *selector) { struct SearchControllerState *state=search_controller_state(object);if(!state->bar)search_controller_init(object,"init",0);if(!strcmp(selector,"searchBar"))return state->bar;if(!strcmp(selector,"searchResultsController"))return state->results;if(!strcmp(selector,"searchResultsUpdater"))return load_weak(&state->updater);if(!strcmp(selector,"delegate"))return load_weak(&state->delegate);if(!strcmp(selector,"isActive"))return state->active;if(!strcmp(selector,"hidesNavigationBarDuringPresentation"))return state->hides_navigation;return state->dims; }
static void search_controller_active(Word object,const char *selector,Word active) {
    struct SearchControllerState *state=search_controller_state(object);if(!state->bar)search_controller_init(object,"init",0);if(state->active==(active!=0) || state->transition)return;
    if(!active){state->active=0;state->transition=1;text_resign(search_bar_state(state->bar)->field);if(view_state(object)->presentation_host)ui_controller_dismiss(object,"dismissViewControllerAnimated:completion:",1,0);else{ui_search_modal_event(object,2);ui_search_modal_event(object,3);}return;}
    Word presenter=0;for(Word current=state->bar;current;current=view_state(current)->parent){Word controller=view_state(current)->controller;if(controller && controller!=object){presenter=controller;break;}}if(!presenter)presenter=root_controller;if(!presenter)stop("Search activation requires a presenting controller",selector);
    state->original_bar_parent=view_state(state->bar)->parent;state->original_bar_frame=view_state(state->bar)->frame;state->active=state->transition=1;search_bar_state(state->bar)->shows_cancel=1;
    if(state->hides_navigation){Word navigation=controller_navigation(presenter);if(navigation){state->hidden_navigation=controller_navigation_bar(navigation);state->navigation_hidden=view_state(state->hidden_navigation)->hidden;view_hidden(state->hidden_navigation,"Search navigation hidden",1);}}
    Word root=controller_view(object);if(view_state(state->bar)->parent!=root)view_add(root,"Search bar activation",state->bar);if(!state->results){Word contents=controller_loaded_view(presenter);if(contents && contents!=root){state->borrowed_view=contents;state->borrowed_parent=view_state(contents)->parent;state->borrowed_frame=view_state(contents)->frame;view_add(root,"Search existing results",contents);view_reorder(root,"bringSubviewToFront:",state->bar);}}ui_search_geometry(object);Word delegate=load_weak_retained(&state->delegate);Method custom=delegate ? find_implementation(delegate,"presentSearchController:") : NULL;if(custom)custom(delegate,"presentSearchController:",object,0,0,0);else ui_controller_present(presenter,"presentViewController:animated:completion:",object,1,0);metal_object_release(delegate);
}
static void search_controller_set(Word object,const char *selector,Word value) {
    struct SearchControllerState *state=search_controller_state(object);if(!strcmp(selector,"setActive:")){search_controller_active(object,selector,value);return;}if(!strcmp(selector,"setDelegate:")){store_weak(&state->delegate,value);state->cached=0;}else if(!strcmp(selector,"setSearchResultsUpdater:"))store_weak(&state->updater,value);else if(!strcmp(selector,"setHidesNavigationBarDuringPresentation:"))state->hides_navigation=value!=0;else {state->dims=value!=0;controller_presentation_resize(object);}
}
static double ui_search_dimming(Word object,double fallback) { return class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UISearchController")) ? search_controller_state(object)->dims ? .4 : 0 : fallback; }
struct AttributedRun { struct GuestRange range; Word attributes; unsigned reset; };
struct AttributedState { Word object,string; struct AttributedRun *runs; size_t count,capacity; struct AttributedState *next; };
static struct AttributedState *attributed_states;
static void attributed_clear(struct AttributedState *state) {
    for(size_t i=0;i<state->count;++i)metal_object_release(state->runs[i].attributes);state->count=0;
    metal_object_release(state->string);state->string=0;
}
static void attributed_snapshot_destroy(Word object) {
    key_observers_remove_object(object);
    struct AttributedState **slot=&attributed_states;while(*slot && (*slot)->object!=object)slot=&(*slot)->next;struct AttributedState *state=*slot;
    if(state){*slot=state->next;attributed_clear(state);free(state->runs);free(state);}free((void *)object);
}
static struct AttributedState *attributed_state(Word object) {
    for (struct AttributedState *state=attributed_states;state;state=state->next) if (state->object==object) return state;
    struct AttributedState *state=calloc(1,sizeof(*state)); if (!state) stop("Allocation failed","NSAttributedString");
    state->object=object; state->string=copy_string(""); state->next=attributed_states; attributed_states=state; return state;
}
static void attributed_run_add(struct AttributedState *state,Word attributes,struct GuestRange range,unsigned reset,const char *selector) {
    check_range(range,string_length(state->string,selector),selector);
    if (!range.length) return;
    if (state->count==state->capacity) {
        size_t capacity=state->capacity ? state->capacity*2 : 8;
        if (capacity<state->capacity || capacity>SIZE_MAX/sizeof(*state->runs)) stop("Attributed string too large",selector);
        void *runs=realloc(state->runs,capacity*sizeof(*state->runs)); if (!runs) stop("Allocation failed",selector);
        state->runs=runs; state->capacity=capacity;
    }
    Word copy=attributes ? ui_attributes_copy(attributes,selector) : empty_map(external_class("_OBJC_CLASS_$_NSDictionary"));
    state->runs[state->count++]=(struct AttributedRun){range,copy,reset};
}
static Word attributed_init(Word object,const char *selector,Word string,Word attributes) {
    if (!string) stop("Nil attributed string",selector);
    struct AttributedState *state=attributed_state(object);size_t old=string_length(state->string,selector);Word copy=text_copy(string,"copy"),held=metal_object_retain(attributes);attributed_clear(state);state->string=copy;
    size_t length=string_length(state->string,selector);attributed_run_add(state,held,(struct GuestRange){0,length},1,selector);metal_object_release(held);
    textkit_edited(object,3,(struct GuestRange){0,length},(int64_t)length-(int64_t)old);return object;
}
static Word attributed_init_string(Word object,const char *selector,Word string) { return attributed_init(object,selector,string,0); }
static Word attributed_string(Word object) { return attributed_state(object)->string; }
static Word attributed_length(Word object,const char *selector) { return string_length(attributed_state(object)->string,selector); }
static void attributed_add_attributes(Word object,const char *selector,Word attributes,struct GuestRange range) {
    attributed_run_add(attributed_state(object),attributes,range,!strcmp(selector,"setAttributes:range:"),selector);
    textkit_edited(object,1,range,0);
}
static void attributed_add_attribute(Word object,const char *selector,Word key,Word value,struct GuestRange range) {
    if (!key || !value) stop("Nil attributed string attribute",selector);
    struct GuestMap *attributes=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary")); map_set(attributes,selector,value,key);
    attributed_run_add(attributed_state(object),(Word)attributes,range,0,selector); map_destroy(attributes);
    textkit_edited(object,1,range,0);
}
static Word attributed_attributes(Word object,const char *selector,size_t index,struct GuestRange *effective) {
    struct AttributedState *state=attributed_state(object); size_t length=string_length(state->string,selector);
    if (index>=length) stop("Attributed string index out of bounds",selector);
    struct GuestMap *result=(void *)empty_map(external_class("_OBJC_CLASS_$_NSDictionary")); size_t begin=0,end=length;
    for (size_t i=0;i<state->count;++i) {
        struct AttributedRun *run=&state->runs[i]; size_t stop_at=run->range.location+run->range.length;
        if (run->range.location<=index && index<stop_at) {
            if (run->reset) dictionary_clear(result);
            dictionary_merge(result,selector,(void *)run->attributes);
        }
        size_t edges[2]={run->range.location,stop_at};
        for (unsigned j=0;j<2;++j) { if (edges[j]<=index && edges[j]>begin) begin=edges[j]; if (edges[j]>index && edges[j]<end) end=edges[j]; }
    }
    if (effective) *effective=(struct GuestRange){begin,end-begin}; return (Word)result;
}
static Word attributed_attribute(Word object,const char *selector,Word key,size_t index,struct GuestRange *effective) {
    struct GuestMap *attributes=(void *)attributed_attributes(object,selector,index,effective); Word result=map_get(attributes,selector,key);
    /* The original attributed run still owns the returned value. */
    map_destroy(attributes); return result;
}
static Word attributed_init_copy(Word object,const char *selector,Word source) {
    if(object==source)return object;
    struct AttributedState *old=attributed_state(source),*state=attributed_state(object);
    size_t previous=string_length(state->string,selector);Word copy=text_copy(old->string,"copy");attributed_clear(state);state->string=copy;
    for (size_t i=0;i<old->count;++i) attributed_run_add(state,old->runs[i].attributes,old->runs[i].range,old->runs[i].reset,selector);
    size_t length=string_length(state->string,selector);textkit_edited(object,3,(struct GuestRange){0,length},(int64_t)length-(int64_t)previous);
    return object;
}
static Word attributed_copy(Word object,const char *selector) {
    struct HostObject *copy=calloc(1,sizeof(*copy)); if (!copy) stop("Allocation failed",selector);
    copy->isa=external_class(!strncmp(selector,"mutableCopy",11) ? "_OBJC_CLASS_$_NSMutableAttributedString" : "_OBJC_CLASS_$_NSAttributedString");
    allocation_lifetime_init((Word)copy,attributed_snapshot_destroy,0);
    return attributed_init_copy((Word)copy,selector,object);
}
static void attributed_edit_release(void *pointer) { struct AttributedState *state=pointer;attributed_clear(state);free(state->runs);free(state); }
static void attributed_replace(Word object,const char *selector,struct GuestRange range,Word value) {
    struct AttributedState *state=attributed_state(object);size_t length=string_length(state->string,selector);check_range(range,length,selector);
    if(!value)stop("Nil attributed replacement",selector);int rich=strstr(selector,"AttributedString")!=NULL;
    struct AttributedState *insert=rich ? attributed_state(value) : NULL;Word string=rich ? insert->string : value;
    size_t added=string_length(string,selector);if(added>INT64_MAX || length>INT64_MAX || added>INT64_MAX-(length-range.length))stop("Attributed replacement too large",selector);
    struct AttributedState *result=calloc(1,sizeof(*result));if(!result)stop("Allocation failed",selector);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=attributed_edit_release,.unwind_state=result};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
    result->string=text_replacing_range(state->string,selector,range,string);
    size_t end=range.location+range.length;
    for(size_t i=0;i<state->count;++i){struct AttributedRun *run=state->runs+i;size_t start=run->range.location,finish=start+run->range.length;
        if(start<range.location){size_t stop_at=finish<range.location ? finish : range.location;if(stop_at>start)attributed_run_add(result,run->attributes,(struct GuestRange){start,stop_at-start},run->reset,selector);}
        if(finish>end){size_t from=start>end ? start : end;attributed_run_add(result,run->attributes,(struct GuestRange){from-range.length+added,finish-from},run->reset,selector);}
    }
    if(rich){for(size_t i=0;i<insert->count;++i){struct AttributedRun *run=insert->runs+i;attributed_run_add(result,run->attributes,(struct GuestRange){range.location+run->range.location,run->range.length},run->reset,selector);}}
    else if(added && length){size_t index=range.length ? range.location : range.location ? range.location-1 : 0;Word inherited=attributed_attributes(object,selector,index,NULL);attributed_run_add(result,inherited,(struct GuestRange){range.location,added},1,selector);metal_object_release(inherited);}
    /* Publish the full replacement before releasing old attribute values. */
    struct AttributedState previous=*state;state->string=result->string;state->runs=result->runs;state->count=result->count;state->capacity=result->capacity;
    result->string=previous.string;result->runs=previous.runs;result->count=previous.count;result->capacity=previous.capacity;
    }active_guest_call_boundary=call.previous;attributed_edit_release(result);if(failed)propagate_guest_failure();
    textkit_edited(object,rich ? 3 : 2,(struct GuestRange){range.location,added},(int64_t)added-(int64_t)range.length);
}
static void attributed_append(Word object,const char *selector,Word source) { attributed_replace(object,"replaceCharactersInRange:withAttributedString:",(struct GuestRange){attributed_length(object,selector),0},source); }
static void attributed_insert(Word object,const char *selector,Word source,Word index) { attributed_replace(object,"replaceCharactersInRange:withAttributedString:",(struct GuestRange){index,0},source); }
static void attributed_delete(Word object,const char *selector,struct GuestRange range) { attributed_replace(object,selector,range,copy_string("")); }
static void attributed_set(Word object,const char *selector,Word value) { attributed_replace(object,"replaceCharactersInRange:withAttributedString:",(struct GuestRange){0,attributed_length(object,selector)},value); }
static void attributed_remove_attribute(Word object,const char *selector,Word name,struct GuestRange range) {
    check_range(range,attributed_length(object,selector),selector);size_t end=range.location+range.length;
    for(size_t at=range.location;at<end;){struct GuestRange effective;Word attrs=attributed_attributes(object,selector,at,&effective);size_t next=effective.location+effective.length;if(next>end)next=end;
        dictionary_remove((void *)attrs,selector,name);attributed_run_add(attributed_state(object),attrs,(struct GuestRange){at,next-at},1,selector);metal_object_release(attrs);at=next;
    }textkit_edited(object,1,range,0);
}
static struct GuestSize ui_string_size(Word,const char *,Word);
static Method ui_text_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver) return NULL;
    Method kit=textkit_method(object,selector,receiver,class_receiver);if(kit)return kit;
    if(!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_UIApplication") && !strcmp(selector,"preferredContentSizeCategory"))return (Method)ui_preferred_content_category;
    Word cls=class_receiver ? object : read_word(object);
    if(!strcmp(receiver,"_OBJC_CLASS_$_UIFontMetrics")){
        if(class_receiver && (!strcmp(selector,"defaultMetrics") || !strcmp(selector,"metricsForTextStyle:")))return (Method)ui_font_metrics_factory;
        if(!class_receiver){if(!strcmp(selector,"scaledValueForValue:"))return (Method)ui_font_metrics_plain_value;if(!strcmp(selector,"scaledValueForValue:compatibleWithTraitCollection:"))return (Method)ui_font_metrics_value;
            if(!strcmp(selector,"scaledFontForFont:"))return (Method)ui_font_metrics_plain;if(!strcmp(selector,"scaledFontForFont:compatibleWithTraitCollection:"))return (Method)ui_font_metrics_traits;
            if(!strcmp(selector,"scaledFontForFont:maximumPointSize:"))return (Method)ui_font_metrics_maximum;if(!strcmp(selector,"scaledFontForFont:maximumPointSize:compatibleWithTraitCollection:"))return (Method)ui_font_metrics_font;}
    }
    if(!class_receiver && class_inherits(cls,external_class("_OBJC_CLASS_$_UISearchBar"))){
        if(!strcmp(selector,"init"))return (Method)search_bar_initialize_plain;if(!strcmp(selector,"initWithFrame:"))return (Method)search_bar_initialize;
        const char *getters[]={"text","placeholder","prompt","delegate","tintColor","barTintColor","showsCancelButton","showsScopeBar","scopeButtonTitles","selectedScopeButtonIndex","barStyle","searchBarStyle","isTranslucent","searchTextField"};const char *setters[]={"setText:","setPlaceholder:","setPrompt:","setDelegate:","setTintColor:","setBarTintColor:","setShowsCancelButton:","setShowsCancelButton:animated:","setShowsScopeBar:","setScopeButtonTitles:","setSelectedScopeButtonIndex:","setBarStyle:","setSearchBarStyle:","setTranslucent:"};for(unsigned i=0;i<COUNT(getters);++i)if(!strcmp(selector,getters[i]))return (Method)search_bar_get;for(unsigned i=0;i<COUNT(setters);++i)if(!strcmp(selector,setters[i]))return (Method)search_bar_set;
        const char *input[]={"keyboardType","autocapitalizationType","autocorrectionType","spellCheckingType","returnKeyType","secureTextEntry"};for(unsigned i=0;i<COUNT(input);++i){if(!strcmp(selector,input[i]))return (Method)search_bar_input_get;char setter[80];snprintf(setter,sizeof(setter),"set%c%s:",(char)(input[i][0]-'a'+'A'),input[i]+1);if(!strcmp(selector,setter))return (Method)search_bar_input_set;}
        if(!strcmp(selector,"becomeFirstResponder") || !strcmp(selector,"resignFirstResponder") || !strcmp(selector,"isFirstResponder") || !strcmp(selector,"canBecomeFirstResponder") || !strcmp(selector,"canResignFirstResponder"))return (Method)search_bar_first;
        if(!strcmp(selector,"sizeThatFits:"))return (Method)search_bar_size;if(!strcmp(selector,"cancelSearch:"))return (Method)search_bar_cancel;if(!strcmp(selector,"selectSearchScope:"))return (Method)search_scope_action;
    }
    if(!class_receiver && class_inherits(cls,external_class("_OBJC_CLASS_$_UISearchController"))){if(!strcmp(selector,"initWithSearchResultsController:"))return (Method)search_controller_init;if(!strcmp(selector,"init"))return (Method)search_controller_plain;
        const char *getters[]={"searchBar","searchResultsController","searchResultsUpdater","delegate","isActive","dimsBackgroundDuringPresentation","obscuresBackgroundDuringPresentation","hidesNavigationBarDuringPresentation"},*setters[]={"setSearchResultsUpdater:","setDelegate:","setActive:","setDimsBackgroundDuringPresentation:","setObscuresBackgroundDuringPresentation:","setHidesNavigationBarDuringPresentation:"};for(unsigned i=0;i<COUNT(getters);++i)if(!strcmp(selector,getters[i]))return (Method)search_controller_get;for(unsigned i=0;i<COUNT(setters);++i)if(!strcmp(selector,setters[i]))return (Method)search_controller_set;
    }
    if (!class_receiver && (!strcmp(receiver,"_OBJC_CLASS_$_NSString") || !strcmp(receiver,"_OBJC_CLASS_$_NSMutableString")) && !strcmp(selector,"sizeWithFont:")) return (Method)ui_string_size;
    if (!class_receiver && (!strcmp(receiver,"_OBJC_CLASS_$_NSAttributedString") || !strcmp(receiver,"_OBJC_CLASS_$_NSMutableAttributedString") || !strcmp(receiver,"_OBJC_CLASS_$_NSTextStorage"))) {
        if (!strcmp(selector,"initWithString:attributes:")) return (Method)attributed_init;
        if (!strcmp(selector,"initWithString:")) return (Method)attributed_init_string;
        if (!strcmp(selector,"initWithAttributedString:")) return (Method)attributed_init_copy;
        if (!strcmp(selector,"string")) return (Method)attributed_string;
        if (!strcmp(selector,"length")) return (Method)attributed_length;
        if (!strcmp(selector,"attributesAtIndex:effectiveRange:")) return (Method)attributed_attributes;
        if (!strcmp(selector,"attribute:atIndex:effectiveRange:")) return (Method)attributed_attribute;
        if (!strcmp(selector,"copy") || !strcmp(selector,"mutableCopy") || !strcmp(selector,"copyWithZone:") || !strcmp(selector,"mutableCopyWithZone:")) return (Method)attributed_copy;
        if (strcmp(receiver,"_OBJC_CLASS_$_NSAttributedString")) {
            if (!strcmp(selector,"addAttributes:range:") || !strcmp(selector,"setAttributes:range:")) return (Method)attributed_add_attributes;
            if (!strcmp(selector,"addAttribute:value:range:")) return (Method)attributed_add_attribute;
            if (!strcmp(selector,"appendAttributedString:")) return (Method)attributed_append;
            if (!strcmp(selector,"replaceCharactersInRange:withString:") || !strcmp(selector,"replaceCharactersInRange:withAttributedString:"))return (Method)attributed_replace;
            if (!strcmp(selector,"insertAttributedString:atIndex:"))return (Method)attributed_insert;
            if (!strcmp(selector,"deleteCharactersInRange:"))return (Method)attributed_delete;
            if (!strcmp(selector,"setAttributedString:"))return (Method)attributed_set;
            if (!strcmp(selector,"removeAttribute:range:"))return (Method)attributed_remove_attribute;
        }
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UIImage")) {
        if(class_receiver && !strcmp(selector,"animatedImageWithImages:duration:"))return (Method)ui_image_animated;
        if(class_receiver && !strcmp(selector,"animatedImageNamed:duration:"))return (Method)ui_image_animated_named;
        if(!class_receiver && !strcmp(selector,"images"))return (Method)ui_image_frames;if(!class_receiver && !strcmp(selector,"duration"))return (Method)ui_image_duration;
        if(class_receiver && !strcmp(selector,"imageWithCGImage:"))return (Method)ui_image_cg_plain;
        if(class_receiver && !strcmp(selector,"imageWithCGImage:scale:orientation:"))return (Method)ui_image_cg_scale;
        if(!class_receiver && !strcmp(selector,"initWithCGImage:scale:orientation:"))return (Method)ui_image_init_cg_scale;
        if(!class_receiver && !strcmp(selector,"imageOrientation"))return (Method)ui_image_orientation;
        if (class_receiver && !strcmp(selector,"imageWithData:scale:")) return (Method)ui_image_data_scale;
        if (class_receiver && !strcmp(selector,"imageWithContentsOfFile:")) return (Method)ui_image_file;
        if (!class_receiver && !strcmp(selector,"initWithData:")) return (Method)ui_image_init_data;
        if (!class_receiver && !strcmp(selector,"initWithCGImage:")) return (Method)ui_image_init_cg;
        if (!class_receiver && !strcmp(selector,"initWithData:scale:")) return (Method)ui_image_init_data_scale;
        if (!class_receiver && !strcmp(selector,"CGImage")) return (Method)ui_image_cg;
        if (!class_receiver && !strcmp(selector,"hash")) return (Method)ui_image_hash;
        if (!class_receiver && !strcmp(selector,"drawInRect:")) return (Method)ui_image_draw;
        if (!class_receiver && !strcmp(selector,"drawAtPoint:")) return (Method)ui_image_draw_point;
        if (class_receiver && !strcmp(selector,"imageNamed:")) return (Method)ui_image_named;
        if (class_receiver && !strcmp(selector,"imageNamed:inBundle:compatibleWithTraitCollection:")) return (Method)ui_image_named_bundle;
        if (!class_receiver && !strcmp(selector,"imageWithRenderingMode:")) return (Method)ui_image_rendering;
        if (!class_receiver && !strcmp(selector,"renderingMode")) return (Method)ui_image_mode;
        if (!class_receiver && !strcmp(selector,"scale")) return (Method)ui_image_scale;
        if (!class_receiver && !strcmp(selector,"size")) return (Method)ui_image_size;
        if (!class_receiver && !strcmp(selector,"imageAsset")) return (Method)ui_image_asset;
        if (!class_receiver && !strcmp(selector,"traitCollection")) return (Method)ui_image_traits;
        if (!class_receiver && (!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:"))) return (Method)metal_object_retain;
    }
    if(!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_UIImageAsset")){
        if(!strcmp(selector,"registerImage:withTraitCollection:"))return (Method)image_asset_register;
        if(!strcmp(selector,"unregisterImageWithTraitCollection:"))return (Method)image_asset_unregister;
        if(!strcmp(selector,"imageWithTraitCollection:"))return (Method)image_asset_image;
    }
    if (!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_NSShadow")) {
        if (!strcmp(selector,"setShadowColor:")) return (Method)ui_shadow_color;
        if (!strcmp(selector,"shadowColor")) return (Method)ui_shadow_get_color;
        if (!strcmp(selector,"setShadowOffset:")) return (Method)ui_shadow_offset;
        if (!strcmp(selector,"shadowOffset")) return (Method)ui_shadow_get_offset;
        if (!strcmp(selector,"setShadowBlurRadius:")) return (Method)ui_shadow_blur;
        if (!strcmp(selector,"shadowBlurRadius")) return (Method)ui_shadow_get_blur;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UIColor") && !class_receiver) {
        if (!strcmp(selector,"initWithWhite:alpha:")) return (Method)ui_color_init_white;
        if (!strcmp(selector,"initWithRed:green:blue:alpha:")) return (Method)ui_color_init_rgba;
        if (!strcmp(selector,"initWithCGColor:")) return (Method)ui_color_init_cg;
        if (!strcmp(selector,"initWithPatternImage:")) return (Method)ui_color_init_pattern;
        if (!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:")) return (Method)identity;
        if (!strcmp(selector,"set") || !strcmp(selector,"setFill") || !strcmp(selector,"setStroke")) return (Method)ui_color_set;
        if (!strcmp(selector,"CGColor")) return (Method)identity;
        if (!strcmp(selector,"getRed:green:blue:alpha:")) return (Method)ui_color_get_rgba;
        if (!strcmp(selector,"colorWithAlphaComponent:")) return (Method)ui_color_alpha;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UIColor") && class_receiver) {
        if (!strcmp(selector,"colorWithPatternImage:")) return (Method)ui_color_pattern;
        if (!strcmp(selector,"colorWithWhite:alpha:")) return (Method)ui_color_white;
        if (!strcmp(selector,"colorWithRed:green:blue:alpha:")) return (Method)ui_color_rgba;
        if (!strcmp(selector,"colorWithCGColor:")) return (Method)ui_color_from_cg;
        if (!strcmp(selector,"blackColor")) return (Method)ui_color_black;
        if (!strcmp(selector,"clearColor")) return (Method)ui_color_clear;
        const char *names[]={"whiteColor","lightGrayColor","grayColor","darkGrayColor","redColor","greenColor","blueColor","yellowColor","cyanColor","magentaColor","orangeColor","purpleColor","brownColor"};
        for (unsigned i=0;i<COUNT(names);++i) if (!strcmp(selector,names[i])) return (Method)ui_color_named;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UIFontDescriptor")) {
        if (class_receiver && !strcmp(selector,"fontDescriptorWithFontAttributes:")) return (Method)ui_font_descriptor;
        if (class_receiver && !strcmp(selector,"preferredFontDescriptorWithTextStyle:")) return (Method)ui_font_preferred_descriptor;
        if (!class_receiver && !strcmp(selector,"fontAttributes")) return (Method)ui_font_attributes;
        if (!class_receiver && !strcmp(selector,"objectForKey:")) return (Method)ui_font_attribute;
        if (!class_receiver && !strcmp(selector,"pointSize")) return (Method)ui_font_descriptor_size;
        if (!class_receiver && !strcmp(selector,"symbolicTraits")) return (Method)ui_font_symbolic_traits;
        if (!class_receiver && !strcmp(selector,"fontDescriptorWithSymbolicTraits:")) return (Method)ui_font_with_traits;
        if (!class_receiver && !strcmp(selector,"fontDescriptorByAddingAttributes:")) return (Method)ui_font_with_attributes;
        if (!class_receiver && !strcmp(selector,"fontDescriptorWithSize:")) return (Method)ui_font_with_size;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_UIFont")) {
        if (class_receiver && (!strcmp(selector,"systemFontOfSize:") || !strcmp(selector,"boldSystemFontOfSize:") || !strcmp(selector,"italicSystemFontOfSize:"))) return (Method)ui_font_system;
        if (class_receiver && !strcmp(selector,"systemFontOfSize:weight:")) return (Method)ui_font_system_weight;
        if (class_receiver && !strcmp(selector,"fontWithName:size:")) return (Method)ui_font_named;
        if (class_receiver && !strcmp(selector,"fontWithDescriptor:size:")) return (Method)ui_font_create;
        if (class_receiver && !strcmp(selector,"preferredFontForTextStyle:")) return (Method)ui_font_preferred;
        if (class_receiver && !strcmp(selector,"preferredFontForTextStyle:compatibleWithTraitCollection:")) return (Method)ui_font_preferred_traits;
        if (class_receiver && (!strcmp(selector,"buttonFontSize") || !strcmp(selector,"labelFontSize") || !strcmp(selector,"systemFontSize") || !strcmp(selector,"smallSystemFontSize"))) return (Method)ui_font_standard_size;
        if (!class_receiver && !strcmp(selector,"fontDescriptor")) return (Method)ui_font_get_descriptor;
        if (!class_receiver && !strcmp(selector,"pointSize")) return (Method)ui_font_size;
        if (!class_receiver && (!strcmp(selector,"fontName") || !strcmp(selector,"familyName"))) return (Method)ui_font_name;
        if (!class_receiver && !strcmp(selector,"fontWithSize:")) return (Method)ui_font_resize;
        const char *metrics[]={"lineHeight","ascender","descender","leading","capHeight","xHeight"};
        if (!class_receiver) for (unsigned i=0;i<COUNT(metrics);++i) if (!strcmp(selector,metrics[i])) return (Method)ui_font_metric;
    }
    if(!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_NSTextContainer")){
        if(!strcmp(selector,"lineFragmentPadding"))return (Method)text_container_padding;
        if(!strcmp(selector,"setLineFragmentPadding:"))return (Method)text_container_set_padding;
    }
    const char *base=class_receiver ? receiver : external_base(read_word(object));
    if(!class_receiver && class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UITextView"))){
        if(!strcmp(selector,"init"))return (Method)text_editor_plain;if(!strcmp(selector,"initWithFrame:"))return (Method)text_editor_frame;if(!strcmp(selector,"initWithFrame:textContainer:"))return (Method)text_editor_init;
        const char *common[]={"text","textColor","font","returnKeyType","autocapitalizationType","autocorrectionType","textAlignment","delegate","keyboardType","spellCheckingType"};
        if(paragraph_property(selector,common,COUNT(common),0)>=0)return (Method)text_field_get;
        if(paragraph_property(selector,common,COUNT(common),1)>=0)return (Method)text_field_set;
        if(!strcmp(selector,"linkTextAttributes"))return (Method)text_editor_get_link_attributes;
        if(!strcmp(selector,"setLinkTextAttributes:"))return (Method)text_editor_link_attributes;
        if(!strcmp(selector,"attributedText"))return (Method)text_editor_get_attributed;if(!strcmp(selector,"setAttributedText:"))return (Method)text_editor_attributed;
        if(!strcmp(selector,"textContainerInset"))return (Method)text_editor_insets;if(!strcmp(selector,"setTextContainerInset:"))return (Method)text_editor_set_insets;
        if(!strcmp(selector,"textContainer"))return (Method)text_editor_container;
        if(!strcmp(selector,"textStorage"))return (Method)textkit_editor_storage;
        if(!strcmp(selector,"layoutManager"))return (Method)textkit_editor_manager;
        if(!strcmp(selector,"selectedRange"))return (Method)text_editor_selection;if(!strcmp(selector,"setSelectedRange:"))return (Method)text_editor_set_selection;
        if(!strcmp(selector,"isEditable") || !strcmp(selector,"editable") || !strcmp(selector,"isSelectable") || !strcmp(selector,"selectable") || !strcmp(selector,"dataDetectorTypes"))return (Method)text_editor_property;
        if(!strcmp(selector,"setEditable:") || !strcmp(selector,"setSelectable:") || !strcmp(selector,"setDataDetectorTypes:"))return (Method)text_editor_set_property;
    }
    if (!class_receiver && base && !strcmp(base,"_OBJC_CLASS_$_NSTextAttachment")) {
        if (!strcmp(selector,"initWithData:ofType:")) return (Method)ui_attachment_init;
        if (!strcmp(selector,"setImage:")) return (Method)ui_attachment_image;
        if (!strcmp(selector,"image")) return (Method)ui_attachment_get_image;
    }
    if (!class_receiver && base && !strcmp(base,"_OBJC_CLASS_$_UITextField")) {
        if(!strcmp(selector,"leftView") || !strcmp(selector,"rightView") || !strcmp(selector,"leftViewMode") || !strcmp(selector,"rightViewMode"))return (Method)text_accessory_get;
        if(!strcmp(selector,"setLeftView:") || !strcmp(selector,"setRightView:") || !strcmp(selector,"setLeftViewMode:") || !strcmp(selector,"setRightViewMode:"))return (Method)text_accessory_set;
        if(!strcmp(selector,"leftViewRectForBounds:") || !strcmp(selector,"rightViewRectForBounds:"))return (Method)text_accessory_rect;
        if(!strcmp(selector,"textRectForBounds:") || !strcmp(selector,"editingRectForBounds:") || !strcmp(selector,"placeholderRectForBounds:"))return (Method)text_content_rect;
        if(!strcmp(selector,"adjustsFontForContentSizeCategory"))return (Method)text_dynamic_type;if(!strcmp(selector,"setAdjustsFontForContentSizeCategory:"))return (Method)text_set_dynamic_type;
        if (text_field_property(selector,0)>=0) return (Method)text_field_get;
        if (text_field_property(selector,1)>=0) return (Method)text_field_set;
    }
    return NULL;
}
