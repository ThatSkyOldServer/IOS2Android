/* Removals use old indices; insertions and move destinations use final indices. */
static int table_destination_order(const void *a,const void *b) {
    const struct TableDestination *left=a,*right=b;
    if(left->section!=right->section)return left->section<right->section ? -1 : 1;
    return (left->row>right->row)-(left->row<right->row);
}
static void table_index_destinations(struct TableUpdatePlan *p) {
    struct Sequence *ops=(void *)p->operations;
    if(!ops || !ops->count)return;
    p->destinations=calloc(ops->count,sizeof(*p->destinations));
    if(!p->destinations)stop("Allocation failed","Table row destinations");
    for(size_t i=0;i<ops->count;++i){
        Word op=ops->items[i];long kind=table_update_field(op,0);
        if(kind==1 || kind==3)p->destinations[p->destination_count++]=(struct TableDestination){table_update_field(op,3),table_update_field(op,4)};
    }
    qsort(p->destinations,p->destination_count,sizeof(*p->destinations),table_destination_order);
}
static struct TableDestination table_updated_row(const struct TableUpdatePlan *p,long section,long row) {
    struct TableDestination dest={p->old_to_new[section],row};
    if(dest.section<0)return dest;
    struct Sequence *ops=(void *)p->operations;
    for(size_t i=0;ops && i<ops->count;++i){
        Word op=ops->items[i];long kind=table_update_field(op,0);
        if((kind!=2 && kind!=3) || table_update_field(op,1)!=section)continue;
        long from=table_update_field(op,2);
        if(from==row)return kind==2 ? (struct TableDestination){-1,0} :
            (struct TableDestination){table_update_field(op,3),table_update_field(op,4)};
        if(from<row)--dest.row;
    }
    for(size_t i=0;i<p->destination_count;++i){
        struct TableDestination occupied=p->destinations[i];
        if(occupied.section<dest.section)continue;
        if(occupied.section>dest.section || occupied.row>dest.row)break;
        ++dest.row;
    }
    return dest;
}
struct TableCompletion { Word block;struct TableCompletion *next; };
static void table_add_completion(struct TableState *table,Word block) {
    struct TableCompletion *node=malloc(sizeof(*node));
    if(!node)stop("Allocation failed","Table update completion");
    node->block=(Word)_Block_copy((void *)block);
    node->next=table->update_completions;table->update_completions=node;
}
static void table_drop_completions(struct TableCompletion **list,struct TableCompletion *until) {
    while(*list && *list!=until){
        struct TableCompletion *node=*list;*list=node->next;
        _Block_release((void *)node->block);free(node);
    }
}
struct TableBatchReceipt { Word id,host;struct TableCompletion *callbacks;struct TableBatchReceipt *next; };
static struct TableBatchReceipt *table_receipts;
static Word table_batch_serial;
static pthread_mutex_t table_receipt_mutex=PTHREAD_MUTEX_INITIALIZER;
static void table_receipt_release(void *ptr) {
    struct TableBatchReceipt *receipt=ptr;
    table_drop_completions(&receipt->callbacks,NULL);free(receipt);
}
static struct TableBatchReceipt *table_take_receipt(Word id) {
    pthread_mutex_lock(&table_receipt_mutex);
    struct TableBatchReceipt **slot=&table_receipts;
    while(*slot && (*slot)->id!=id)slot=&(*slot)->next;
    struct TableBatchReceipt *receipt=*slot;if(receipt)*slot=receipt->next;
    pthread_mutex_unlock(&table_receipt_mutex);
    return receipt;
}
JNIEXPORT jstring JNICALL HOST_JNI(HostActivity_completeTableBatch)(JNIEnv *env,jobject instance,jlong id,jboolean finished) {
    struct TableBatchReceipt *receipt=table_take_receipt(id);
    if(!receipt)return NULL;
    struct SceneScope scope=scene_scope_enter(receipt->host);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=table_receipt_release,.unwind_state=receipt};
    active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed)for(struct TableCompletion *n=receipt->callbacks;n;n=n->next)
        ((void (*)(Word,unsigned char))read_word(n->block+16))(n->block,finished);
    active_guest_call_boundary=call.previous;table_receipt_release(receipt);scene_scope_leave(&scope);
    return failed ? (*env)->NewStringUTF(env,status) : NULL;
}
static jintArray table_animation_array(JNIEnv *env,const jint *data,size_t length) {
    if(length>INT_MAX)stop("Table animation description exceeds capacity","UITableView");
    jintArray array=(*env)->NewIntArray(env,(jsize)length);
    if(array && length)(*env)->SetIntArrayRegion(env,array,0,(jsize)length,data);
    return array;
}
static void table_animation_message(struct TableState *table,Word host,Word id,int generation,
                                    const jint *before,size_t before_count,const jint *after,size_t after_count) {
    JNIEnv *env=attached_environment("Table animation");
    jobject owner=scene_activity_for_host(host ? host : launch_host);
    if(!owner){
        if(!before){
            jstring failure=HOST_JNI(HostActivity_completeTableBatch)(env,NULL,(jlong)id,JNI_FALSE);
            if(failure){(*env)->DeleteLocalRef(env,failure);propagate_guest_failure();}
        }
        return;
    }
    static jmethodID message;
    if(!message){
        jclass cls=(*env)->GetObjectClass(env,owner);
        message=(*env)->GetMethodID(env,cls,"updateGuestTableBatch","(JJI[I[I)V");(*env)->DeleteLocalRef(env,cls);
    }
    jintArray old=before ? table_animation_array(env,before,before_count) : NULL;
    jintArray next=after ? table_animation_array(env,after,after_count) : NULL;
    if(!(*env)->ExceptionCheck(env))(*env)->CallVoidMethod(env,owner,message,(jlong)table->object,(jlong)id,(jint)generation,old,next);
    if(old)(*env)->DeleteLocalRef(env,old);if(next)(*env)->DeleteLocalRef(env,next);
    if((*env)->ExceptionCheck(env)){(*env)->ExceptionClear(env);stop("Android table animation failed","UITableView");}
}
static int table_departure_style(const struct Sequence *ops,const struct TableRow *row) {
    if(row->kind>2)return -1;
    for(size_t i=0;i<ops->count;++i){
        Word op=ops->items[i];long kind=table_update_field(op,0);
        if(table_update_field(op,1)!=row->section)continue;
        if(kind==12 || kind==14 || (!row->kind && (kind==2 || kind==4) && table_update_field(op,2)==row->index))
            return (int)table_update_field(op,5);
    }
    return -1;
}
static void table_reserve_cells(struct TableState *table,const struct TableUpdatePlan *p) {
    struct Sequence *ops=(void *)p->operations;
    for(struct TableRow **slot=&table->rows;*slot;){
        struct TableRow *row=*slot;
        if(row->cell && (row->visible || row->reserved)){
            struct TableRow source=*row;
            if(row->reserved){source.section=row->reserved_section;source.index=row->reserved_index;}
            row->reserved=0;
            if(!ops || table_departure_style(ops,&source)<0){
                struct TableDestination dest=table_updated_row(p,source.section,source.index);
                if(dest.section>=0){
                    row->reserved=1;row->reserved_section=dest.section;row->reserved_index=dest.row;
                }
            }
            if(!row->reserved && !row->visible && !row->queued){
                *slot=row->next;table_cell_state(row->object)->table=NULL;
                metal_object_release(row->object);free(row);continue;
            }
        }
        slot=&row->next;
    }
}
static void table_reload_batch(struct TableState *table,const struct TableUpdatePlan *p) {
    table_reserve_cells(table,p);
    table->dirty=1;ui_table_sync(table->object);
    if(table->dirty)table_release_reservations(table);
}
static void table_animation_prepare(struct TableState *table,struct TableUpdatePlan *p,Word host,Word id) {
    struct Sequence *ops=(void *)p->operations;size_t visible=0,old_count=0,new_count=0;
    for(struct TableRow *row=table->rows;row;row=row->next)if(row->visible)++visible;
    size_t count=ops ? ops->count : 0;
    if(visible>INT_MAX/4 || count>INT_MAX/3)stop("Table animation description exceeds capacity","UITableView");
    p->before=calloc(visible*4+1,sizeof(jint));p->after=calloc(count*3+1,sizeof(jint));
    if(!p->before || !p->after)stop("Allocation failed","Table animation rows");
    for(struct TableRow *row=table->rows;row;row=row->next){
        if(!row->visible)continue;
        int style=ops ? table_departure_style(ops,row) : -1;
        struct TableDestination dest={-1,row->kind};
        if(style<0 && row->kind<=2){
            dest=row->kind ? (struct TableDestination){p->old_to_new[row->section],-(long)row->kind} : table_updated_row(p,row->section,row->index);
        }
        jint *record=p->before+old_count;old_count+=4;
        record[0]=row->position;record[1]=dest.section;record[2]=dest.row;record[3]=style;
    }
    for(size_t i=0;i<count;++i){
        Word op=ops->items[i];long kind=table_update_field(op,0),section=table_update_field(op,1),row=table_update_field(op,2);
        struct TableDestination dest;
        if(kind==1)dest=(struct TableDestination){section,row};
        else if(kind==4)dest=table_updated_row(p,section,row);
        else if(kind==11 || kind==14)dest=(struct TableDestination){kind==11 ? section : p->old_to_new[section],-3};
        else continue;
        jint *record=p->after+new_count;new_count+=3;
        record[0]=dest.section;record[1]=dest.row;record[2]=table_update_field(op,5);
    }
    table_animation_message(table,host,id,table->generation,p->before,old_count,p->after,new_count);
}
static void table_animate_commit(struct TableState *table,struct TableUpdatePlan *p) {
    struct Sequence *ops=(void *)p->operations;int animate=!ops || !ops->count;
    for(size_t i=0;ops && i<ops->count;++i)if(table_update_field(ops->items[i],5)!=5){animate=1;break;}
    animate=animate && table->synced && table->options[1] && view_animations_enabled;
    if(!animate && !table->update_completions){table_reload_batch(table,p);return;}
    Word host=scene_host_for_receiver(table->object),id=__atomic_add_fetch(&table_batch_serial,1,__ATOMIC_RELAXED);
    struct TableBatchReceipt *receipt=calloc(1,sizeof(*receipt));if(!receipt)stop("Allocation failed","Table batch");
    receipt->id=id;receipt->host=host;
    while(table->update_completions){
        struct TableCompletion *node=table->update_completions;table->update_completions=node->next;
        node->next=receipt->callbacks;receipt->callbacks=node;
    }
    /* The handler queue preserves capture, adapter invalidation and apply order. */
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=table_receipt_release,.unwind_state=receipt};
    active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){
        if(animate)table_animation_prepare(table,p,host,id);
        table_reload_batch(table,p);
    }
    active_guest_call_boundary=call.previous;
    if(failed){table_receipt_release(receipt);if(animate)table_animation_message(table,host,id,-1,NULL,0,NULL,0);propagate_guest_failure();}
    if(receipt->callbacks){
        pthread_mutex_lock(&table_receipt_mutex);receipt->next=table_receipts;table_receipts=receipt;pthread_mutex_unlock(&table_receipt_mutex);
    }else free(receipt);
    GUEST_CALL_BOUNDARY(send)={.previous=active_guest_call_boundary};active_guest_call_boundary=&send;
    failed=setjmp(send.environment);
    if(!failed)table_animation_message(table,host,id,table->generation,NULL,0,NULL,0);
    active_guest_call_boundary=send.previous;
    if(failed){receipt=table_take_receipt(id);if(receipt)table_receipt_release(receipt);propagate_guest_failure();}
}
