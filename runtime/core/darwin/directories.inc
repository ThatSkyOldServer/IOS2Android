/* iOS ARM64 uses the inode64 directory entry ABI. DIR remains opaque. */
struct DarwinDirent {
    uint64_t inode, seek_offset;
    uint16_t record_length, name_length;
    uint8_t type;
    char name[1024];
};
struct GuestDirectory {
    DIR *native;
    Word entries;
    char *path;
    size_t position;
    struct DarwinDirent current;
};
static void directory_errno(void) {
    switch (errno) {
        case EAGAIN: errno=35; break;
        case ENAMETOOLONG: errno=63; break;
        case ELOOP: errno=62; break;
        case EOVERFLOW: errno=84; break;
        case ENOSYS: errno=78; break;
        case ENOTSUP: errno=45; break;
    }
}
static struct GuestDirectory *guest_opendir(const char *path) {
    if(!path){errno=EFAULT;return NULL;}
    struct stat info;
    if(io_stat(path,&info)){directory_errno();return NULL;}
    if(!S_ISDIR(info.st_mode)){errno=ENOTDIR;return NULL;}
    struct GuestDirectory *directory=calloc(1,sizeof(*directory));
    if(!directory){errno=ENOMEM;return NULL;}
    const char *relative=bundle_relative(path);
    if(relative) {
        char *normal=bundle_normal_path(relative);
        if(!normal){free(directory);directory_errno();return NULL;}
        int length=asprintf(&directory->path,"%s%s%s",GUEST_BUNDLE_NAME,*normal ? "/" : "",normal);
        free(normal);
        if(length<0){free(directory);errno=ENOMEM;return NULL;}
        Word name=copy_string(directory->path);
        directory->entries=manager_list(0,"opendir",name,NULL);
        metal_object_release(name);
        if(!directory->entries){free(directory->path);free(directory);errno=EIO;return NULL;}
    } else {
        directory->native=opendir(path);
        if(!directory->native){int failure=errno;free(directory);errno=failure;directory_errno();return NULL;}
    }
    return directory;
}
static struct DarwinDirent *guest_readdir(struct GuestDirectory *directory) {
    _Static_assert(offsetof(struct DarwinDirent,name)==21 && sizeof(struct DarwinDirent)==1048,"iOS dirent layout");
    if(!directory){errno=EBADF;return NULL;}
    const char *name;uint64_t inode=0,offset=0;uint8_t type=DT_UNKNOWN;
    if(directory->native) {
        int saved=errno;errno=0;
        struct dirent *entry=readdir(directory->native);
        if(!entry){if(errno)directory_errno();else errno=saved;return NULL;}
        errno=saved;
        name=entry->d_name;inode=entry->d_ino;offset=entry->d_off;type=entry->d_type;
    } else {
        struct Sequence *entries=(void *)directory->entries;
        if(directory->position>=2 && directory->position-2>=entries->count)return NULL;
        size_t index=directory->position++;
        name=index==0 ? "." : index==1 ? ".." : string_bytes(entries->items[index-2],"readdir");
        char *path=NULL;
        if(asprintf(&path,"%s/%s",directory->path,name)<0){errno=ENOMEM;return NULL;}
        struct stat info;
        int saved=errno;
        if(!io_stat(path,&info)){inode=info.st_ino;type=S_ISDIR(info.st_mode) ? DT_DIR : S_ISREG(info.st_mode) ? DT_REG : DT_UNKNOWN;}
        else if(index<2)type=DT_DIR;
        errno=saved;
        free(path);offset=directory->position;
    }
    size_t length=strlen(name);if(length>=sizeof(directory->current.name)){errno=63;return NULL;}
    struct DarwinDirent *output=&directory->current;memset(output,0,sizeof(*output));
    output->inode=inode;output->seek_offset=offset;output->name_length=(uint16_t)length;output->type=type;
    output->record_length=(uint16_t)((offsetof(struct DarwinDirent,name)+length+1+3)&~(size_t)3);
    memcpy(output->name,name,length+1);return output;
}
static int guest_closedir(struct GuestDirectory *directory) {
    if(!directory){errno=EBADF;return -1;}
    int result=directory->native ? closedir(directory->native) : 0,failure=errno;
    if(directory->entries)sequence_destroy((void *)directory->entries);
    free(directory->path);free(directory);errno=failure;if(result<0)directory_errno();return result;
}
static void guest_rewinddir(struct GuestDirectory *directory) {
    if(!directory){errno=EBADF;return;}
    if(directory->native)rewinddir(directory->native);else directory->position=0;
}
static long guest_telldir(struct GuestDirectory *directory) {
    if(!directory){errno=EBADF;return -1;}
    return directory->native ? telldir(directory->native) : (long)directory->position;
}
static void guest_seekdir(struct GuestDirectory *directory,long position) {
    if(!directory || position<0){errno=EINVAL;return;}
    if(directory->native)seekdir(directory->native,position);else directory->position=(size_t)position;
}
