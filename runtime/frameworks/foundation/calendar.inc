 

struct CalendarComponents { long values[15];Word calendar,timezone; };
static const char *const component_setters[]={"setYear:","setMonth:","setDay:","setHour:","setMinute:","setSecond:","setEra:","setWeekday:","setWeekdayOrdinal:","setQuarter:","setWeekOfMonth:","setWeekOfYear:","setYearForWeekOfYear:","setNanosecond:"};
static const char *const component_getters[]={"year","month","day","hour","minute","second","era","weekday","weekdayOrdinal","quarter","weekOfMonth","weekOfYear","yearForWeekOfYear","nanosecond"};
static const Word component_units[]={4,8,16,32,64,128,2,512,1024,2048,4096,8192,16384,32768};
static void date_components_destroy(Word object) {
    key_observers_remove_object(object);struct CalendarComponents *value=(void *)((struct HostObject *)object)->content[0];
    if(value){metal_object_release(value->calendar);metal_object_release(value->timezone);free(value);}free((void *)object);
}
static void calendar_object_destroy(Word object) {
    key_observers_remove_object(object);struct HostObject *calendar=(void *)object;
    for(size_t i=0;i<3;++i)metal_object_release(calendar->content[i]);free(calendar);
}
static void calendar_owned_set(Word *slot,Word value,int copy) {
    Word held=copy && value ? text_copy(value,"copy") : metal_object_retain(value),old=*slot;*slot=held;metal_object_release(old);
}

static struct CalendarComponents *date_components(struct HostObject *object) {
    if (!object->content[0]) {
        struct CalendarComponents *components=malloc(sizeof(*components));
        if (!components) stop("Allocation failed","NSDateComponents");
        memset(components,0,sizeof(*components));for(size_t i=0;i<COUNT(components->values);++i)components->values[i]=INT64_MAX;
        object->content[0]=(Word)components;
    }
    return (void *)object->content[0];
}

static void set_date_component(struct HostObject *self,const char *selector,long value) {
    long *components=date_components(self)->values;
    for (unsigned index=0;index<COUNT(component_setters);++index)
        if (!strcmp(component_setters[index],selector)) { components[index]=value; return; }
}

static Word get_date_component(struct HostObject *self,const char *selector) {
    long *components=date_components(self)->values;
    for (unsigned index=0;index<COUNT(component_getters);++index)
        if (!strcmp(component_getters[index],selector)) return components[index];
    return INT64_MAX;
}

static Word timezone_abbreviation(Word cls,const char *selector,Word abbreviation) {
    if (!abbreviation) return 0;
    JNIEnv *env=attached_environment(selector);
    struct TextView text=text_view(abbreviation,selector);
    jstring name=java_string(env,text,selector);
    free(text.owned);
    jclass type=host_class_local(env);
    jmethodID resolve=(*env)->GetMethodID(env,type,"resolveTimeZone","(Ljava/lang/String;)Ljava/lang/String;");
    jstring identifier=host_call_object(env,resolve,name);
    (*env)->DeleteLocalRef(env,name); (*env)->DeleteLocalRef(env,type);
    if (!identifier) return 0;
    Word resolved=string_from_java(env,identifier,selector);
    (*env)->DeleteLocalRef(env,identifier);
    struct HostObject *zone=calloc(1,sizeof(*zone));
    if (!zone) stop("Allocation failed",selector);
    zone->isa=cls; zone->content[0]=resolved; zone->content[2]=1;
    return (Word)zone;
}
static Word default_timezone(Word cls,const char *selector) { return timezone_abbreviation(cls,selector,system_text("timezone")); }
static Word timezone_fixed(Word cls,const char *selector,long seconds) {
    struct HostObject *zone=(void *)host_allocate(cls);
    zone->content[0]=copy_string("GMT"); zone->content[1]=(Word)seconds; zone->content[2]=2;
    return (Word)zone;
}
static Word timezone_name(struct HostObject *zone) { return zone->content[0]; }
static double scheduling_now(void);
static Word timezone_display_abbreviation_date(struct HostObject *zone,const char *selector,Word date) {
    double seconds=date ? date_seconds(date) : scheduling_now();
    JNIEnv *env=attached_environment(selector); jclass cls=host_class_local(env);
    jmethodID method=(*env)->GetMethodID(env,cls,"timezoneAbbreviation","(Ljava/lang/String;JI)Ljava/lang/String;");
    struct TextView text=text_view(zone->content[0],selector); jstring name=java_string(env,text,selector); free(text.owned);
    jstring abbreviation=host_call_object(env,method,name,(jlong)(seconds*1000),
        zone->content[2]==2 ? (jint)zone->content[1] : (jint)INT32_MIN);
    Word result=abbreviation ? string_from_java(env,abbreviation,selector) : 0;
    if (abbreviation) (*env)->DeleteLocalRef(env,abbreviation);
    (*env)->DeleteLocalRef(env,name); (*env)->DeleteLocalRef(env,cls); return result;
}
static Word timezone_display_abbreviation(struct HostObject *zone,const char *selector) {
    return timezone_display_abbreviation_date(zone,selector,0);
}

static Word calendar_init(struct HostObject *self,const char *selector,Word identifier) {
    const char *name=string_bytes(identifier,selector);
    if (strcmp(name,"gregorian") && strcmp(name,"iso8601")) stop("Unsupported calendar",name);
    calendar_owned_set(&self->content[0],identifier,1);
    return (Word)self;
}
static Word calendar_copy(struct HostObject *self) {
    struct HostObject *copy=(void *)host_allocate(self->isa); *copy=*self;
    for(size_t i=0;i<3;++i)copy->content[i]=metal_object_retain(self->content[i]);
    return (Word)copy;
}

static void calendar_timezone(struct HostObject *self,const char *selector,Word zone) { calendar_owned_set(&self->content[1],zone,0); }

static Word date_epoch(Word cls,const char *selector,double seconds) {
    struct HostObject *date=calloc(1,sizeof(*date));
    if (!date) stop("Allocation failed",selector);
    date->isa=cls;
    memcpy(date->content,&seconds,sizeof(seconds));
    return (Word)date;
}

static Word date_init(Word self) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME,&now);
    double seconds=now.tv_sec+now.tv_nsec*1e-9;
    memcpy(((struct HostObject *)self)->content,&seconds,sizeof(seconds));
    return self;
}

static Word calendar_date(struct HostObject *,const char *,struct HostObject *);

static Word date_compare(Word self,const char *selector,Word other) {
    if (!other) stop("Nil date comparison",selector);
    double first=date_seconds(self), second=date_seconds(other);
    return (Word)(intptr_t)(first<second ? -1 : first>second);
}

static double date_since_reference(Word self) { return date_seconds(self)-978307200; }

struct DateFormatter { Word isa,pattern,locale,timezone; unsigned behavior,lenient; Word calendar; };
_Static_assert(sizeof(struct DateFormatter)==48,"Date formatter allocation size");
static void date_formatter_destroy(Word object) {
    key_observers_remove_object(object);struct DateFormatter *self=(void *)object;
    metal_object_release(self->pattern);metal_object_release(self->locale);metal_object_release(self->timezone);metal_object_release(self->calendar);free(self);
}
static void date_formatter_calendar(struct DateFormatter *self,const char *selector,Word value) {
    if (value && read_word(value)!=external_class("_OBJC_CLASS_$_NSCalendar")) stop("Unsupported formatter calendar",selector);
    Word old=self->calendar;self->calendar=value ? calendar_copy((void *)value) : 0;metal_object_release(old);
}
static void date_formatter_pattern(struct DateFormatter *self,const char *selector,Word pattern) {
    calendar_owned_set(&self->pattern,pattern,1);
}
static Word date_formatter_get_pattern(struct DateFormatter *self) { return self->pattern ? self->pattern : copy_string(""); }
static void date_formatter_locale(struct DateFormatter *self,const char *selector,Word value) { calendar_owned_set(&self->locale,value,0); }
static Word date_formatter_get_locale(struct DateFormatter *self) { return self->locale ? self->locale : current_locale(external_class("_OBJC_CLASS_$_NSLocale")); }
static void date_formatter_timezone(struct DateFormatter *self,const char *selector,Word value) { calendar_owned_set(&self->timezone,value,0); }
static Word date_formatter_get_timezone(struct DateFormatter *self) {
    Word zone=self->timezone;
    if (!zone && self->calendar) zone=((struct HostObject *)self->calendar)->content[1];
    return zone ? zone : default_timezone(external_class("_OBJC_CLASS_$_NSTimeZone"),"defaultTimeZone");
}
static void date_formatter_behavior(struct DateFormatter *self,const char *selector,Word value) {
    if (value!=0 && value!=1040) stop("Unsupported date formatter behavior",selector);
    self->behavior=(unsigned)value;
}
static Word date_formatter_get_behavior(struct DateFormatter *self) { return self->behavior; }
static void date_formatter_lenient(struct DateFormatter *self,const char *selector,unsigned char value) { self->lenient=value!=0; }
static Word date_formatter_get_lenient(struct DateFormatter *self) { return self->lenient; }
static Word date_formatter_copy(struct DateFormatter *self) {
    struct DateFormatter *result=(void *)host_allocate(self->isa); *result=*self;
    result->pattern=metal_object_retain(self->pattern);result->locale=metal_object_retain(self->locale);result->timezone=metal_object_retain(self->timezone);
    if (self->calendar) result->calendar=calendar_copy((void *)self->calendar);
    return (Word)result;
}
static void date_java_check(JNIEnv *env,const char *selector) {
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); stop("Android date formatter failed",selector); }
}
static jclass date_java_class(JNIEnv *env,const char *name,const char *selector) {
    jclass type=(*env)->FindClass(env,name); date_java_check(env,selector);
    if (!type) stop("Android date formatter class unavailable",name);
    return type;
}
static jmethodID date_java_method(JNIEnv *env,jclass type,const char *name,const char *signature,int class_method,const char *selector) {
    jmethodID method=class_method ? (*env)->GetStaticMethodID(env,type,name,signature) : (*env)->GetMethodID(env,type,name,signature);
    date_java_check(env,selector);
    if (!method) stop("Android date formatter method unavailable",name);
    return method;
}
static jstring date_java_text(JNIEnv *env,Word value,const char *selector) {
    if (!value) return NULL;
    struct TextView text=text_view(value,selector);
    jstring result=java_string(env,text,selector); free(text.owned); date_java_check(env,selector); return result;
}
static jobject date_formatter_java(JNIEnv *env,struct DateFormatter *self,const char *selector) {
    jclass locale_type=date_java_class(env,"android/icu/util/ULocale",selector);
    Word identifier=self->locale ? ((struct HostObject *)self->locale)->content[0] : 0;
    jobject locale_value;
    if (identifier) {
        jmethodID create=date_java_method(env,locale_type,"createCanonical","(Ljava/lang/String;)Landroid/icu/util/ULocale;",1,selector);
        locale_value=(*env)->CallStaticObjectMethod(env,locale_type,create,date_java_text(env,identifier,selector));
    } else {
        jmethodID current=date_java_method(env,locale_type,"getDefault","()Landroid/icu/util/ULocale;",1,selector);
        locale_value=(*env)->CallStaticObjectMethod(env,locale_type,current);
    }
    date_java_check(env,selector);
    if (self->calendar) {
        struct HostObject *calendar=(void *)self->calendar;
        jmethodID keyword=date_java_method(env,locale_type,"setKeywordValue","(Ljava/lang/String;Ljava/lang/String;)Landroid/icu/util/ULocale;",0,selector);
        jstring key=(*env)->NewStringUTF(env,"calendar"),value=date_java_text(env,calendar->content[0],selector);
        jobject requested=(*env)->CallObjectMethod(env,locale_value,keyword,key,value); date_java_check(env,selector);
        (*env)->DeleteLocalRef(env,key); (*env)->DeleteLocalRef(env,value);
        (*env)->DeleteLocalRef(env,locale_value); locale_value=requested;
    }
    jclass type=date_java_class(env,"android/icu/text/SimpleDateFormat",selector);
    jmethodID create=date_java_method(env,type,"<init>","(Ljava/lang/String;Landroid/icu/util/ULocale;)V",0,selector);
    jstring pattern=self->pattern ? date_java_text(env,self->pattern,selector) : (*env)->NewStringUTF(env,"");
    jobject formatter=(*env)->NewObject(env,type,create,pattern,locale_value); date_java_check(env,selector);
    if (!formatter) stop("Allocation failed",selector);
    if(self->calendar && ((struct HostObject *)self->calendar)->content[3]){
        Word settings=((struct HostObject *)self->calendar)->content[3];
        jmethodID get_calendar=date_java_method(env,type,"getCalendar","()Landroid/icu/util/Calendar;",0,selector);
        jobject calendar=(*env)->CallObjectMethod(env,formatter,get_calendar);date_java_check(env,selector);
        jclass calendar_type=date_java_class(env,"android/icu/util/Calendar",selector);
        if(settings&255){jmethodID set=date_java_method(env,calendar_type,"setFirstDayOfWeek","(I)V",0,selector);(*env)->CallVoidMethod(env,calendar,set,(jint)(settings&255));date_java_check(env,selector);}
        if((settings>>8)&255){jmethodID set=date_java_method(env,calendar_type,"setMinimalDaysInFirstWeek","(I)V",0,selector);(*env)->CallVoidMethod(env,calendar,set,(jint)((settings>>8)&255));date_java_check(env,selector);}
    }
    jmethodID lenient=date_java_method(env,type,"setLenient","(Z)V",0,selector);
    (*env)->CallVoidMethod(env,formatter,lenient,(jboolean)self->lenient); date_java_check(env,selector);
    jclass zone_type=date_java_class(env,"android/icu/util/TimeZone",selector);
    struct HostObject *zone=(void *)self->timezone;
    if (!zone && self->calendar) zone=(void *)((struct HostObject *)self->calendar)->content[1];
    jobject zone_value;
    if (zone) {
        jmethodID resolve=date_java_method(env,zone_type,"getTimeZone","(Ljava/lang/String;)Landroid/icu/util/TimeZone;",1,selector);
        zone_value=(*env)->CallStaticObjectMethod(env,zone_type,resolve,date_java_text(env,zone->content[0],selector));
        date_java_check(env,selector);
        if (zone->content[2]==2) {
            int64_t offset=(int64_t)zone->content[1];
            if (offset<INT32_MIN/1000 || offset>INT32_MAX/1000) stop("Time zone offset out of range",selector);
            jmethodID set_offset=date_java_method(env,zone_type,"setRawOffset","(I)V",0,selector);
            (*env)->CallVoidMethod(env,zone_value,set_offset,(jint)(offset*1000)); date_java_check(env,selector);
        }
    } else {
        jmethodID current=date_java_method(env,zone_type,"getDefault","()Landroid/icu/util/TimeZone;",1,selector);
        zone_value=(*env)->CallStaticObjectMethod(env,zone_type,current); date_java_check(env,selector);
    }
    jmethodID set_zone=date_java_method(env,type,"setTimeZone","(Landroid/icu/util/TimeZone;)V",0,selector);
    (*env)->CallVoidMethod(env,formatter,set_zone,zone_value); date_java_check(env,selector);
    return formatter;
}
static Word date_formatter_string(struct DateFormatter *self,const char *selector,Word date) {
    if (!date) return 0;
    if (read_word(date)!=external_class("_OBJC_CLASS_$_NSDate")) {
        if (!strcmp(selector,"stringForObjectValue:")) return 0;
        stop("Expected NSDate",selector);
    }
    double milliseconds=date_seconds(date)*1000;
    if (!isfinite(milliseconds) || milliseconds<-9223372036854775808.0 || milliseconds>=9223372036854775808.0) return 0;
    JNIEnv *env=attached_environment(selector);
    if ((*env)->PushLocalFrame(env,24)<0) { (*env)->ExceptionClear(env); stop("Allocation failed",selector); }
    jobject formatter=date_formatter_java(env,self,selector);
    jclass date_type=date_java_class(env,"java/util/Date",selector);
    jmethodID create=date_java_method(env,date_type,"<init>","(J)V",0,selector);
    jobject value=(*env)->NewObject(env,date_type,create,(jlong)floor(milliseconds)); date_java_check(env,selector);
    jclass type=date_java_class(env,"android/icu/text/DateFormat",selector);
    jmethodID format=date_java_method(env,type,"format","(Ljava/util/Date;)Ljava/lang/String;",0,selector);
    jstring text=(*env)->CallObjectMethod(env,formatter,format,value); date_java_check(env,selector);
    Word result=text ? string_from_java(env,text,selector) : 0;
    (*env)->PopLocalFrame(env,NULL); return result;
}
static Word date_formatter_localized(Word cls,const char *selector,Word date,Word date_style,Word time_style) {
    if(!date)return 0;
    if(date_style>4 || time_style>4)stop("Invalid date formatter style",selector);
    if(read_word(date)!=external_class("_OBJC_CLASS_$_NSDate"))stop("Expected NSDate",selector);
    if(!date_style && !time_style)return copy_string("");
    double milliseconds=date_seconds(date)*1000;
    if(!isfinite(milliseconds) || milliseconds<-9223372036854775808.0 || milliseconds>=9223372036854775808.0)return 0;
    JNIEnv *env=attached_environment(selector);
    if((*env)->PushLocalFrame(env,12)<0){(*env)->ExceptionClear(env);stop("Allocation failed",selector);}
    jclass type=date_java_class(env,"android/icu/text/DateFormat",selector);
    jmethodID factory=date_java_method(env,type,"getDateTimeInstance","(II)Landroid/icu/text/DateFormat;",1,selector);
    /* Foundation styles 0..4 map to ICU -1, 3, 2, 1, 0. */
    jobject formatter=(*env)->CallStaticObjectMethod(env,type,factory,date_style ? (jint)(4-date_style) : -1,time_style ? (jint)(4-time_style) : -1);
    date_java_check(env,selector);
    jclass date_type=date_java_class(env,"java/util/Date",selector);
    jmethodID create=date_java_method(env,date_type,"<init>","(J)V",0,selector);
    jobject value=(*env)->NewObject(env,date_type,create,(jlong)floor(milliseconds));date_java_check(env,selector);
    jmethodID format=date_java_method(env,type,"format","(Ljava/util/Date;)Ljava/lang/String;",0,selector);
    jstring text=(*env)->CallObjectMethod(env,formatter,format,value);date_java_check(env,selector);
    Word result=text ? string_from_java(env,text,selector) : 0;
    (*env)->PopLocalFrame(env,NULL);return result;
}
static Word date_formatter_parse(struct DateFormatter *self,const char *selector,Word string) {
    if (!string) return 0;
    JNIEnv *env=attached_environment(selector);
    if ((*env)->PushLocalFrame(env,24)<0) { (*env)->ExceptionClear(env); stop("Allocation failed",selector); }
    jobject formatter=date_formatter_java(env,self,selector);
    jclass position_type=date_java_class(env,"java/text/ParsePosition",selector);
    jmethodID create=date_java_method(env,position_type,"<init>","(I)V",0,selector);
    jobject position=(*env)->NewObject(env,position_type,create,0); date_java_check(env,selector);
    jclass type=date_java_class(env,"android/icu/text/DateFormat",selector);
    jmethodID parse=date_java_method(env,type,"parse","(Ljava/lang/String;Ljava/text/ParsePosition;)Ljava/util/Date;",0,selector);
    jstring text=date_java_text(env,string,selector);
    jobject date=(*env)->CallObjectMethod(env,formatter,parse,text,position); date_java_check(env,selector);
    jmethodID get_index=date_java_method(env,position_type,"getIndex","()I",0,selector);
    jint consumed=(*env)->CallIntMethod(env,position,get_index); date_java_check(env,selector);
    Word result=0;
    if (date && consumed>0 && consumed==(*env)->GetStringLength(env,text)) {
        jclass date_type=date_java_class(env,"java/util/Date",selector);
        jmethodID get_time=date_java_method(env,date_type,"getTime","()J",0,selector);
        jlong milliseconds=(*env)->CallLongMethod(env,date,get_time); date_java_check(env,selector);
        result=date_epoch(external_class("_OBJC_CLASS_$_NSDate"),selector,(double)milliseconds/1000);
    }
    (*env)->PopLocalFrame(env,NULL); return result;
}

static int calendar_bridge(struct HostObject *calendar,const char *selector,int action,Word units,Word options,struct CalendarComponents *components,double start,double end,long *output,size_t capacity) {
    const Word supported=2|4|8|16|32|64|128|256|512|1024|2048|4096|8192|16384|32768|(1UL<<20)|(1UL<<21);
    if(units&~supported || options&~(Word)1)stop("Unsupported calendar units or options",selector);
    if(!calendar || calendar->isa!=external_class("_OBJC_CLASS_$_NSCalendar"))stop("Expected Gregorian or ISO calendar",selector);
    JNIEnv *env=attached_environment(selector);if((*env)->PushLocalFrame(env,12)<0){(*env)->ExceptionClear(env);stop("Allocation failed",selector);}
    struct HostObject *zone=(void *)((action==0 || action==4) && components && components->timezone ? components->timezone : calendar->content[1]);
    Word locale=calendar->content[2];
    jclass type=host_class_local(env);
    jmethodID method=date_java_method(env,type,"calendarOperation","(IJJ[JDDLjava/lang/String;Ljava/lang/String;ILjava/lang/String;II)[J",0,selector);
    jlongArray values=NULL;
    if(components){values=(*env)->NewLongArray(env,15);date_java_check(env,selector);(*env)->SetLongArrayRegion(env,values,0,15,(const jlong *)components->values);}
    jstring identifier=calendar->content[0] ? date_java_text(env,calendar->content[0],selector) : (*env)->NewStringUTF(env,"gregorian");
    jstring zone_name=zone ? date_java_text(env,zone->content[0],selector) : NULL;
    jstring locale_name=locale ? date_java_text(env,((struct HostObject *)locale)->content[0],selector) : NULL;
    jlongArray result=host_call_object(env,method,(jint)action,(jlong)units,(jlong)options,values,start,end,
        identifier,zone_name,zone && zone->content[2]==2 ? (jint)zone->content[1] : INT32_MIN,locale_name,
        (jint)(calendar->content[3]&255),(jint)((calendar->content[3]>>8)&255));
    int failed=(*env)->ExceptionCheck(env);if(failed)(*env)->ExceptionClear(env);
    int count=!failed && result ? (*env)->GetArrayLength(env,result) : 0;
    if(count>(int)capacity){(*env)->PopLocalFrame(env,NULL);stop("Invalid calendar bridge result",selector);}
    if(count)(*env)->GetLongArrayRegion(env,result,0,count,(jlong *)output);
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);failed=1;}
    (*env)->PopLocalFrame(env,NULL);if(failed)stop("Android calendar bridge failed",selector);return count;
}
static Word calendar_current(Word cls,const char *selector) {
    struct HostObject *calendar=(void *)host_allocate(cls);calendar_init(calendar,selector,copy_string("gregorian"));return metal_object_autorelease((Word)calendar);
}
static Word calendar_factory(Word cls,const char *selector,Word identifier) { return metal_object_autorelease(calendar_init((void *)host_allocate(cls),selector,identifier)); }
static Word calendar_property(struct HostObject *calendar,const char *selector) {
    if(!strcmp(selector,"calendarIdentifier"))return calendar->content[0] ? calendar->content[0] : copy_string("gregorian");
    if(!strcmp(selector,"timeZone"))return calendar->content[1] ? calendar->content[1] : default_timezone(external_class("_OBJC_CLASS_$_NSTimeZone"),selector);
    if(!strcmp(selector,"locale"))return calendar->content[2] ? calendar->content[2] : current_locale(external_class("_OBJC_CLASS_$_NSLocale"));
    long values[2];calendar_bridge(calendar,selector,5,0,0,NULL,0,0,values,2);return values[!strcmp(selector,"minimumDaysInFirstWeek")];
}
static void calendar_set_property(struct HostObject *calendar,const char *selector,Word value) {
    if(!strcmp(selector,"setLocale:")){calendar_owned_set(&calendar->content[2],value,0);return;}
    if(value<1 || value>7)stop("Calendar week setting out of range",selector);
    unsigned shift=!strcmp(selector,"setFirstWeekday:") ? 0 : 8;
    calendar->content[3]=(calendar->content[3]&~((Word)255<<shift))|(value<<shift);
}
static Word calendar_date(struct HostObject *calendar,const char *selector,struct HostObject *object) {
    if(!object)return 0;long instant[2];
    if(calendar_bridge(calendar,selector,0,0,0,date_components(object),0,0,instant,2)!=2)return 0;
    return date_epoch(external_class("_OBJC_CLASS_$_NSDate"),selector,(double)instant[0]+instant[1]*1e-9);
}
static Word calendar_extract(struct HostObject *calendar,const char *selector,Word units,Word date) {
    if(!date)return 0;long values[15];if(calendar_bridge(calendar,selector,1,units,0,NULL,date_seconds(date),0,values,15)!=15)return 0;
    Word object=host_allocate(external_class("_OBJC_CLASS_$_NSDateComponents"));struct CalendarComponents *components=date_components((void *)object);memcpy(components->values,values,sizeof(values));
    if(units&(1UL<<20))components->calendar=calendar_copy(calendar);
    if(units&(1UL<<21))components->timezone=metal_object_retain(calendar_property(calendar,"timeZone"));
    return metal_object_autorelease(object);
}
static Word calendar_add(struct HostObject *calendar,const char *selector,struct HostObject *object,Word date,Word options) {
    if(!object || !date)return 0;long instant[2];
    if(calendar_bridge(calendar,selector,2,0,options,date_components(object),date_seconds(date),0,instant,2)!=2)return 0;
    return date_epoch(external_class("_OBJC_CLASS_$_NSDate"),selector,(double)instant[0]+instant[1]*1e-9);
}
static Word calendar_difference(struct HostObject *calendar,const char *selector,Word units,Word start,Word end,Word options) {
    if(!start || !end)return 0;if(options)stop("Unsupported calendar difference options",selector);
    long values[15];if(calendar_bridge(calendar,selector,3,units,options,NULL,date_seconds(start),date_seconds(end),values,15)!=15)return 0;
    Word object=host_allocate(external_class("_OBJC_CLASS_$_NSDateComponents"));memcpy(date_components((void *)object)->values,values,sizeof(values));return metal_object_autorelease(object);
}
static int component_index(Word unit,const char *selector) {
    if(unit==256)return 11;
    for(size_t i=0;i<COUNT(component_units);++i)if(component_units[i]==unit)return (int)i;
    stop("Expected single calendar component",selector);return -1;
}
static Word calendar_component(struct HostObject *calendar,const char *selector,Word unit,Word date) {
    int index=component_index(unit,selector);long values[15];
    if(!date || calendar_bridge(calendar,selector,1,unit,0,NULL,date_seconds(date),0,values,15)!=15)return INT64_MAX;return values[index];
}
static Word components_copy(struct HostObject *object) {
    Word copy=host_allocate(object->isa);struct CalendarComponents *source=date_components(object),*destination=date_components((void *)copy);*destination=*source;
    destination->calendar=source->calendar ? calendar_copy((void *)source->calendar) : 0;destination->timezone=metal_object_retain(source->timezone);return copy;
}
static void components_set_object(struct HostObject *object,const char *selector,Word value) {
    struct CalendarComponents *components=date_components(object);
    if(!strcmp(selector,"setCalendar:")) {Word old=components->calendar;components->calendar=value ? calendar_copy((void *)value) : 0;metal_object_release(old);}
    else calendar_owned_set(&components->timezone,value,0);
}
static Word components_object(struct HostObject *object,const char *selector) {
    struct CalendarComponents *components=date_components(object);
    if(!strcmp(selector,"calendar"))return components->calendar;
    if(!strcmp(selector,"timeZone"))return components->timezone;
    if(!strcmp(selector,"isLeapMonth"))return components->values[14]!=INT64_MAX && components->values[14]!=0;
    if(!components->calendar)return 0;
    if(!strcmp(selector,"date"))return calendar_date((void *)components->calendar,selector,object);
    long result=0;calendar_bridge((void *)components->calendar,selector,4,0,0,components,0,0,&result,1);return result;
}
static Word components_valid(struct HostObject *object,const char *selector,struct HostObject *calendar) {
    long result=0;calendar_bridge(calendar,selector,4,0,0,date_components(object),0,0,&result,1);return result;
}
static void components_set_value(struct HostObject *object,const char *selector,long value,Word unit) { date_components(object)->values[component_index(unit,selector)]=value; }
static Word components_value(struct HostObject *object,const char *selector,Word unit) { return date_components(object)->values[component_index(unit,selector)]; }
static void components_set_leap(struct HostObject *object,const char *selector,unsigned char value) { date_components(object)->values[14]=value!=0; }
static Word components_week(struct HostObject *object) { return date_components(object)->values[11]; }
static void components_set_week(struct HostObject *object,const char *selector,long value) { date_components(object)->values[11]=value; }
static Word formatter_get_calendar(struct DateFormatter *formatter,const char *selector) {
    if(!formatter->calendar){Word current=calendar_current(external_class("_OBJC_CLASS_$_NSCalendar"),selector);formatter->calendar=metal_object_retain(current);}return formatter->calendar;
}
static Method calendar_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver) return NULL;
    if(class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_NSDateFormatter") && !strcmp(selector,"localizedStringFromDate:dateStyle:timeStyle:"))return (Method)date_formatter_localized;
    if (!class_receiver && !strcmp(receiver,"_OBJC_CLASS_$_NSDateFormatter")) {
        if (!strcmp(selector,"setDateFormat:")) return (Method)date_formatter_pattern;
        if (!strcmp(selector,"dateFormat")) return (Method)date_formatter_get_pattern;
        if (!strcmp(selector,"setLocale:")) return (Method)date_formatter_locale;
        if (!strcmp(selector,"setCalendar:")) return (Method)date_formatter_calendar;
        if (!strcmp(selector,"calendar")) return (Method)formatter_get_calendar;
        if (!strcmp(selector,"locale")) return (Method)date_formatter_get_locale;
        if (!strcmp(selector,"setTimeZone:")) return (Method)date_formatter_timezone;
        if (!strcmp(selector,"timeZone")) return (Method)date_formatter_get_timezone;
        if (!strcmp(selector,"setFormatterBehavior:")) return (Method)date_formatter_behavior;
        if (!strcmp(selector,"formatterBehavior")) return (Method)date_formatter_get_behavior;
        if (!strcmp(selector,"setLenient:")) return (Method)date_formatter_lenient;
        if (!strcmp(selector,"isLenient")) return (Method)date_formatter_get_lenient;
        if (!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:")) return (Method)date_formatter_copy;
        if (!strcmp(selector,"stringFromDate:") || !strcmp(selector,"stringForObjectValue:")) return (Method)date_formatter_string;
        if (!strcmp(selector,"dateFromString:")) return (Method)date_formatter_parse;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSDateComponents") && !class_receiver) {
        if(!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:"))return (Method)components_copy;
        if(!strcmp(selector,"setCalendar:") || !strcmp(selector,"setTimeZone:"))return (Method)components_set_object;
        if(!strcmp(selector,"calendar") || !strcmp(selector,"timeZone") || !strcmp(selector,"date") || !strcmp(selector,"isValidDate") || !strcmp(selector,"isLeapMonth"))return (Method)components_object;
        if(!strcmp(selector,"isValidDateInCalendar:"))return (Method)components_valid;
        if(!strcmp(selector,"setValue:forComponent:"))return (Method)components_set_value;
        if(!strcmp(selector,"valueForComponent:"))return (Method)components_value;
        if(!strcmp(selector,"setLeapMonth:"))return (Method)components_set_leap;
        if(!strcmp(selector,"week"))return (Method)components_week;
        if(!strcmp(selector,"setWeek:"))return (Method)components_set_week;
        for (unsigned index=0;index<COUNT(component_setters);++index) {
            if (!strcmp(selector,component_setters[index])) return (Method)set_date_component;
            if (!strcmp(selector,component_getters[index])) return (Method)get_date_component;
        }
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSTimeZone")) {
        if (class_receiver && (!strcmp(selector,"timeZoneWithAbbreviation:") || !strcmp(selector,"timeZoneWithName:"))) return (Method)timezone_abbreviation;
        if (class_receiver && (!strcmp(selector,"defaultTimeZone") || !strcmp(selector,"systemTimeZone") || !strcmp(selector,"localTimeZone"))) return (Method)default_timezone;
        if (class_receiver && !strcmp(selector,"timeZoneForSecondsFromGMT:")) return (Method)timezone_fixed;
        if (!class_receiver && !strcmp(selector,"name")) return (Method)timezone_name;
        if (!class_receiver && !strcmp(selector,"abbreviation")) return (Method)timezone_display_abbreviation;
        if (!class_receiver && !strcmp(selector,"abbreviationForDate:")) return (Method)timezone_display_abbreviation_date;
        if (!class_receiver && !strcmp(selector,"copy")) return (Method)identity;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSCalendar")) {
        if(class_receiver){
            if(!strcmp(selector,"currentCalendar"))return (Method)calendar_current;
            if(!strcmp(selector,"calendarWithIdentifier:"))return (Method)calendar_factory;
            return NULL;
        }
        if (!strcmp(selector,"initWithCalendarIdentifier:")) return (Method)calendar_init;
        if (!strcmp(selector,"copy") || !strcmp(selector,"copyWithZone:")) return (Method)calendar_copy;
        if (!strcmp(selector,"setTimeZone:")) return (Method)calendar_timezone;
        if (!strcmp(selector,"dateFromComponents:")) return (Method)calendar_date;
        if (!strcmp(selector,"calendarIdentifier") || !strcmp(selector,"locale") || !strcmp(selector,"timeZone") || !strcmp(selector,"firstWeekday") || !strcmp(selector,"minimumDaysInFirstWeek"))return (Method)calendar_property;
        if (!strcmp(selector,"setLocale:") || !strcmp(selector,"setFirstWeekday:") || !strcmp(selector,"setMinimumDaysInFirstWeek:"))return (Method)calendar_set_property;
        if (!strcmp(selector,"components:fromDate:"))return (Method)calendar_extract;
        if (!strcmp(selector,"component:fromDate:"))return (Method)calendar_component;
        if (!strcmp(selector,"dateByAddingComponents:toDate:options:"))return (Method)calendar_add;
        if (!strcmp(selector,"components:fromDate:toDate:options:"))return (Method)calendar_difference;
    }
    if (!strcmp(receiver,"_OBJC_CLASS_$_NSDate")) {
        if (class_receiver && !strcmp(selector,"dateWithTimeIntervalSince1970:")) return (Method)date_epoch;
        if (!class_receiver && !strcmp(selector,"init")) return (Method)date_init;
        if (!class_receiver && !strcmp(selector,"compare:")) return (Method)date_compare;
        if (!class_receiver && !strcmp(selector,"copy")) return (Method)identity;
        if (!class_receiver && !strcmp(selector,"timeIntervalSinceReferenceDate")) return (Method)date_since_reference;
    }
    return NULL;
}
