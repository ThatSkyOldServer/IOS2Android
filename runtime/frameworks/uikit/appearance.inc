struct AppearanceText { Word state,attributes;struct AppearanceText *next; };
struct AppearanceImage { Word metrics,image;struct AppearanceImage *next; };
struct AppearanceProxy { Word isa,target,tint; unsigned has_tint;struct AppearanceText *text;struct AppearanceImage *images;Word shadow,indicator,transition_mask;unsigned has_shadow,has_indicator,has_transition_mask;struct AppearanceProxy *next; };
struct BarBackgroundState { struct AppearanceImage *images;Word shadow,indicator,transition_mask,title_attributes,background_view,shadow_view,background_value,shadow_value;double x,y,width,height;unsigned has_shadow,has_indicator,has_transition_mask,has_title_attributes,valid; };
static Word image_view_init(Word,const char *,Word);
static void image_view_set_image(Word,const char *,Word);
static struct AppearanceProxy *appearance_proxies;
static pthread_mutex_t appearance_mutex=PTHREAD_MUTEX_INITIALIZER;
static Word appearance_for_class(Word cls) {
    pthread_mutex_lock(&appearance_mutex);
    struct AppearanceProxy *proxy=appearance_proxies;
    while(proxy && proxy->target!=cls)proxy=proxy->next;
    if(!proxy){proxy=calloc(1,sizeof(*proxy));if(!proxy){pthread_mutex_unlock(&appearance_mutex);stop("Allocation failed","UIAppearance");}
        proxy->isa=external_class("_OBJC_CLASS_$_I2AAppearance");proxy->target=cls;proxy->next=appearance_proxies;appearance_proxies=proxy;}
    pthread_mutex_unlock(&appearance_mutex);return (Word)proxy;
}
static void appearance_set_tint(struct AppearanceProxy *proxy,const char *selector,Word color) {
    if(color && !class_inherits(read_word(color),external_class("_OBJC_CLASS_$_UIColor")))stop("Invalid tint color",selector);
    metal_object_retain(color);pthread_mutex_lock(&appearance_mutex);Word previous=proxy->tint;proxy->tint=color;proxy->has_tint=1;pthread_mutex_unlock(&appearance_mutex);metal_object_release(previous);
}
static void appearance_text_set(struct AppearanceText **head,const char *selector,Word attributes,Word state) {
    Word copied=ui_attributes_copy(attributes,selector);
    struct AppearanceText *entry=*head;while(entry && entry->state!=state)entry=entry->next;
    if(!entry){entry=calloc(1,sizeof(*entry));if(!entry){map_destroy((void *)copied);stop("Allocation failed",selector);}entry->state=state;entry->next=*head;*head=entry;}
    Word previous=entry->attributes;entry->attributes=copied;map_destroy((void *)previous);
}
static Word appearance_text_get(struct AppearanceText *head,Word state) {
    for(struct AppearanceText *entry=head;entry;entry=entry->next)if(entry->state==state)return entry->attributes;
    return 0;
}
static void appearance_set_title_attributes(struct AppearanceProxy *proxy,const char *selector,Word attributes,Word state) {
    if(!class_inherits(proxy->target,external_class("_OBJC_CLASS_$_UIBarItem")))stop("Unsupported appearance property",selector);
    appearance_text_set(&proxy->text,selector,attributes,state);
}
static Word appearance_title_attributes(Word cls,Word state) {
    for(unsigned depth=0;cls && depth<128;++depth){
        struct AppearanceProxy *proxy=appearance_proxies;while(proxy && proxy->target!=cls)proxy=proxy->next;
        Word attributes=proxy ? appearance_text_get(proxy->text,state) : 0;if(attributes)return attributes;
        cls=(in_image(cls) || dynamic_class(cls)) ? read_word(cls+8) : host_superclass(cls);
    }
    return 0;
}
static Word appearance_tint(Word cls) {
    pthread_mutex_lock(&appearance_mutex);Word result=0;
    for(unsigned depth=0;cls && depth<128;++depth){
        struct AppearanceProxy *proxy=appearance_proxies;while(proxy && proxy->target!=cls)proxy=proxy->next;
        if(proxy && proxy->has_tint){result=proxy->tint;break;}
        cls=(in_image(cls) || dynamic_class(cls)) ? read_word(cls+8) : host_superclass(cls);
    }
    pthread_mutex_unlock(&appearance_mutex);return result;
}
#include "bar_background.inc"
static Word view_tint(Word object) {
    for(unsigned depth=0;object && depth<128;++depth){struct ViewState *view=view_state(object);
        if(view->tint)return view->tint;
        Word color=appearance_tint(read_word(object));if(color)return color;
        object=view->parent;}
    return 0;
}
static void view_set_tint(Word object,const char *selector,Word color) {
    if(color && !class_inherits(read_word(color),external_class("_OBJC_CLASS_$_UIColor")))stop("Invalid tint color",selector);
    store_strong(&view_state(object)->tint,color);view_sync_subtree(object);
}
static Method appearance_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if(!receiver)return NULL;
    if(!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_I2AAppearance")){
        if(!strcmp(selector,"setTintColor:"))return (Method)appearance_set_tint;
        if(!strcmp(selector,"setTitleTextAttributes:forState:"))return (Method)appearance_set_title_attributes;
        if(!strcmp(selector,"setBackgroundImage:forBarMetrics:"))return (Method)appearance_set_bar_background;
        if(!strcmp(selector,"setShadowImage:"))return (Method)appearance_set_bar_shadow;
        if(!strcmp(selector,"setBackIndicatorImage:") || !strcmp(selector,"setBackIndicatorTransitionMaskImage:"))return (Method)appearance_set_bar_indicator;
        if(!strcmp(selector,"setTitleTextAttributes:"))return (Method)appearance_set_navigation_title;
        return NULL;
    }
    Word cls=class_receiver ? object : read_word(object);
    if(!class_receiver && bar_background_class(cls)){
        if(!strcmp(selector,"setBackgroundImage:forBarMetrics:"))return (Method)bar_set_background;
        if(!strcmp(selector,"backgroundImageForBarMetrics:"))return (Method)bar_get_background;
        if(!strcmp(selector,"setShadowImage:"))return (Method)bar_set_shadow;
        if(!strcmp(selector,"shadowImage"))return (Method)bar_get_shadow;
        if(!strcmp(selector,"setBackIndicatorImage:") || !strcmp(selector,"setBackIndicatorTransitionMaskImage:"))return (Method)bar_set_indicator;
        if(!strcmp(selector,"backIndicatorImage") || !strcmp(selector,"backIndicatorTransitionMaskImage"))return (Method)bar_get_indicator;
        if(!strcmp(selector,"setTitleTextAttributes:"))return (Method)bar_set_title_attributes;
        if(!strcmp(selector,"titleTextAttributes"))return (Method)bar_title_attributes_snapshot;
    }
    if(!class_inherits(cls,external_class("_OBJC_CLASS_$_UIView")) && !class_inherits(cls,external_class("_OBJC_CLASS_$_UIBarItem")))return NULL;
    if(class_receiver && !strcmp(selector,"appearance"))return (Method)appearance_for_class;
    if(!class_receiver && !class_inherits(cls,external_class("_OBJC_CLASS_$_UISearchBar")) && !class_inherits(cls,external_class("_OBJC_CLASS_$_UIToolbar"))){
        if(!strcmp(selector,"setTintColor:"))return (Method)view_set_tint;
        if(!strcmp(selector,"tintColor"))return (Method)view_tint;
    }
    return NULL;
}
