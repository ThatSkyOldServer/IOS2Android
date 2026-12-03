/* Opt-in sampling must not take renderer or runloop locks. */
#ifndef I2A_STARTUP_STALL_DIAGNOSTICS
#define I2A_STARTUP_STALL_DIAGNOSTICS 0
#endif
#if I2A_STARTUP_STALL_DIAGNOSTICS
struct StartupStallThread {
    int tid; const char *phase; Word detail; uint64_t since,pulse;
    unsigned request,ready; size_t size; char stack[16384];
};
struct StartupStallScope { struct StartupStallThread *thread; const char *phase; Word detail; uint64_t since; };
static struct StartupStallThread startup_stall_threads[48];
static _Thread_local struct StartupStallThread *startup_stall_thread;
static int startup_stall_enabled,startup_stall_fd=-1,startup_stall_signal_number;
static JavaVM *startup_stall_vm;
static jobject startup_stall_main_thread;
static uint64_t startup_stall_clock(void) {
    struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);return (uint64_t)now.tv_sec*1000000000ULL+now.tv_nsec;
}
static struct StartupStallThread *startup_stall_register(void) {
    if(startup_stall_thread)return startup_stall_thread;
    int tid=gettid();
    for(unsigned i=0;i<COUNT(startup_stall_threads);++i) {
        struct StartupStallThread *thread=&startup_stall_threads[i];int expected=0;
        if(__atomic_compare_exchange_n(&thread->tid,&expected,tid,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED)) {
            startup_stall_thread=thread;return thread;
        }
    }
    return NULL;
}
static struct StartupStallScope startup_stall_begin(const char *phase,Word detail) {
    struct StartupStallScope saved={0};if(!__atomic_load_n(&startup_stall_enabled,__ATOMIC_RELAXED))return saved;
    struct StartupStallThread *thread=startup_stall_register();if(!thread)return saved;
    saved=(struct StartupStallScope){thread,__atomic_load_n(&thread->phase,__ATOMIC_RELAXED),
        __atomic_load_n(&thread->detail,__ATOMIC_RELAXED),__atomic_load_n(&thread->since,__ATOMIC_RELAXED)};
    __atomic_store_n(&thread->detail,detail,__ATOMIC_RELAXED);
    __atomic_store_n(&thread->since,startup_stall_clock(),__ATOMIC_RELAXED);
    __atomic_store_n(&thread->phase,phase,__ATOMIC_RELEASE);return saved;
}
static void startup_stall_end(struct StartupStallScope saved) {
    if(!saved.thread)return;
    __atomic_store_n(&saved.thread->detail,saved.detail,__ATOMIC_RELAXED);
    __atomic_store_n(&saved.thread->since,saved.since,__ATOMIC_RELAXED);
    __atomic_store_n(&saved.thread->phase,saved.phase,__ATOMIC_RELEASE);
}
static void startup_stall_pulse(void) {
    if(!__atomic_load_n(&startup_stall_enabled,__ATOMIC_RELAXED))return;
    struct StartupStallThread *thread=startup_stall_register();if(thread)__atomic_store_n(&thread->pulse,startup_stall_clock(),__ATOMIC_RELEASE);
}
static void startup_stall_capture(int number,siginfo_t *info,void *context) {
    int saved_errno=errno;
    struct StartupStallThread *thread=startup_stall_thread;
    if(thread && info && info->si_pid==getpid() && context) {
        unsigned request=__atomic_load_n(&thread->request,__ATOMIC_ACQUIRE);
        if(request && request!=__atomic_load_n(&thread->ready,__ATOMIC_RELAXED)) {
            struct CrashOutput output={.bytes=thread->stack,.capacity=sizeof(thread->stack)};ucontext_t *state=context;
            crash_walk(&output,state->uc_mcontext.pc,state->uc_mcontext.regs[30],state->uc_mcontext.regs[29],state->uc_mcontext.sp);
            thread->size=output.size;__atomic_store_n(&thread->ready,request,__ATOMIC_RELEASE);
        }
    }
    errno=saved_errno;
}
static void startup_stall_line(const char *format,...) {
    char line[2048];va_list args;va_start(args,format);int size=vsnprintf(line,sizeof(line),format,args);va_end(args);
    if(size<0)return;size_t length=(size_t)size<sizeof(line) ? (size_t)size : sizeof(line)-1;
    crash_write_bytes(startup_stall_fd,line,length);__android_log_write(ANDROID_LOG_WARN,"I2AStall",line);
}
static void startup_stall_proc(int tid,const char *entry) {
    char path[96],bytes[768];snprintf(path,sizeof(path),"/proc/self/task/%d/%s",tid,entry);int fd=open(path,O_RDONLY|O_CLOEXEC);
    if(fd<0)return;ssize_t count=read(fd,bytes,sizeof(bytes)-1);close(fd);
    if(count>0){bytes[count]=0;startup_stall_line("tid=%d %s=%s\n",tid,entry,bytes);}
}
static void startup_stall_java(JNIEnv *env) {
    if(!env || !startup_stall_main_thread)return;
    if((*env)->PushLocalFrame(env,80)<0){(*env)->ExceptionClear(env);return;}
    jclass cls=(*env)->GetObjectClass(env,startup_stall_main_thread);
    jmethodID trace=(*env)->GetMethodID(env,cls,"getStackTrace","()[Ljava/lang/StackTraceElement;");
    jobjectArray frames=trace ? (*env)->CallObjectMethod(env,startup_stall_main_thread,trace) : NULL;
    if(!(*env)->ExceptionCheck(env) && frames) {
        jsize count=(*env)->GetArrayLength(env,frames);if(count>64)count=64;
        startup_stall_line("Android main Java stack (%d frames):\n",count);
        for(jsize i=0;i<count;++i){jobject frame=(*env)->GetObjectArrayElement(env,frames,i);jclass type=(*env)->GetObjectClass(env,frame);
            jmethodID string=(*env)->GetMethodID(env,type,"toString","()Ljava/lang/String;");jstring value=(*env)->CallObjectMethod(env,frame,string);
            if((*env)->ExceptionCheck(env))break;
            const char *text=value ? (*env)->GetStringUTFChars(env,value,NULL) : NULL;
            if(text){startup_stall_line("  java #%d %s\n",i,text);(*env)->ReleaseStringUTFChars(env,value,text);}
            if(value)(*env)->DeleteLocalRef(env,value);(*env)->DeleteLocalRef(env,type);(*env)->DeleteLocalRef(env,frame);
        }
    }
    if((*env)->ExceptionCheck(env))(*env)->ExceptionClear(env);(*env)->PopLocalFrame(env,NULL);
}
static void *startup_stall_observe(void *unused) {
    JNIEnv *env=NULL;(*startup_stall_vm)->AttachCurrentThreadAsDaemon(startup_stall_vm,&env,NULL);
    uint64_t started=startup_stall_clock(),next=0;unsigned sequence=0;
    while(startup_stall_clock()-started<180000000000ULL) {
        struct timespec delay={0,500000000};nanosleep(&delay,NULL);uint64_t now=startup_stall_clock();int stalled=0;
        for(unsigned i=0;i<COUNT(startup_stall_threads);++i){struct StartupStallThread *thread=&startup_stall_threads[i];
            const char *phase=__atomic_load_n(&thread->phase,__ATOMIC_ACQUIRE);uint64_t since=__atomic_load_n(&thread->since,__ATOMIC_RELAXED);
            uint64_t pulse=__atomic_load_n(&thread->pulse,__ATOMIC_ACQUIRE);
            if((phase && since && now-since>=3000000000ULL) || (pulse && now-pulse>=3000000000ULL))stalled=1;
        }
        if(!stalled || now<next)continue;next=now+5000000000ULL;++sequence;
        startup_stall_line("\nSTARTUP_STALL sample=%u uptime_ms=%llu pid=%d module_base=0x%lx guest_base=0x%lx build_id=%s\n",sequence,
            (unsigned long long)((now-started)/1000000),getpid(),crash_module_base,(Word)guest_text,crash_build_id);
        if(__atomic_load_n(&crash_gpu_ready,__ATOMIC_ACQUIRE))startup_stall_line("%s\n",crash_gpu_context);
        struct sigaction action={0};int can_signal=startup_stall_signal_number && !sigaction(startup_stall_signal_number,NULL,&action) && action.sa_sigaction==startup_stall_capture;
        for(unsigned i=0;i<COUNT(startup_stall_threads);++i){struct StartupStallThread *thread=&startup_stall_threads[i];int tid=__atomic_load_n(&thread->tid,__ATOMIC_ACQUIRE);if(!tid)continue;
            const char *phase=__atomic_load_n(&thread->phase,__ATOMIC_ACQUIRE);uint64_t since=__atomic_load_n(&thread->since,__ATOMIC_RELAXED),pulse=__atomic_load_n(&thread->pulse,__ATOMIC_ACQUIRE);
            startup_stall_line("tid=%d phase=%s detail=0x%lx phase_ms=%llu vsync_age_ms=%llu\n",tid,phase ? phase : "outside watched native call",
                __atomic_load_n(&thread->detail,__ATOMIC_RELAXED),(unsigned long long)(phase && since ? (now-since)/1000000 : 0),(unsigned long long)(pulse ? (now-pulse)/1000000 : 0));
            startup_stall_proc(tid,"comm");startup_stall_proc(tid,"wchan");startup_stall_proc(tid,"schedstat");
            unsigned request=__atomic_load_n(&thread->request,__ATOMIC_RELAXED),ready=__atomic_load_n(&thread->ready,__ATOMIC_ACQUIRE);
            if(can_signal && request==ready){__atomic_store_n(&thread->request,sequence,__ATOMIC_RELEASE);syscall(SYS_tgkill,getpid(),tid,startup_stall_signal_number);}
        }
        struct timespec capture_delay={0,100000000};nanosleep(&capture_delay,NULL);
        for(unsigned i=0;i<COUNT(startup_stall_threads);++i){struct StartupStallThread *thread=&startup_stall_threads[i];int tid=__atomic_load_n(&thread->tid,__ATOMIC_ACQUIRE);if(!tid)continue;
            if(__atomic_load_n(&thread->ready,__ATOMIC_ACQUIRE)==sequence){startup_stall_line("Native stack tid=%d:\n",tid);crash_write_bytes(startup_stall_fd,thread->stack,thread->size);}
            else startup_stall_line("Native stack tid=%d unavailable (blocked signal, exited thread, or signal owner changed)\n",tid);
        }
        fsync(startup_stall_fd);startup_stall_java(env);
        if(sequence==1){char maps[65536];struct CrashOutput output={.bytes=maps,.capacity=sizeof(maps)};crash_maps(&output);crash_write_bytes(startup_stall_fd,maps,output.size);}
        fsync(startup_stall_fd);
    }
    __atomic_store_n(&startup_stall_enabled,0,__ATOMIC_RELEASE);startup_stall_line("Startup capture finished after 180 seconds.\n");
    if(env && startup_stall_main_thread)(*env)->DeleteGlobalRef(env,startup_stall_main_thread);
    if(env)(*startup_stall_vm)->DetachCurrentThread(startup_stall_vm);
    /* Retain the handler until exit so delayed sample signals remain harmless. */
    close(startup_stall_fd);return NULL;
}
static void startup_stall_start(JNIEnv *env,jstring crash_path) {
    if(startup_stall_fd>=0)return;
    const char *path=(*env)->GetStringUTFChars(env,crash_path,NULL);if(!path)return;
    char file[PATH_MAX];int length=snprintf(file,sizeof(file),"%s.startup-stall.log",path);(*env)->ReleaseStringUTFChars(env,crash_path,path);
    if(length<0 || length>=sizeof(file))return;startup_stall_fd=open(file,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0666);if(startup_stall_fd<0)return;
    /* Preserve the shared storage group's read access to the crash log. */
    fchmod(startup_stall_fd,0666);
    (*env)->GetJavaVM(env,&startup_stall_vm);
    jclass thread=(*env)->FindClass(env,"java/lang/Thread");jmethodID current=(*env)->GetStaticMethodID(env,thread,"currentThread","()Ljava/lang/Thread;");
    jobject object=(*env)->CallStaticObjectMethod(env,thread,current);startup_stall_main_thread=(*env)->NewGlobalRef(env,object);
    (*env)->DeleteLocalRef(env,object);(*env)->DeleteLocalRef(env,thread);
    for(int number=SIGRTMAX-2;number>=SIGRTMIN+8;--number){struct sigaction previous;if(sigaction(number,NULL,&previous) || previous.sa_handler!=SIG_DFL)continue;
        struct sigaction action={.sa_sigaction=startup_stall_capture,.sa_flags=SA_SIGINFO|SA_RESTART};sigemptyset(&action.sa_mask);
        if(!sigaction(number,&action,NULL)){startup_stall_signal_number=number;break;}
    }
    __atomic_store_n(&startup_stall_enabled,1,__ATOMIC_RELEASE);startup_stall_register();
    startup_stall_line("Startup stall capture v1: window=180s threshold=3s interval=5s signal=%d main_tid=%d build_id=%s\n",startup_stall_signal_number,gettid(),crash_build_id);
    pthread_t observer;int result=pthread_create(&observer,NULL,startup_stall_observe,NULL);
    if(result){__atomic_store_n(&startup_stall_enabled,0,__ATOMIC_RELEASE);startup_stall_line("Observer unavailable error=%d\n",result);}
    else pthread_detach(observer);
}
#else
struct StartupStallScope { int unused; };
static void startup_stall_start(JNIEnv *env,jstring path) { (void)env;(void)path; }
static inline struct StartupStallScope startup_stall_begin(const char *phase,Word detail) { (void)phase;(void)detail;return (struct StartupStallScope){0}; }
static inline void startup_stall_end(struct StartupStallScope saved) { (void)saved; }
static inline void startup_stall_pulse(void) { }
#endif
#define STARTUP_STALL_CALL(phase,detail,call) ({ struct StartupStallScope i2a_stall=startup_stall_begin(phase,(Word)(detail)); __auto_type i2a_result=(call); startup_stall_end(i2a_stall); i2a_result; })
