/* Darwin ARM64 flock differs from Bionic in field order and lock constants. */
struct DarwinFlock {
    int64_t start, length;
    int32_t pid;
    int16_t type, whence;
};
static int guest_fcntl_lock(int fd,int command,struct DarwinFlock *lock) {
    _Static_assert(sizeof(*lock)==24 && offsetof(struct DarwinFlock,type)==20,"iOS flock layout");
    if (!lock) { errno=EFAULT; return -1; }
    struct flock native={.l_start=lock->start,.l_len=lock->length,.l_whence=lock->whence};
    switch (lock->type) {
        case 1: native.l_type=F_RDLCK; break;
        case 2: native.l_type=F_UNLCK; break;
        case 3: native.l_type=F_WRLCK; break;
        default: errno=EINVAL; return -1;
    }
    int result=fcntl(fd,command==7 ? F_GETLK : command==8 ? F_SETLK : F_SETLKW,&native);
    if (result<0) {
        /* __error exposes errno directly; translate errors at this guest boundary. */
        switch (errno) {
            case EAGAIN: errno=35; break;
            case EDEADLK: errno=11; break;
            case ENOLCK: errno=77; break;
            case EOVERFLOW: errno=84; break;
            case ENOSYS: errno=78; break;
            case ENOTSUP: errno=45; break;
        }
    } else if (command==7) {
        lock->type=native.l_type==F_RDLCK ? 1 : native.l_type==F_WRLCK ? 3 : 2;
        if (native.l_type!=F_UNLCK) {
            lock->start=native.l_start; lock->length=native.l_len;
            lock->pid=native.l_pid; lock->whence=native.l_whence;
        }
    }
    return result;
}
