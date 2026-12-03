 
struct DisplayLink {
    Word isa,target;
    const char *selector;
    struct ScheduledWork *work;
    unsigned modes,paused,invalid,interval,counter,preferred,effective_interval;
    double timestamp,duration;
    double cadence_refresh,cadence_error;
    int64_t delivered_vsync_ns,pending_vsync_ns;
    unsigned pending_deferred,published_interval;
#if I2A_DEVELOPMENT
    unsigned diagnostic_ticks,diagnostic_busy,diagnostic_deferred,diagnostic_expired,diagnostic_short,diagnostic_delivered;
#endif
    struct DisplayLink *next;
};
static struct DisplayLink *display_links;
static void display_link_reset_cadence(struct DisplayLink *link) {
    link->counter=0;
    link->effective_interval=0;
    link->delivered_vsync_ns=0;
    link->cadence_error=0;
    link->pending_vsync_ns=0;link->pending_deferred=0;
    struct ScheduledWork *work=link->work;
    work->replay=0;
    if (work->scheduled && !work->running) {
        work->scheduled=0;++work->generation;work_update_locked(work);
    }
}
static double display_link_ratio(double refresh,unsigned preferred) {
    double ratio=fmax(1.0,refresh/preferred);
    double integer=floor(ratio+0.5);
    /* Keep compatible nominal modes such as 119.88 Hz / 60 Hz uniform. */
    return fabs(ratio/integer-1.0)<=0.002 ? integer : ratio;
}
static unsigned display_link_next_interval(double ratio,double *error) {
    double ticks=ratio+*error;
    unsigned interval=(unsigned)floor(ticks+0.5);
    *error=ticks-interval;
    return interval;
}
static double display_link_elapsed_ticks(const struct DisplayLink *link,int64_t nanos) {
    return link->delivered_vsync_ns ? (double)(nanos-link->delivered_vsync_ns)*link->cadence_refresh*1e-9 : 0;
}
/* Latch under scheduling_mutex before producers replace the pending tick. */
static int display_link_claim_locked(struct ScheduledWork *work) {
    struct DisplayLink *link=(void *)work->argument;
    int64_t nanos=link->pending_vsync_ns;
    unsigned deferred=link->pending_deferred;
    link->pending_vsync_ns=0;link->pending_deferred=0;
    if (!nanos || link->paused || link->invalid || !link->modes) return 0;
    if (deferred) {
        struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);
        int64_t now_ns=(int64_t)now.tv_sec*1000000000LL+now.tv_nsec;
        /* Drop pending ticks older than one physical refresh cycle. */
        if ((double)(now_ns-nanos)*link->cadence_refresh*1e-9>1.05) {
#if I2A_DEVELOPMENT
            ++link->diagnostic_expired;
#endif
            return 0;
        }
    }
    if (link->preferred) {
        double elapsed=display_link_elapsed_ticks(link,nanos);
        if (fabs(elapsed-link->effective_interval)>0.5) link->cadence_error=0;
        link->effective_interval=display_link_next_interval(display_link_ratio(link->cadence_refresh,link->preferred),&link->cadence_error);
    } else link->effective_interval=link->interval;
    link->published_interval=link->effective_interval;
    link->delivered_vsync_ns=nanos;
    link->timestamp=nanos*1e-9;link->duration=1.0/link->cadence_refresh;
#if I2A_DEVELOPMENT
    ++link->diagnostic_delivered;
    link->diagnostic_deferred+=deferred;
    link->diagnostic_short+=link->effective_interval==2;
#endif
    return 1;
}
/* Running work owns one replaceable pending sample. */
static int display_link_stage_locked(struct DisplayLink *link,int64_t nanos) {
    struct ScheduledWork *work=link->work;
    if (nanos<=link->delivered_vsync_ns || nanos<=link->pending_vsync_ns) return 0;
    double ratio=0;
    if (link->preferred) {
        ratio=display_link_ratio(link->cadence_refresh,link->preferred);
        if (link->effective_interval>1 && display_link_elapsed_ticks(link,nanos)<link->effective_interval-0.05) return 0;
    } else {
        if (++link->counter<link->interval) return 0;
        link->counter=0;
    }
    if (work->running || work->scheduled) {
#if I2A_DEVELOPMENT
        ++link->diagnostic_busy;
#endif
        /* For fractional divisors, allow a pending real tick immediately after the active callback. */
        if (!work->running || ratio==floor(ratio)) return 0;
        link->pending_vsync_ns=nanos;link->pending_deferred=1;
        work->replay=1;
        return 0;
    }
    link->pending_vsync_ns=nanos;link->pending_deferred=0;
    work->deadline=scheduling_now();work->valid=1;work->scheduled=1;work->done=0;++work->generation;
    work_update_locked(work);
    return 1;
}
static void display_links_changed(void) {
    int active=0,unrestricted=0;unsigned preferred=0;
    pthread_mutex_lock(&scheduling_mutex);
    for (struct DisplayLink *link=display_links;link;link=link->next)
        if (!link->invalid && !link->paused && link->modes && link->work->loop && !link->work->loop->failed) {
            active=1;if(!link->preferred)unrestricted=1;else if(link->preferred>preferred)preferred=link->preferred;
        }
    pthread_mutex_unlock(&scheduling_mutex);
    JNIEnv *env=attached_environment("CADisplayLink registration");
    jclass type=host_class_local(env);
    jmethodID configure=(*env)->GetMethodID(env,type,"setDisplayLinksActive","(ZF)V");
    host_call_void(env,configure,active ? JNI_TRUE : JNI_FALSE,(jfloat)(unrestricted ? 0 : preferred));
    (*env)->DeleteLocalRef(env,type);
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); stop("Android vsync registration failed","CADisplayLink"); }
}
static Word display_link_create(Word cls,const char *selector,Word target,const char *action) {
    if (!target || !action) stop("Invalid display callback",selector);
    struct DisplayLink *link=calloc(1,sizeof(*link));
    if (!link) stop("Allocation failed",selector);
    link->isa=external_class("_OBJC_CLASS_$_CADisplayLink"); link->target=target; link->selector=action; link->interval=1;
    link->work=work_create();
    link->work->target=target; link->work->selector=action; link->work->argument=(Word)link; link->work->external_source=1; link->work->display_source=1;
    work_publish(link->work);
    pthread_mutex_lock(&scheduling_mutex); link->next=display_links; display_links=link; pthread_mutex_unlock(&scheduling_mutex);
    return (Word)link;
}
static unsigned display_mode(Word mode,const char *selector) {
    if (!scheduling_mode(mode)) stop("Unsupported display runloop mode",selector);
    return !strcmp(string_bytes(mode,selector),"kCFRunLoopCommonModes") ? 2 : 1;
}
static void display_link_add(struct DisplayLink *link,const char *selector,Word loop,Word mode) {
    unsigned bits=display_mode(mode,selector);
    struct NativeLoop *native=native_loop(loop);
    pthread_mutex_lock(&scheduling_mutex);
    if (link->invalid || (link->work->loop && link->work->loop!=native)) {
        pthread_mutex_unlock(&scheduling_mutex); stop("Invalid display runloop registration",selector);
    }
    if (!link->modes) ++native->ports;
    link->work->loop=native; link->modes|=bits; link->work->valid=1;
    work_update_locked(link->work);loop_notify_locked(native);pthread_mutex_unlock(&scheduling_mutex);
    display_links_changed();
}
static void display_link_remove(struct DisplayLink *link,const char *selector,Word loop,Word mode) {
    unsigned bits=display_mode(mode,selector);
    pthread_mutex_lock(&scheduling_mutex);
    struct NativeLoop *previous=link->work->loop;
    if (link->work->loop && link->work->loop->object==loop && (link->modes&bits)) {
        link->modes&=~bits;
        if (!link->modes) {
            if (link->work->loop->ports) --link->work->loop->ports;
            link->work->scheduled=0; ++link->work->generation; link->work->loop=NULL;
            display_link_reset_cadence(link);
        }
    }
    work_update_locked(link->work);loop_notify_locked(previous);pthread_mutex_unlock(&scheduling_mutex);
    display_links_changed();
}
static void display_link_invalidate(struct DisplayLink *link) {
    pthread_mutex_lock(&scheduling_mutex);
    if (link->modes && link->work->loop && link->work->loop->ports) --link->work->loop->ports;
    link->modes=0; link->invalid=1; link->work->valid=0; link->work->scheduled=0; ++link->work->generation;
    display_link_reset_cadence(link);
    work_update_locked(link->work);loop_notify_locked(link->work->loop);pthread_mutex_unlock(&scheduling_mutex);
    display_links_changed();
}
static void display_link_pause(struct DisplayLink *link,const char *selector,unsigned char paused) {
    pthread_mutex_lock(&scheduling_mutex);
    link->paused=paused!=0; display_link_reset_cadence(link);
    if (paused) { link->work->scheduled=0; ++link->work->generation; }
    work_update_locked(link->work);pthread_mutex_unlock(&scheduling_mutex);display_links_changed();
}
static void display_link_rate(struct DisplayLink *link,const char *selector,Word value) {
    int preferred=!strcmp(selector,"setPreferredFramesPerSecond:");
    if ((!preferred && !value) || value>1000) stop("Invalid display rate",selector);
    pthread_mutex_lock(&scheduling_mutex);
    if (preferred) link->preferred=value; else { link->interval=value; link->preferred=0; }
    display_link_reset_cadence(link); pthread_mutex_unlock(&scheduling_mutex);
    if (render_diagnostics_requested) LOG("[DIAG-render] Display link rate: interval=%u preferred=%u",link->interval,link->preferred);
    display_links_changed();
}
static Word display_link_integer(struct DisplayLink *link,const char *selector) {
    pthread_mutex_lock(&scheduling_mutex);
    Word value=!strcmp(selector,"isPaused") ? link->paused : !strcmp(selector,"frameInterval") ? link->interval : link->preferred;
    pthread_mutex_unlock(&scheduling_mutex); return value;
}
static double display_link_time(struct DisplayLink *link,const char *selector) {
    pthread_mutex_lock(&scheduling_mutex);
    unsigned interval=link->published_interval ? link->published_interval : link->interval;
    double value=!strcmp(selector,"duration") ? link->duration : !strcmp(selector,"targetTimestamp") ? link->timestamp+link->duration*interval : link->timestamp;
    pthread_mutex_unlock(&scheduling_mutex); return value;
}
JNIEXPORT jstring JNICALL HOST_JNI(FrameScheduler_frame)(JNIEnv *env,jclass cls,jlong nanos,jdouble refresh) {
    if (!isfinite(refresh) || refresh<=0) return NULL;
    startup_stall_pulse();
    struct StartupStallScope stall=startup_stall_begin("Android vsync / scheduling mutex",0);
    may_unwind=1; snprintf(stage,sizeof(stage),"Android display source");
    int failed=setjmp(boundary);
    if (!failed) {
        pthread_mutex_lock(&scheduling_mutex);
        for (struct DisplayLink *link=display_links;link;link=link->next) {
            struct ScheduledWork *work=link->work;
            if (link->invalid || link->paused || !link->modes || !work->loop || work->loop->failed) continue;
            if (link->cadence_refresh!=refresh) {
                display_link_reset_cadence(link);
                link->cadence_refresh=refresh;
            }
            static unsigned logged;
            if (render_diagnostics_requested && __atomic_fetch_add(&logged,1,__ATOMIC_RELAXED)<3)
                LOG("[DIAG-render] Display source: refresh=%g preferred=%u legacyInterval=%u target=%s",refresh,link->preferred,link->interval,link->selector);
            int scheduled=display_link_stage_locked(link,nanos);
#if I2A_DEVELOPMENT
            if (render_diagnostics_requested && ++link->diagnostic_ticks%180==0) {
                LOG("[DIAG-render] Display cadence: target=%s sourceTicks=%u delivered=%u busyDue=%u usedDeferred=%u expired=%u nextTwoTicks=%u",
                    link->selector,link->diagnostic_ticks,link->diagnostic_delivered,link->diagnostic_busy,link->diagnostic_deferred,
                    link->diagnostic_expired,link->diagnostic_short);
            }
#endif
            if (scheduled && work->loop->object==(Word)&main_run_loop) {
                pthread_mutex_unlock(&scheduling_mutex);schedule_main_work(work);pthread_mutex_lock(&scheduling_mutex);
            }
        }
        pthread_mutex_unlock(&scheduling_mutex);
    }
    startup_stall_end(stall);may_unwind=0;
    return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
static Method display_link_method(Word object,const char *selector,const char *receiver,int class_receiver) {
    if (!receiver) return NULL;
    if ((!strcmp(receiver,"_OBJC_CLASS_$_CADisplayLink") && class_receiver) || (!strcmp(receiver,"_OBJC_CLASS_$_UIScreen") && !class_receiver))
        if (!strcmp(selector,"displayLinkWithTarget:selector:")) return (Method)display_link_create;
    if (class_receiver || strcmp(receiver,"_OBJC_CLASS_$_CADisplayLink")) return NULL;
    if (!strcmp(selector,"addToRunLoop:forMode:")) return (Method)display_link_add;
    if (!strcmp(selector,"removeFromRunLoop:forMode:")) return (Method)display_link_remove;
    if (!strcmp(selector,"invalidate")) return (Method)display_link_invalidate;
    if (!strcmp(selector,"setPaused:")) return (Method)display_link_pause;
    if (!strcmp(selector,"setFrameInterval:") || !strcmp(selector,"setPreferredFramesPerSecond:")) return (Method)display_link_rate;
    if (!strcmp(selector,"isPaused") || !strcmp(selector,"frameInterval") || !strcmp(selector,"preferredFramesPerSecond")) return (Method)display_link_integer;
    if (!strcmp(selector,"timestamp") || !strcmp(selector,"duration") || !strcmp(selector,"targetTimestamp")) return (Method)display_link_time;
    return NULL;
}
