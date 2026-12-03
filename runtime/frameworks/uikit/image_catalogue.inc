struct ImageCatalogue { Word bundle;plist_t rows;struct ImageCatalogue *next; };
static struct ImageCatalogue *image_catalogues;
static pthread_mutex_t image_catalogue_mutex=PTHREAD_MUTEX_INITIALIZER;
static unsigned image_catalogue_key(plist_t keys,const char *name) { uint64_t value=0;plist_t node=plist_dict_get_item(keys,name);if(node)plist_get_uint_val(node,&value);return (unsigned)value; }
static int image_catalogue_appearance(plist_t row,Word traits) {
    unsigned appearance=image_catalogue_key(plist_dict_get_item(row,"key"),"7");if(!appearance)return 0;
    const char *name=plist_get_string_ptr(plist_dict_get_item(row,"appearance"),NULL);if(!name)return -1;unsigned style=(unsigned)((struct HostObject *)traits)->content[0],contrast=(unsigned)((((struct HostObject *)traits)->content[2]>>24)&15);
    if(!strcmp(name,"UIAppearanceDark"))return style==2 ? 1 : -1;
    if(!strcmp(name,"UIAppearanceLight"))return style==1 ? 1 : -1;
    if(!strcmp(name,"UIAppearanceHighContrast"))return contrast==2 ? 2 : -1;
    if(!strcmp(name,"UIAppearanceDarkHighContrast"))return style==2 && contrast==2 ? 3 : -1;
    if(!strcmp(name,"UIAppearanceLightHighContrast"))return style==1 && contrast==2 ? 3 : -1;return -1;
}
static void image_catalogue_stem(const char *name,char *output,size_t capacity) {
    size_t n=strlen(name);const char *dot=strrchr(name,'.');if(dot && !strchr(dot,'/'))n=(size_t)(dot-name);
    const char *device=memchr(name,'~',n);if(device)n=(size_t)(device-name);const char *density=memchr(name,'@',n);if(density)n=(size_t)(density-name);
    if(n>=capacity)stop("Image catalogue name too long","UIImage");memcpy(output,name,n);output[n]=0;
}
static Word ui_image_catalogue(Word cls,const char *selector,Word name,Word source,Word traits) {
    if(!source)source=(Word)&bundle;if(!traits)traits=traits_current(external_class("_OBJC_CLASS_$_UITraitCollection"),selector);
    pthread_mutex_lock(&image_catalogue_mutex);struct ImageCatalogue *entry=image_catalogues;while(entry && entry->bundle!=source)entry=entry->next;pthread_mutex_unlock(&image_catalogue_mutex);
    if(!entry){Word path=bundle_resource(source,selector,copy_string(".i2a/catalogue.json"),0);plist_t rows=NULL;
        if(path){Word data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,path);if(data){struct DataView view=data_view(data,selector);if(view.length>UINT32_MAX || plist_from_json((const char *)view.bytes,(uint32_t)view.length,&rows)!=PLIST_ERR_SUCCESS || plist_get_node_type(rows)!=PLIST_ARRAY){if(rows)plist_free(rows);stop("Invalid image catalogue metadata",selector);}}}
        struct ImageCatalogue *fresh=calloc(1,sizeof(*fresh));if(!fresh){if(rows)plist_free(rows);stop("Allocation failed",selector);}fresh->bundle=metal_object_retain(source);fresh->rows=rows;
        pthread_mutex_lock(&image_catalogue_mutex);entry=image_catalogues;while(entry && entry->bundle!=source)entry=entry->next;if(!entry){entry=fresh;fresh=NULL;entry->next=image_catalogues;image_catalogues=entry;}pthread_mutex_unlock(&image_catalogue_mutex);
        if(fresh){metal_object_release(fresh->bundle);if(fresh->rows)plist_free(fresh->rows);free(fresh);}
    }
    if(!entry->rows)return 0;
    const char *requested=string_bytes(name,selector);char stem[PATH_MAX];image_catalogue_stem(requested,stem,sizeof(stem));
    unsigned idiom=(unsigned)((((struct HostObject *)traits)->content[2]&15));unsigned horizontal=(unsigned)((((struct HostObject *)traits)->content[2]>>4)&15),vertical=(unsigned)((((struct HostObject *)traits)->content[2]>>8)&15);
    unsigned gamut=(unsigned)((((struct HostObject *)traits)->content[2]>>12)&15);if(gamut) --gamut;
    unsigned preferred=(unsigned)fmax(1,round(traits_scale(traits)));plist_t best=NULL;double best_score=-INFINITY;
    for(uint32_t i=0;i<plist_array_get_size(entry->rows);++i){plist_t row=plist_array_get_item(entry->rows,i),keys=plist_dict_get_item(row,"key");const char *filename=plist_get_string_ptr(plist_dict_get_item(row,"name"),NULL);if(!filename)continue;
        char candidate[PATH_MAX];image_catalogue_stem(filename,candidate,sizeof(candidate));if(strcmp(candidate,stem))continue;
        if((strchr(requested,'@') || strchr(requested,'~')) && strcmp(requested,filename))continue;
        unsigned device=image_catalogue_key(keys,"15"),h=image_catalogue_key(keys,"20"),v=image_catalogue_key(keys,"21"),g=image_catalogue_key(keys,"24"),scale=image_catalogue_key(keys,"12");
        int appearance=image_catalogue_appearance(row,traits);if(appearance<0 || (device && device!=idiom) || (h && h!=horizontal) || (v && v!=vertical) || (g && g!=gamut) || image_catalogue_key(keys,"5"))continue;
        /* Opaque nonneutral state/direction/subtype keys cannot be guessed. */
        if(image_catalogue_key(keys,"4") || image_catalogue_key(keys,"6") || image_catalogue_key(keys,"10") || image_catalogue_key(keys,"14") || image_catalogue_key(keys,"16"))continue;
        double score=appearance*10000+(device ? 1000 : 0)+(h ? 100 : 0)+(v ? 100 : 0)+(g ? 10 : 0)-fabs((double)(scale ? scale : 1)-preferred)+(scale>=preferred ? .1 : 0);
        if(score>best_score){best=row;best_score=score;}
    }
    if(!best)return 0;const char *path=plist_get_string_ptr(plist_dict_get_item(best,"path"),NULL);if(!path)return 0;
    Word file=bundle_resource(source,selector,copy_string(path),0);if(!file)return 0;Word data=data_from_file(external_class("_OBJC_CLASS_$_NSData"),selector,file);Word image=data ? image_from_data(cls,selector,(void *)data) : 0;
    if(image){unsigned scale=image_catalogue_key(plist_dict_get_item(best,"key"),"12");named_image_state(image)->scale=scale ? scale : 1;}return image;
}
