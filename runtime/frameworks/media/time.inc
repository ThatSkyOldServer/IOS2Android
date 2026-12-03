/* CoreMedia's public time layout is shared by the Darwin and Android ARM64 ABIs. */
struct MediaTime { int64_t value; int32_t scale; uint32_t flags; int64_t epoch; };
_Static_assert(sizeof(struct MediaTime)==24,"CMTime ABI");
enum { MEDIA_TIME_VALID=1,MEDIA_TIME_ROUNDED=2,MEDIA_TIME_POSITIVE=4,MEDIA_TIME_NEGATIVE=8,MEDIA_TIME_INDEFINITE=16 };
static struct MediaTime media_time_make(int64_t value,int32_t scale) {
    return scale>0 ? (struct MediaTime){value,scale,MEDIA_TIME_VALID,0} : (struct MediaTime){0};
}
static struct MediaTime media_time_seconds(double seconds,int32_t scale) {
    if (scale<=0 || isnan(seconds)) return (struct MediaTime){0};
    if (isinf(seconds)) return (struct MediaTime){0,0,MEDIA_TIME_VALID|(seconds<0 ? MEDIA_TIME_NEGATIVE : MEDIA_TIME_POSITIVE),0};
    long double scaled=(long double)seconds*scale;
    if (scaled>INT64_MAX || scaled<INT64_MIN) return (struct MediaTime){0};
    int64_t value=(int64_t)roundl(scaled);
    return (struct MediaTime){value,scale,MEDIA_TIME_VALID|(scaled!=value ? MEDIA_TIME_ROUNDED : 0),0};
}
static double media_time_double(struct MediaTime time) {
    if (!(time.flags&MEDIA_TIME_VALID) || (time.flags&MEDIA_TIME_INDEFINITE)) return NAN;
    if (time.flags&MEDIA_TIME_POSITIVE) return INFINITY;
    if (time.flags&MEDIA_TIME_NEGATIVE) return -INFINITY;
    return time.scale>0 ? (double)time.value/time.scale : NAN;
}
static int media_time_rank(struct MediaTime time) {
    if (!(time.flags&MEDIA_TIME_VALID)) return 4;
    if (time.flags&MEDIA_TIME_INDEFINITE) return 3;
    if (time.flags&MEDIA_TIME_POSITIVE) return 2;
    if (time.flags&MEDIA_TIME_NEGATIVE) return 0;
    return time.scale>0 ? 1 : 4;
}
static int32_t media_time_compare(struct MediaTime first,struct MediaTime second) {
    int a=media_time_rank(first),b=media_time_rank(second);
    if (a!=b) return a<b ? -1 : 1;
    if (a!=1) return 0;
    if (first.epoch!=second.epoch) return first.epoch<second.epoch ? -1 : 1;
    __int128 x=(__int128)first.value*second.scale,y=(__int128)second.value*first.scale;
    return x<y ? -1 : x>y;
}
static struct MediaTime media_time_subtract(struct MediaTime first,struct MediaTime second) {
    int a=media_time_rank(first),b=media_time_rank(second);
    if (a==4 || b==4 || first.epoch!=second.epoch) return (struct MediaTime){0};
    if (a==3 || b==3) return (struct MediaTime){0,0,MEDIA_TIME_VALID|MEDIA_TIME_INDEFINITE,0};
    if (a!=1 || b!=1) {
        if (a==b) return (struct MediaTime){0};
        return (struct MediaTime){0,0,MEDIA_TIME_VALID|((a==2 || b==0) ? MEDIA_TIME_POSITIVE : MEDIA_TIME_NEGATIVE),0};
    }
    uint32_t x=first.scale,y=second.scale;
    while(y){uint32_t remainder=x%y;x=y;y=remainder;}
    int64_t scale=(int64_t)first.scale/x*second.scale;
    if (scale>INT32_MAX) scale=first.scale>second.scale ? first.scale : second.scale;
    __int128 numerator=((__int128)first.value*second.scale-(__int128)second.value*first.scale)*scale;
    int64_t denominator=(int64_t)first.scale*second.scale;
    __int128 value=numerator/denominator;
    if (value>INT64_MAX || value<INT64_MIN) return (struct MediaTime){0};
    return (struct MediaTime){(int64_t)value,(int32_t)scale,MEDIA_TIME_VALID|((first.flags|second.flags)&MEDIA_TIME_ROUNDED)|(numerator%denominator ? MEDIA_TIME_ROUNDED : 0),0};
}
static Word media_time_export(const char *name) {
    if (!strcmp(name,"_CMTimeMake")) return (Word)media_time_make;
    if (!strcmp(name,"_CMTimeMakeWithSeconds")) return (Word)media_time_seconds;
    if (!strcmp(name,"_CMTimeGetSeconds")) return (Word)media_time_double;
    if (!strcmp(name,"_CMTimeCompare")) return (Word)media_time_compare;
    if (!strcmp(name,"_CMTimeSubtract")) return (Word)media_time_subtract;
    return 0;
}
