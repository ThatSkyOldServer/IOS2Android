#include <ctype.h>
struct NibValue { uint32_t key,type; uint64_t integer; double number; const unsigned char *bytes; size_t length; };
struct NibObject { uint32_t type,first,count; Word object; unsigned decoded,owned; };
struct NibArchive { unsigned references,count,key_count,value_count,class_count,depth; unsigned char *bytes; size_t length; struct NibObject *objects; struct NibValue *values; char **keys,**classes; Word owner,external,bundle; };
struct NibResource { Word isa,data,bundle,name; struct MetalLifetime lifetime; };
struct NibCoder { Word isa; struct NibArchive *archive; uint32_t index; struct MetalLifetime lifetime; };
struct NibCursor { const unsigned char *next,*end; };
static const unsigned char *nib_take(struct NibCursor *cursor,size_t length) { if(length>(size_t)(cursor->end-cursor->next))stop("Truncated nib archive","UINib");const unsigned char *bytes=cursor->next;cursor->next+=length;return bytes; }
static uint32_t nib_u32(const void *bytes) { uint32_t value;memcpy(&value,bytes,4);return value; }
static uint32_t nib_varint(struct NibCursor *cursor) { uint32_t value=0;for(unsigned shift=0;shift<35;shift+=7){unsigned byte=*nib_take(cursor,1);if(shift==28 && (byte&127)>15)break;value|=(byte&127)<<shift;if(byte&128)return value;}stop("Invalid nib integer","UINib");return 0; }
static char *nib_string(struct NibCursor *cursor,size_t length) { const unsigned char *bytes=nib_take(cursor,length);char *value=malloc(length+1);if(!value)stop("Allocation failed","Nib string");memcpy(value,bytes,length);value[length]=0;return value; }
static void nib_release(struct NibArchive *archive) {
    if(--archive->references)return;for(unsigned i=0;archive->objects && i<archive->count;++i)if(archive->objects[i].owned)metal_object_release(archive->objects[i].object);
    for(unsigned i=0;archive->keys && i<archive->key_count;++i)free(archive->keys[i]);for(unsigned i=0;archive->classes && i<archive->class_count;++i)free(archive->classes[i]);
    free(archive->keys);free(archive->classes);free(archive->objects);free(archive->values);free(archive->bytes);dictionary_reference(archive->owner,"release");map_destroy((void *)archive->external);dictionary_reference(archive->bundle,"release");free(archive);
}
static struct NibArchive *nib_parse(Word data) {
    struct DataView view=data_view(data,"Nib archive");size_t length=view.length;const unsigned char *source=view.bytes;
    if(length<50 || memcmp(source,"NIBArchive",10) || nib_u32(source+10)!=1)stop("Unsupported nib archive format","UINib");
    if(length>UINT32_MAX)stop("Nib archive too large","UINib");
    struct NibArchive *a=calloc(1,sizeof(*a));if(!a)stop("Allocation failed","Nib archive");a->references=1;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){a->length=length;a->bytes=malloc(length);if(!a->bytes)stop("Allocation failed","Nib bytes");memcpy(a->bytes,source,length);
    uint32_t counts[4],offsets[5];for(unsigned i=0;i<4;++i){counts[i]=nib_u32(source+18+8*i);offsets[i]=nib_u32(source+22+8*i);if(counts[i]>length || offsets[i]<50 || offsets[i]>length || (i && offsets[i]<offsets[i-1]))stop("Invalid nib table bounds","UINib");}offsets[4]=(uint32_t)length;
    a->count=counts[0];a->key_count=counts[1];a->value_count=counts[2];a->class_count=counts[3];if(!a->count || length>UINT32_MAX)stop("Invalid nib archive size","UINib");
    a->objects=calloc(a->count,sizeof(*a->objects));a->keys=calloc(a->key_count,sizeof(*a->keys));a->values=calloc(a->value_count,sizeof(*a->values));a->classes=calloc(a->class_count,sizeof(*a->classes));if(!a->objects || !a->keys || !a->values || !a->classes)stop("Allocation failed","Nib tables");
    for(unsigned table=0;table<4;++table){struct NibCursor c={a->bytes+offsets[table],a->bytes+offsets[table+1]};
        for(unsigned i=0;i<counts[table];++i){
            if(table==0){struct NibObject *o=a->objects+i;o->type=nib_varint(&c);o->first=nib_varint(&c);o->count=nib_varint(&c);if(o->type>=a->class_count || o->first>a->value_count || o->count>a->value_count-o->first)stop("Invalid nib object","UINib");}
            else if(table==1){size_t n=nib_varint(&c);a->keys[i]=nib_string(&c,n);}
            else if(table==3){size_t n=nib_varint(&c),extra=nib_varint(&c);nib_take(&c,extra*4);if(!n)stop("Empty nib class","UINib");a->classes[i]=nib_string(&c,n);if(a->classes[i][n-1])stop("Unterminated nib class","UINib");}
            else {struct NibValue *v=a->values+i;v->key=nib_varint(&c);v->type=*nib_take(&c,1);if(v->key>=a->key_count || v->type>10)stop("Invalid nib value","UINib");
                if(v->type<=3){size_t n=(size_t)1<<v->type;memcpy(&v->integer,nib_take(&c,n),n);if(n==2)v->integer=(int16_t)v->integer;else if(n==4)v->integer=(int32_t)v->integer;v->number=(double)(int64_t)v->integer;}
                else if(v->type==4 || v->type==5){v->integer=v->type==4;v->number=v->integer;}
                else if(v->type==6){float value;memcpy(&value,nib_take(&c,4),4);v->number=value;}
                else if(v->type==7)memcpy(&v->number,nib_take(&c,8),8);
                else if(v->type==8){v->length=nib_varint(&c);v->bytes=nib_take(&c,v->length);}
                else if(v->type==10){v->integer=nib_u32(nib_take(&c,4));if(v->integer>=a->count)stop("Invalid nib object reference","UINib");}
            }
        }
        if(c.next!=c.end)stop("Unexpected nib table bytes","UINib");
    }
    }
    active_guest_call_boundary=call.previous;if(failed){nib_release(a);propagate_guest_failure();}return a;
}
static struct NibValue *nib_field(struct NibArchive *a,unsigned index,const char *key) { struct NibObject *o=a->objects+index;for(unsigned i=0;i<o->count;++i){struct NibValue *v=a->values+o->first+i;if(!strcmp(a->keys[v->key],key))return v;}return NULL; }
static double nib_number(struct NibArchive *a,unsigned index,const char *key,double fallback) { struct NibValue *v=nib_field(a,index,key);return v && v->type<8 ? v->number : fallback; }
static Word nib_decode(struct NibArchive *,unsigned);
static Word nib_coder_create(struct NibArchive *,unsigned);
static Word nib_initialize_object(Word object,Method initialize,struct NibArchive *archive,unsigned index) {
    Word coder=nib_coder_create(archive,index),result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)result=initialize(object,"initWithCoder:",coder,0,0,0);
    active_guest_call_boundary=call.previous;metal_object_release(coder);if(failed)propagate_guest_failure();return result;
}
static Word nib_value_object(struct NibArchive *a,struct NibValue *value) {
    if(!value || value->type==9)return 0;if(value->type==10)return nib_decode(a,(unsigned)value->integer);
    if(value->type==8)return data_with_bytes(external_class("_OBJC_CLASS_$_NSData"),"Nib data",value->bytes,value->length);
    if(value->type==6 || value->type==7)return real_number_factory(external_class("_OBJC_CLASS_$_NSNumber"),"Nib number",value->number);return number_integer(value->integer);
}
static Word nib_field_object(struct NibArchive *a,unsigned index,const char *name) { return nib_value_object(a,nib_field(a,index,name)); }
static void nib_geometry(struct NibArchive *a,unsigned index,const char *key,double *values,unsigned count) { struct NibValue *v=nib_field(a,index,key);if(!v)return;if(v->type!=8 || v->length!=1+8*count || v->bytes[0]!=7)stop("Unsupported nib geometry",key);memcpy(values,v->bytes+1,8*count); }
static void nib_coder_destroy(Word object) { struct NibCoder *coder=(void *)object;nib_release(coder->archive);free(coder); }
static Word nib_coder_create(struct NibArchive *a,unsigned index) { struct NibCoder *coder=calloc(1,sizeof(*coder));if(!coder)stop("Allocation failed","Nib decoder");coder->isa=external_class("_OBJC_CLASS_$_I2ANibDecoder");coder->archive=a;coder->index=index;++a->references;metal_lifetime_init((Word)coder,offsetof(struct NibCoder,lifetime),nib_coder_destroy);return (Word)coder; }
static Word nib_view_initialize(Word object,const char *selector,struct NibCoder *coder) {
    if(!coder || coder->isa!=external_class("_OBJC_CLASS_$_I2ANibDecoder"))stop("Unsupported UIKit coder",selector);struct NibArchive *a=coder->archive;unsigned index=coder->index;
    struct GuestRect bounds={0};struct GuestPoint center={0};nib_geometry(a,index,"UIBounds",(double *)&bounds,4);center=(struct GuestPoint){bounds.width*.5,bounds.height*.5};nib_geometry(a,index,"UICenter",(double *)&center,2);
    view_init_frame(object,selector,(struct GuestRect){center.x-bounds.width*.5,center.y-bounds.height*.5,bounds.width,bounds.height});struct ViewState *s=view_state(object);s->bounds=bounds;
    s->tag=(long)nib_number(a,index,"UITag",0);s->hidden=nib_number(a,index,"UIHidden",0)!=0;s->alpha=nib_number(a,index,"UIAlpha",1);s->interaction=!nib_number(a,index,"UIUserInteractionDisabled",0);s->autoresizing=(long)nib_number(a,index,"UIAutoresizingMask",0);s->content_mode=(long)nib_number(a,index,"UIContentMode",0);s->translates=nib_field(a,index,"UIViewDoesNotTranslateAutoresizingMaskIntoConstraints")==NULL;store_strong(&s->background,nib_field_object(a,index,"UIBackgroundColor"));
    Word cls=read_word(object);if(class_inherits(cls,external_class("_OBJC_CLASS_$_UILabel"))){struct LabelState *label=label_state(object);Word text=nib_field_object(a,index,"UIText"),font=nib_field_object(a,index,"UIFont"),color=nib_field_object(a,index,"UITextColor");if(text)label->text=text;if(font)label->font=font;if(color)label->color=color;label->alignment=(long)nib_number(a,index,"UITextAlignment",4);label->lines=(long)nib_number(a,index,"UINumberOfLines",1);label->line_break=(long)nib_number(a,index,"UILineBreakMode",4);}
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UIImageView")))store_strong(&control_state(object)->image,nib_field_object(a,index,"UIImage"));
    if(class_inherits(cls,external_class("_OBJC_CLASS_$_UITableViewCell"))){struct TableCellState *cell=table_cell_state(object);cell->style=(long)nib_number(a,index,"UIStyle",0);store_strong(&cell->identifier,nib_field_object(a,index,"UIReuseIdentifier"));Word content=nib_field_object(a,index,"UITableViewCellContentView");if(content){store_strong(&cell->content,content);if(view_state(content)->parent!=object)view_add(object,selector,content);}cell->selection_style=(long)nib_number(a,index,"UISelectionStyle",3);}
    struct Sequence *children=(void *)nib_field_object(a,index,"UISubviews");if(children)for(size_t i=0;i<children->count;++i)view_add(object,selector,children->items[i]);
    struct Sequence *gestures=(void *)nib_field_object(a,index,"UIGestureRecognizers");if(gestures)for(size_t i=0;i<gestures->count;++i)view_add_gesture(object,selector,gestures->items[i]);
    struct Sequence *constraints=(void *)nib_field_object(a,index,"UIViewAutolayoutConstraints");if(constraints)for(size_t i=0;i<constraints->count;++i)view_add_constraint(object,selector,constraints->items[i]);return object;
}
static Word nib_decode(struct NibArchive *a,unsigned index) {
    if(index>=a->count)stop("Invalid nib object index","UINib");struct NibObject *o=a->objects+index;if(o->decoded)return o->object;if(++a->depth>128)stop("Nib nesting exceeds limit","UINib");o->decoded=1;const char *name=a->classes[o->type];
    if(!strcmp(name,"UIProxyObject")){Word identifier=nib_field_object(a,index,"UIProxiedObjectIdentifier");const char *proxy=string_bytes(identifier,"Nib proxy");if(!strcmp(proxy,"IBFilesOwner"))o->object=a->owner;else if(strcmp(proxy,"IBFirstResponder")){o->object=a->external ? map_get((void *)a->external,"Nib proxy",identifier) : 0;if(!o->object)stop("Missing external nib object",proxy);}}
    else if(!strcmp(name,"NSString") || !strcmp(name,"NSMutableString")){struct NibValue *v=nib_field(a,index,"NS.bytes");if(!v || v->type!=8)stop("Invalid nib string","UINib");o->object=text_decode(class_from_name(name),v->bytes,v->length,4);}
    else if(!strcmp(name,"NSArray") || !strcmp(name,"NSMutableArray") || !strcmp(name,"NSDictionary") || !strcmp(name,"NSMutableDictionary")){
        int dictionary=strstr(name,"Dictionary")!=NULL;Word cls=class_from_name(name);o->object=dictionary ? empty_map(cls) : sequence_empty(cls);o->owned=1;Word key=0;unsigned pair=0;
        for(unsigned i=0;i<o->count;++i){struct NibValue *v=a->values+o->first+i;if(strcmp(a->keys[v->key],"UINibEncoderEmptyKey"))continue;Word value=nib_value_object(a,v);if(dictionary){if(!(pair++&1))key=value;else map_set((void *)o->object,"Nib dictionary",value,key);}else if(value)sequence_add((void *)o->object,"Nib array",value);}
        if(dictionary && (pair&1))stop("Odd nib dictionary item count","UINib");
    } else if(!strcmp(name,"NSNumber")){struct NibValue *v=nib_field(a,index,"NS.dblval");if(!v)v=nib_field(a,index,"NS.intval");if(!v)v=nib_field(a,index,"NS.boolval");o->object=nib_value_object(a,v);}
    else if(!strcmp(name,"UIColor")){double alpha=nib_number(a,index,"UIAlpha",1),white=nib_number(a,index,"UIWhite",0);o->object=nib_field(a,index,"UIWhite") ? ui_color_white(external_class("_OBJC_CLASS_$_UIColor"),"Nib color",white,alpha) : ui_color_rgba(external_class("_OBJC_CLASS_$_UIColor"),"Nib color",nib_number(a,index,"UIRed-Double",nib_number(a,index,"UIRed",0)),nib_number(a,index,"UIGreen-Double",nib_number(a,index,"UIGreen",0)),nib_number(a,index,"UIBlue-Double",nib_number(a,index,"UIBlue",0)),alpha);}
    else if(!strcmp(name,"UIFont")){Word font=nib_field_object(a,index,"UIFontName");o->object=ui_font_named(external_class("_OBJC_CLASS_$_UIFont"),"Nib font",font,nib_number(a,index,"UIFontPointSize",17));}
    else if(!strcmp(name,"UIImageNibPlaceholder")){Word image=nib_field_object(a,index,"UIResourceName");o->object=ui_image_named_bundle(external_class("_OBJC_CLASS_$_UIImage"),"Nib image",image,a->bundle,0);if(!o->object)stop("Nib image resource was not found",string_bytes(image,"Nib image"));}
    else if(!strcmp(name,"NSLayoutConstraint")){o->object=constraint_create(external_class("_OBJC_CLASS_$_NSLayoutConstraint"),"Nib constraint",nib_field_object(a,index,"NSFirstItem"),(intptr_t)nib_number(a,index,"NSFirstAttributeV2",nib_number(a,index,"NSFirstAttribute",0)),(intptr_t)nib_number(a,index,"NSRelation",0),nib_field_object(a,index,"NSSecondItem"),(intptr_t)nib_number(a,index,"NSSecondAttributeV2",nib_number(a,index,"NSSecondAttribute",0)),nib_number(a,index,"NSMultiplier",1),nib_number(a,index,"NSConstantV2",nib_number(a,index,"NSConstant",0)));constraint_set_priority((void *)o->object,"Nib priority",(float)nib_number(a,index,"NSPriority",1000));}
    else if(!strcmp(name,"UIRuntimeUserDefinedRuntimeAttributesPlaceholder"))o->object=0;
    else {if(!strcmp(name,"UIClassSwapper"))name=string_bytes(nib_field_object(a,index,"UIClassName"),"Nib class");Word cls=class_from_name(name);if(!cls)stop("Unknown nib class",name);o->object=(in_image(cls) || dynamic_class(cls)) ? guest_object(cls) : host_allocate(cls);o->owned=1;Method initialize=find_implementation(o->object,"initWithCoder:");if(!initialize)stop("Nib class has no coding initializer",name);o->object=nib_initialize_object(o->object,initialize,a,index);}
    --a->depth;return o->object;
}
static void nib_resource_destroy(Word object) { struct NibResource *nib=(void *)object;dictionary_reference(nib->data,"release");dictionary_reference(nib->bundle,"release");dictionary_reference(nib->name,"release");free(nib); }
static Word nib_resource_data(Word cls,const char *selector,Word data,Word source) { if(!data)stop("Missing nib data",selector);struct NibResource *nib=calloc(1,sizeof(*nib));if(!nib)stop("Allocation failed",selector);nib->isa=cls;metal_lifetime_init((Word)nib,offsetof(struct NibResource,lifetime),nib_resource_destroy);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){nib->data=data_copy(data,"copy");nib->bundle=dictionary_reference(source ? source : (Word)&bundle,"retain");}
    active_guest_call_boundary=call.previous;if(failed){metal_object_release((Word)nib);propagate_guest_failure();}return metal_object_autorelease((Word)nib); }
static Word nib_resource_name(Word cls,const char *selector,Word name,Word source) {
    if(!name)stop("Missing nib name",selector);if(!source)source=(Word)&bundle;Word path=bundle_resource(source,selector,name,copy_string("nib"));if(!path)stop("Nib resource was not found",string_bytes(name,selector));
    Word data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,path);if(!data){path=append_path(path,selector,copy_string("runtime.nib"));data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,path);}if(!data)stop("Unable to read nib resource",string_bytes(name,selector));
    Word object=nib_resource_data(cls,selector,data,source);((struct NibResource *)object)->name=text_copy(name,"copy");return object;
}
static void nib_runtime_attributes(struct NibArchive *a,unsigned index,const char *selector) {
    Word target=nib_field_object(a,index,"UIObject"),keys=nib_field_object(a,index,"UIKeyPaths"),values=nib_field_object(a,index,"UIValues");
    if(!target)target=nib_field_object(a,index,"UITarget");
    if(!target || !keys || !values)stop("Malformed runtime-defined attributes",selector);
    struct ArrayView names=array_view(keys,selector),items=array_view(values,selector);if(names.count!=items.count)stop("Mismatched runtime-defined attributes",selector);
    Method set=find_implementation(target,"setValue:forKeyPath:");if(!set)stop("Runtime attribute KVC is unavailable",selector);
    for(size_t i=0;i<names.count;++i)set(target,"setValue:forKeyPath:",array_view_at(&items,i,selector),array_view_at(&names,i,selector),0,0);
}
static Word nib_instantiate(struct NibResource *nib,const char *selector,Word owner,Word options) {
    struct NibArchive *a=nib_parse(nib->data);volatile Word result=0;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){a->owner=dictionary_reference(owner,"retain");a->bundle=dictionary_reference(nib->bundle,"retain");
    if(options){Method get=find_implementation(options,"objectForKey:");if(!get)stop("Invalid nib options",selector);Word external=get(options,"objectForKey:",copy_string("UINibExternalObjects"),0,0,0);a->external=external ? map_copy((void *)external,"copy") : 0;}
    struct Sequence *top=(void *)nib_field_object(a,0,"UINibTopLevelObjectsKey"),*objects=(void *)nib_field_object(a,0,"UINibObjectsKey");if(!top || !objects || (read_word((Word)top)!=external_class("_OBJC_CLASS_$_NSArray") && read_word((Word)top)!=external_class("_OBJC_CLASS_$_NSMutableArray")) || (read_word((Word)objects)!=external_class("_OBJC_CLASS_$_NSArray") && read_word((Word)objects)!=external_class("_OBJC_CLASS_$_NSMutableArray")))stop("Nib root collections are invalid",selector);
    struct NibValue *connections=nib_field(a,0,"UINibConnectionsKey");if(connections && connections->type==10){struct NibObject *list=a->objects+connections->integer;
        for(unsigned i=0;i<list->count;++i){struct NibValue *v=a->values+list->first+i;if(strcmp(a->keys[v->key],"UINibEncoderEmptyKey"))continue;if(v->type!=10)stop("Invalid nib connection",selector);unsigned index=(unsigned)v->integer;const char *kind=a->classes[a->objects[index].type];
            Word label=nib_field_object(a,index,"UILabel"),source=nib_field_object(a,index,"UISource"),destination=nib_field_object(a,index,"UIDestination");if(!source || !label)stop("Invalid nib connection",selector);
            if(!strcmp(kind,"UIRuntimeEventConnection")){
                Word events=(Word)nib_number(a,index,"UIEventMask",0);const char *action=string_bytes(label,selector);
                Method add=find_implementation(source,"addTarget:action:forControlEvents:");if(!add || !events)stop("Invalid nib event connection",selector);
                add(source,"addTarget:action:forControlEvents:",destination,(Word)action,events,0);
            }else if(!strcmp(kind,"UIRuntimeOutletConnection") || !strcmp(kind,"UIRuntimeOutletCollectionConnection")){
                Method set=find_implementation(source,"setValue:forKey:");if(!set)stop("Nib outlet assignment is unavailable",selector);
                Word assigned=destination;
                if(!strcmp(kind,"UIRuntimeOutletCollectionConnection")){
                    Method get=find_implementation(source,"valueForKey:");if(!get)stop("Nib outlet collection getter is unavailable",selector);
                    Word existing=get(source,"valueForKey:",label,0,0,0);struct Sequence *items=ui_array_snapshot(existing,selector);
                    if(destination)sequence_add(items,selector,destination);assigned=metal_object_autorelease((Word)items);
                }
                set(source,"setValue:forKey:",assigned,label,0,0);
            }else stop("Unsupported nib connection",kind);
        }
    }
    for(unsigned i=0;i<a->count;++i)if(!strcmp(a->classes[a->objects[i].type],"UIRuntimeUserDefinedRuntimeAttributesPlaceholder"))nib_runtime_attributes(a,i,selector);
    for(unsigned i=0;i<a->count;++i){struct NibObject *o=a->objects+i;if(!o->decoded || !o->object || !strcmp(a->classes[o->type],"UIProxyObject"))continue;Method awake=find_implementation(o->object,"awakeFromNib");if(awake)awake(o->object,"awakeFromNib",0,0,0,0);}
    result=sequence_copy(top,"copy");
    }
    active_guest_call_boundary=call.previous;nib_release(a);if(failed){sequence_destroy((void *)result);propagate_guest_failure();}return result;
}
static Word nib_data_at_path(Word path,const char *selector) { Word data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,path);if(!data)data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,append_path(path,selector,copy_string("runtime.nib")));return data; }
static Word nib_storyboard_data(struct StoryboardResource *board,Word name,const char *selector) {
    const char *file=string_bytes(board->path,selector),*slash=strrchr(file,'/');if(!slash)stop("Invalid storyboard resource path",selector);
    char *folder=strndup(file,(size_t)(slash-file));if(!folder)stop("Allocation failed",selector);Word path=append_path(copy_string(folder),selector,append_path_extension(name,selector,copy_string("nib")));free(folder);return nib_data_at_path(path,selector);
}
static Word nib_storyboard_controller(struct StoryboardResource *board,Word name,Word cls,const char *selector) {
    Word data=nib_storyboard_data(board,name,selector);if(!data)stop("Storyboard scene nib was not found",selector);Word resource=nib_resource_data(external_class("_OBJC_CLASS_$_UINib"),selector,data,board->bundle);
    Word objects=nib_instantiate((void *)resource,selector,0,0);struct ArrayView array=array_view(objects,selector);Word result=0;
    for(size_t i=0;i<array.count;++i){Word object=array_view_at(&array,i,selector);if(class_inherits(read_word(object),cls)){if(result)stop("Ambiguous storyboard scene controller",selector);result=object;}}
    if(!result)stop("Storyboard scene has no matching top-level controller",selector);metal_object_retain(result);metal_object_release(objects);return metal_object_autorelease(result);
}
static void controller_load_nib(Word object,const char *selector) {
    struct ViewState *state=view_state(object);Word resource;
    if(state->storyboard){struct StoryboardResource *board=(void *)state->storyboard;Word data=nib_storyboard_data(board,state->nib_name,selector);if(!data)stop("Controller view nib was not found",selector);resource=nib_resource_data(external_class("_OBJC_CLASS_$_UINib"),selector,data,board->bundle);}
    else resource=nib_resource_name(external_class("_OBJC_CLASS_$_UINib"),selector,state->nib_name,state->nib_bundle);
    Word objects=nib_instantiate((void *)resource,selector,object,0);
    if(!state->view){struct ArrayView array=array_view(objects,selector);for(size_t i=0;i<array.count;++i){Word item=array_view_at(&array,i,selector);if(class_inherits(read_word(item),external_class("_OBJC_CLASS_$_UIView"))){controller_set_view(object,"setView:",item);break;}}}
    metal_object_release(objects);if(!state->view)stop("Controller nib did not connect a view",selector);
}
static Word nib_coder_object(struct NibCoder *coder,const char *selector,Word key) { return nib_field_object(coder->archive,coder->index,string_bytes(key,selector)); }
static Word nib_coder_contains(struct NibCoder *coder,const char *selector,Word key) { return nib_field(coder->archive,coder->index,string_bytes(key,selector))!=NULL; }
static Word nib_coder_integer(struct NibCoder *coder,const char *selector,Word key) { struct NibValue *v=nib_field(coder->archive,coder->index,string_bytes(key,selector));return v ? v->type<6 ? (Word)v->integer : (Word)(int64_t)v->number : 0; }
static double nib_coder_double(struct NibCoder *coder,const char *selector,Word key) { return nib_number(coder->archive,coder->index,string_bytes(key,selector),0); }
static float nib_coder_float(struct NibCoder *coder,const char *selector,Word key) { return (float)nib_coder_double(coder,selector,key); }
static struct GuestRect nib_coder_rect(struct NibCoder *coder,const char *selector,Word key) { struct GuestRect value={0};nib_geometry(coder->archive,coder->index,string_bytes(key,selector),(double *)&value,4);return value; }
static struct GuestPoint nib_coder_point(struct NibCoder *coder,const char *selector,Word key) { struct GuestPoint value={0};nib_geometry(coder->archive,coder->index,string_bytes(key,selector),(double *)&value,2);return value; }
static void nib_awake_default(Word object,const char *selector) { /* NSObject's nib-awakening default has no additional work. */ }
static Word nib_coder_yes(void) { return 1; }
static Word nib_coder_no(void) { return 0; }
static Word nib_coder_classes(struct NibCoder *coder,const char *selector,Word classes,Word key) {
    struct NibValue *field=nib_field(coder->archive,coder->index,string_bytes(key,selector));struct ArrayView allowed=array_view(classes,selector);
    if(field && field->type==10){const char *name=coder->archive->classes[coder->archive->objects[field->integer].type];Word cls=class_from_name(name);int accepted=0;
        for(size_t i=0;i<allowed.count;++i)if(cls && class_inherits(cls,array_view_at(&allowed,i,selector))){accepted=1;break;}if(!accepted)stop("Disallowed archived class before initialization",name);}
    Word value=nib_value_object(coder->archive,field);if(!value)return 0;
    for(size_t i=0;i<allowed.count;++i)if(class_inherits(read_word(value),array_view_at(&allowed,i,selector)))return value;
    stop("Disallowed decoded class",selector);return 0;
}
static Word nib_coder_class(struct NibCoder *coder,const char *selector,Word cls,Word key) { Word classes=new_array(external_class("_OBJC_CLASS_$_NSArray"),selector,&cls,1);Word value=nib_coder_classes(coder,selector,classes,key);metal_object_release(classes);return value; }
static Word nib_coder_bytes(struct NibCoder *coder,const char *selector,Word key,size_t *length) { struct NibValue *v=nib_field(coder->archive,coder->index,string_bytes(key,selector));if(length)*length=v && v->type==8 ? v->length : 0;return v && v->type==8 ? (Word)v->bytes : 0; }
static Word nib_controller_initialize(Word object,const char *selector,struct NibCoder *coder) {
    if(!coder || coder->isa!=external_class("_OBJC_CLASS_$_I2ANibDecoder"))stop("Unsupported controller coder",selector);
    struct NibArchive *a=coder->archive;unsigned index=coder->index;struct ViewState *state=view_state(object);
    store_strong(&state->nib_bundle,a->bundle);Word nib=nib_field_object(a,index,"UINibName");if(nib)store_strong(&state->nib_name,nib);
    Word title=nib_field_object(a,index,"UITitle");if(title)controller_set_title(object,"setTitle:",title);
    state->modal_style=(long)nib_number(a,index,"UIModalPresentationStyle",0);state->transition_style=(long)nib_number(a,index,"UIModalTransitionStyle",0);
    Word view=nib_field_object(a,index,"UIView");if(view)controller_set_view(object,"setView:",view);
    Word children=nib_field_object(a,index,"UIChildViewControllers");if(!children)children=nib_field_object(a,index,"UIViewControllers");
    if(children){struct ArrayView values=array_view(children,selector);for(size_t i=0;i<values.count;++i){Word child=array_view_at(&values,i,selector);if(child && view_state(child)->parent!=object){Method add=find_implementation(object,"addChildViewController:");if(!add)stop("Controller containment unavailable",selector);add(object,"addChildViewController:",child,0,0,0);}}}
    Word navigation=nib_field_object(a,index,"UINavigationItem");if(navigation)store_strong(&state->navigation_item,navigation);return object;
}
static Word nib_gesture_initialize(Word object,const char *selector,struct NibCoder *coder) {
    if(!coder || coder->isa!=external_class("_OBJC_CLASS_$_I2ANibDecoder"))stop("Unsupported gesture coder",selector);
    struct GestureState *state=gesture_state(object);struct NibArchive *a=coder->archive;unsigned index=coder->index;
    state->enabled=nib_number(a,index,"UIEnabled",1)!=0;state->cancels=nib_number(a,index,"UICancelsTouchesInView",1)!=0;
    if(state->tap){state->taps=(unsigned)nib_number(a,index,"UINumberOfTapsRequired",1);state->minimum=state->maximum=(unsigned)nib_number(a,index,"UINumberOfTouchesRequired",1);}
    if(state->pan){state->minimum=(unsigned)nib_number(a,index,"UIMinimumNumberOfTouches",1);state->maximum=(unsigned)nib_number(a,index,"UIMaximumNumberOfTouches",I2A_TOUCH_LIMIT);}
    state->delays_began=nib_number(a,index,"UIDelaysTouchesBegan",0)!=0;state->delays_ended=nib_number(a,index,"UIDelaysTouchesEnded",1)!=0;
    if(state->long_press){state->duration=nib_number(a,index,"UIMinimumPressDuration",.5);state->movement=nib_number(a,index,"UIAllowableMovement",10);state->taps=(unsigned)nib_number(a,index,"UINumberOfTapsRequired",0);state->minimum=state->maximum=(unsigned)nib_number(a,index,"UINumberOfTouchesRequired",1);}
    if((!state->long_press && !state->taps) || !state->minimum || state->maximum>I2A_TOUCH_LIMIT || state->minimum>state->maximum || !isfinite(state->duration) || state->duration<0 || !isfinite(state->movement) || state->movement<0)stop("Invalid archived gesture settings",selector);
    return object;
}
static Method nib_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver)return NULL;if(!strcmp(receiver,"_OBJC_CLASS_$_UINib")){if(class_receiver){if(!strcmp(selector,"nibWithNibName:bundle:"))return (Method)nib_resource_name;if(!strcmp(selector,"nibWithData:bundle:"))return (Method)nib_resource_data;}else if(!strcmp(selector,"instantiateWithOwner:options:"))return (Method)nib_instantiate;}
    if(!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_I2ANibDecoder")){if(!strcmp(selector,"allowsKeyedCoding"))return (Method)nib_coder_yes;if(!strcmp(selector,"requiresSecureCoding"))return (Method)nib_coder_no;if(!strcmp(selector,"decodeObjectForKey:"))return (Method)nib_coder_object;if(!strcmp(selector,"containsValueForKey:"))return (Method)nib_coder_contains;
        if(!strcmp(selector,"decodeObjectOfClass:forKey:"))return (Method)nib_coder_class;if(!strcmp(selector,"decodeObjectOfClasses:forKey:"))return (Method)nib_coder_classes;if(!strcmp(selector,"decodeBytesForKey:returnedLength:"))return (Method)nib_coder_bytes;
        if(!strcmp(selector,"decodeIntegerForKey:") || !strcmp(selector,"decodeIntForKey:") || !strcmp(selector,"decodeInt32ForKey:") || !strcmp(selector,"decodeInt64ForKey:") || !strcmp(selector,"decodeBoolForKey:"))return (Method)nib_coder_integer;if(!strcmp(selector,"decodeDoubleForKey:"))return (Method)nib_coder_double;if(!strcmp(selector,"decodeFloatForKey:"))return (Method)nib_coder_float;if(!strcmp(selector,"decodeCGRectForKey:"))return (Method)nib_coder_rect;if(!strcmp(selector,"decodeCGPointForKey:") || !strcmp(selector,"decodeCGSizeForKey:"))return (Method)nib_coder_point;}
    if(!class_receiver && class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIView"))){if(!strcmp(selector,"initWithCoder:"))return (Method)nib_view_initialize;if(!strcmp(selector,"awakeFromNib"))return (Method)nib_awake_default;}
    if(!class_receiver && class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIViewController"))){if(!strcmp(selector,"initWithCoder:"))return (Method)nib_controller_initialize;if(!strcmp(selector,"awakeFromNib"))return (Method)nib_awake_default;}
    if(!class_receiver && class_inherits(read_word(object),external_class("_OBJC_CLASS_$_UIGestureRecognizer")) && !strcmp(selector,"initWithCoder:"))return (Method)nib_gesture_initialize;
    return NULL;
}
