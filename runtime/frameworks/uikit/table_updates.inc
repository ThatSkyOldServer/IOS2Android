static void table_record_update(struct TableState *table,unsigned kind,long section,long row,long target_section,long target_row,Word animation,const char *selector) {
    if(section<0 || row<0 || target_section<0 || target_row<0)stop("Negative table update index",selector);
    Word values[]={number_integer(kind),number_integer(section),number_integer(row),number_integer(target_section),number_integer(target_row),number_integer(view_animations_enabled ? animation : 5)};
    Word record=new_array(external_class("_OBJC_CLASS_$_NSArray"),selector,values,COUNT(values));
    if(!table->update_operations)table->update_operations=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));
    sequence_add((void *)table->update_operations,selector,record);metal_object_release(record);
}
static long table_update_field(Word record,unsigned index) { return (long)numeric_integer((void *)((struct Sequence *)record)->items[index]); }
struct TableDestination { long section,row; };
struct TableUpdatePlan {
    Word operations,selection;
    long *old_to_new,*new_to_old,*counts,*delta;
    unsigned char *old_flags,*new_flags;
    struct TableDestination *destinations;
    size_t destination_count;
    jint *before,*after;
};
static void table_update_plan_release(void *pointer) {
    struct TableUpdatePlan *p=pointer;
    metal_object_release(p->operations);metal_object_release(p->selection);
    free(p->old_to_new);free(p->new_to_old);free(p->counts);free(p->delta);free(p->old_flags);free(p->new_flags);
    free(p->destinations);free(p->before);free(p->after);
}
#include "table_batch_animation.inc"
static void table_updates_commit(struct TableState *table,const char *selector) {
    struct TableUpdatePlan plan={.operations=table->update_operations};table->update_operations=0;struct Sequence *operations=(void *)plan.operations;
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary,.unwind_cleanup=table_update_plan_release,.unwind_state=&plan};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){table_callbacks(table);long old=table->section_count,sections=table->source ? table->source_methods[0] ? (long)table->source_methods[0](table->source,table_source_callbacks[0],table->object,0,0,0) : 1 : 0;
    if(sections<0 || sections>1000000 || (sections && !table->source_methods[1]))stop("Invalid updated table sections",selector);
    size_t old_n=(size_t)old+1,new_n=(size_t)sections+1;plan.old_to_new=malloc(old_n*sizeof(long));plan.new_to_old=malloc(new_n*sizeof(long));plan.counts=calloc(new_n,sizeof(long));plan.delta=calloc(new_n,sizeof(long));plan.old_flags=calloc(old_n,1);plan.new_flags=calloc(new_n,1);
    if(!plan.old_to_new || !plan.new_to_old || !plan.counts || !plan.delta || !plan.old_flags || !plan.new_flags)stop("Allocation failed",selector);
    for(long i=0;i<old;++i)plan.old_to_new[i]=-1;for(long i=0;i<sections;++i)plan.new_to_old[i]=-1;long expected=old;
    for(size_t i=0;operations && i<operations->count;++i){Word op=operations->items[i];long kind=table_update_field(op,0),s=table_update_field(op,1),to=table_update_field(op,3);if(kind<11)continue;
        if(kind!=11){if(s>=old || plan.old_flags[s])stop("Duplicate or invalid source section",selector);plan.old_flags[s]=(unsigned char)kind;}
        if(kind==11 || kind==13){if(to>=sections || plan.new_flags[to])stop("Duplicate or invalid destination section",selector);plan.new_flags[to]=(unsigned char)kind;}
        if(kind==11)++expected;else if(kind==12)--expected;else if(kind==13){plan.old_to_new[s]=to;plan.new_to_old[to]=s;}}
    if(expected!=sections)stop("Table data source section count does not match updates",selector);
    long target=0;for(long s=0;s<old;++s){if(plan.old_flags[s]==12 || plan.old_flags[s]==13)continue;while(target<sections && plan.new_flags[target])++target;if(target>=sections)stop("Invalid section mapping",selector);plan.old_to_new[s]=target;plan.new_to_old[target++]=s;}
    for(long s=0;s<sections;++s){plan.counts[s]=(long)table->source_methods[1](table->source,table_source_callbacks[1],table->object,s,0,0);if(plan.counts[s]<0 || plan.counts[s]>INT_MAX)stop("Invalid updated row count",selector);}
    for(size_t i=0;operations && i<operations->count;++i){Word op=operations->items[i];long kind=table_update_field(op,0),s=table_update_field(op,1),r=table_update_field(op,2),to=table_update_field(op,3),at=table_update_field(op,4);if(kind>=11)continue;
        if(kind!=1 && (s>=old || r>=table->sections[s].rows || plan.old_flags[s]==12 || plan.old_flags[s]==14))stop("Row update conflicts with source section",selector);
        if((kind==1 || kind==3) && (to>=sections || at>=plan.counts[to] || plan.new_to_old[to]<0 || plan.old_flags[plan.new_to_old[to]]==14))stop("Row update conflicts with destination section",selector);
        for(size_t j=0;j<i;++j){Word prior=operations->items[j];long k=table_update_field(prior,0);if(k>=11)continue;
            if((kind!=1 && k!=1 && s==table_update_field(prior,1) && r==table_update_field(prior,2)) || ((kind==1 || kind==3) && (k==1 || k==3) && to==table_update_field(prior,3) && at==table_update_field(prior,4)))stop("Duplicate table row update",selector);}
        if(kind==2 || kind==3)--plan.delta[plan.old_to_new[s]];if(kind==1 || kind==3)++plan.delta[to];}
    for(long s=0;s<sections;++s){long previous=plan.new_to_old[s];if(previous>=0 && plan.old_flags[previous]!=14 && plan.counts[s]!=table->sections[previous].rows+plan.delta[s])stop("Table data source row count does not match updates",selector);}
    table_index_destinations(&plan);
    plan.selection=sequence_empty(external_class("_OBJC_CLASS_$_NSMutableArray"));struct Sequence *selection=(void *)table->selected;
    for(size_t i=0;selection && i<selection->count;++i){
        long s=table_path_component(selection->items[i],0,selector),row=table_path_component(selection->items[i],1,selector);
        if(s<0 || s>=old || plan.old_flags[s]==14)continue;
        struct TableDestination dest=table_updated_row(&plan,s,row);
        if(dest.section>=0)sequence_add((void *)plan.selection,selector,table_path(dest.section,dest.row));
    }
    Word previous=table->selected;table->selected=plan.selection;plan.selection=0;metal_object_release(previous);
    table_animate_commit(table,&plan);
    }
    active_guest_call_boundary=call.previous;table_update_plan_release(&plan);if(failed){table->dirty=1;propagate_guest_failure();}
}
static void table_change_rows(Word object,const char *selector,Word paths,Word animation) {
    if(animation>6 && animation!=100)stop("Invalid table row animation",selector);struct TableState *table=table_state(object);int own=!table->updates;if(own)table_begin_updates(object,selector);
    unsigned kind=!strcmp(selector,"insertRowsAtIndexPaths:withRowAnimation:") ? 1 : !strcmp(selector,"reloadRowsAtIndexPaths:withRowAnimation:") ? 4 : 2;struct ArrayView items=array_view(paths,selector);
    for(size_t i=0;i<items.count;++i){Word path=array_view_at(&items,i,selector);long section=table_path_component(path,0,selector),row=table_path_component(path,1,selector);table_record_update(table,kind,section,row,section,row,animation,selector);}
    if(own)table_end_updates(object,selector);
}
static void table_change_sections(Word object,const char *selector,Word indexes,Word animation) {
    if(animation>6 && animation!=100)stop("Invalid table section animation",selector);Method first=find_implementation(indexes,"firstIndex"),next=find_implementation(indexes,"indexGreaterThanIndex:");if(!first || !next)stop("Table sections require an index set",selector);struct TableState *table=table_state(object);int own=!table->updates;if(own)table_begin_updates(object,selector);
    unsigned kind=!strcmp(selector,"insertSections:withRowAnimation:") ? 11 : !strcmp(selector,"deleteSections:withRowAnimation:") ? 12 : 14;
    for(Word index=first(indexes,"firstIndex",0,0,0,0);index!=LONG_MAX && index!=ULONG_MAX;){table_record_update(table,kind,(long)index,0,(long)index,0,animation,selector);Word following=next(indexes,"indexGreaterThanIndex:",index,0,0,0);if(following!=LONG_MAX && following!=ULONG_MAX && following<=index)stop("Nonascending section indexes",selector);index=following;}
    if(own)table_end_updates(object,selector);
}
static void table_move_section(Word object,const char *selector,long from,long to) { struct TableState *table=table_state(object);int own=!table->updates;if(own)table_begin_updates(object,selector);table_record_update(table,13,from,0,to,0,100,selector);if(own)table_end_updates(object,selector); }
static void table_move_row(Word object,const char *selector,Word from,Word to) {
    struct TableState *table=table_state(object);int own=!table->updates;if(own)table_begin_updates(object,selector);
    table_record_update(table,3,table_path_component(from,0,selector),table_path_component(from,1,selector),table_path_component(to,0,selector),table_path_component(to,1,selector),100,selector);if(own)table_end_updates(object,selector);
}
static void table_perform_updates(Word object,const char *selector,Word block,Word completion) {
    if((block && !runtime_block(block)) || (completion && !runtime_block(completion)))stop("Invalid table update block",selector);
    struct TableState *table=table_state(object);unsigned previous=table->updates;
    struct TableCompletion *prior=table->update_completions;
    size_t prior_count=table->update_operations ? ((struct Sequence *)table->update_operations)->count : 0;
    table_begin_updates(object,selector);
    GUEST_CALL_BOUNDARY(call)={.previous=active_guest_call_boundary};active_guest_call_boundary=&call;int failed=setjmp(call.environment);
    if(!failed){if(block)((void (*)(Word))read_word(block+16))(block);if(completion)table_add_completion(table,completion);table_end_updates(object,selector);}
    active_guest_call_boundary=call.previous;
    if(failed){
        table->updates=previous;
        table_drop_completions(&table->update_completions,prior);
        struct Sequence *ops=(void *)table->update_operations;
        while(ops && ops->count>prior_count)sequence_remove_at(ops,selector,ops->count-1);
        if(!previous){metal_object_release(table->update_operations);table->update_operations=0;table->dirty=1;}
        propagate_guest_failure();
    }
}
static void table_set_editing(Word object,const char *selector,Word editing,Word animated) { struct TableState *table=table_state(object);table->editing=editing!=0;table_command(table,5,0,0,animated!=0,table->editing); }
static void table_set_editing_plain(Word object,const char *selector,Word editing) { table_set_editing(object,selector,editing,0); }
static Word table_is_editing(Word object) { return table_state(object)->editing; }
