/* Enumeration must not invoke +initialize or lookup hooks. */
static int registered_class_list(Word *buffer,int capacity) {
    if (!__atomic_load_n(&host_class_index_ready,__ATOMIC_ACQUIRE))
        pthread_once(&host_class_once,host_class_index_init);
    const Word *classes=(const Word *)(aslr+CLASSES_OFFSET);
    struct DynamicClass *dynamic=__atomic_load_n(&dynamic_classes,__ATOMIC_ACQUIRE);
    int total=0;
    for (unsigned i=0;i<CLASSES_COUNT;++i) {
        if (buffer && total<capacity) buffer[total]=classes[i];
        ++total;
    }
    for (unsigned i=0;i<COUNT(host_class_index);++i) {
        const struct HostClassEntry *entry=host_class_index+i;
        if (!entry->name || strncmp(entry->name,"_OBJC_CLASS_$_",14)) continue;
        int shadowed=0;
        for (unsigned j=0;j<CLASSES_COUNT;++j) {
            const char *name=class_name(classes[j]);
            if (name && !strcmp(name,entry->name+14)) { shadowed=1; break; }
        }
        if (shadowed) continue;
        if (buffer && total<capacity) buffer[total]=entry->object;
        ++total;
    }
    for (struct DynamicClass *item=dynamic;item;item=item->next) {
        if (!__atomic_load_n(&item->registered,__ATOMIC_ACQUIRE)) continue;
        if (total==INT_MAX) stop("Too many registered classes","objc_getClassList");
        if (buffer && total<capacity) buffer[total]=(Word)item->words;
        ++total;
    }
    return total;
}
