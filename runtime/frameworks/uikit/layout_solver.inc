/* Solve and freeze priorities in descending order; weaker constraints cannot break stronger ones. */
struct LayoutLP { unsigned rows,columns,stride; double *table; int *basic,*nonbasic; };
static double *layout_lp_row(struct LayoutLP *lp,unsigned row){return lp->table+(size_t)row*lp->stride;}
static void layout_lp_pivot(struct LayoutLP *lp,unsigned r,unsigned c){
    double *pivot=layout_lp_row(lp,r),inverse=1/pivot[c];
    for(unsigned i=0;i<lp->rows+2;++i)if(i!=r){double *row=layout_lp_row(lp,i),factor=row[c]*inverse;if(fabs(factor)>1e-14)for(unsigned j=0;j<lp->columns+2;++j)if(j!=c)row[j]-=pivot[j]*factor;row[c]=-factor;}
    for(unsigned j=0;j<lp->columns+2;++j)if(j!=c)pivot[j]*=inverse;
    pivot[c]=inverse;int temporary=lp->basic[r];lp->basic[r]=lp->nonbasic[c];lp->nonbasic[c]=temporary;
}
static int layout_lp_phase(struct LayoutLP *lp,unsigned phase){
    unsigned objective=lp->rows+(phase==1);
    for(unsigned iteration=0;iteration<100000;++iteration){
        double *cost=layout_lp_row(lp,objective);int entering=-1;
        for(unsigned j=0;j<=lp->columns;++j){if(phase==2 && lp->nonbasic[j]==-1)continue;if(entering<0 || cost[j]<cost[entering]-1e-9 || (fabs(cost[j]-cost[entering])<=1e-9 && lp->nonbasic[j]<lp->nonbasic[entering]))entering=j;}
        if(entering<0 || cost[entering]>=-1e-9)return 1;
        int leaving=-1;double ratio=0;
        for(unsigned i=0;i<lp->rows;++i){double *row=layout_lp_row(lp,i);if(row[entering]<=1e-9)continue;double candidate=row[lp->columns+1]/row[entering];if(leaving<0 || candidate<ratio-1e-9 || (fabs(candidate-ratio)<=1e-9 && lp->basic[i]<lp->basic[leaving])){leaving=i;ratio=candidate;}}
        if(leaving<0)return 0;layout_lp_pivot(lp,leaving,entering);
    }
    return 0;
}
static int layout_lp_solve(const double *matrix,const double *bounds,unsigned rows,unsigned columns,const double *cost,double *solution){
    struct LayoutLP lp={.rows=rows,.columns=columns,.stride=columns+2};
    lp.table=calloc((size_t)(rows+2)*lp.stride,sizeof(double));lp.basic=malloc(rows*sizeof(int));lp.nonbasic=malloc((columns+1)*sizeof(int));
    if(!lp.table || !lp.basic || !lp.nonbasic)stop("Allocation failed","UILayout solver");
    unsigned minimum=0;int success=0;
    for(unsigned i=0;i<rows;++i){double *row=layout_lp_row(&lp,i);memcpy(row,matrix+(size_t)i*columns,columns*sizeof(double));row[columns]=-1;row[columns+1]=bounds[i];lp.basic[i]=columns+i;if(bounds[i]<bounds[minimum])minimum=i;}
    for(unsigned j=0;j<columns;++j){lp.nonbasic[j]=j;layout_lp_row(&lp,rows)[j]=-cost[j];}lp.nonbasic[columns]=-1;layout_lp_row(&lp,rows+1)[columns]=1;
    if(rows && bounds[minimum]<-1e-9){
        layout_lp_pivot(&lp,minimum,columns);
        if(!layout_lp_phase(&lp,1) || fabs(layout_lp_row(&lp,rows+1)[columns+1])>1e-6)goto done;
        for(unsigned i=0;i<rows;++i)if(lp.basic[i]==-1){int c=-1;double *row=layout_lp_row(&lp,i);for(unsigned j=0;j<=columns;++j)if(lp.nonbasic[j]!=-1 && fabs(row[j])>1e-9 && (c<0 || lp.nonbasic[j]<lp.nonbasic[c]))c=j;if(c>=0)layout_lp_pivot(&lp,i,c);}
    }
    if(!layout_lp_phase(&lp,2))goto done;
    memset(solution,0,columns*sizeof(double));for(unsigned i=0;i<rows;++i)if(lp.basic[i]>=0 && (unsigned)lp.basic[i]<columns)solution[lp.basic[i]]=layout_lp_row(&lp,i)[columns+1];success=1;
done:
    free(lp.table);free(lp.basic);free(lp.nonbasic);return success;
}
struct LayoutRows { unsigned variables,count,capacity;double *rows;float *priorities;int *relations; };
static void layout_rows_add(struct LayoutRows *system,const double *row,int relation,float priority){
    if(system->count==system->capacity){system->capacity=system->capacity ? system->capacity*2 : 64;system->rows=realloc(system->rows,(size_t)system->capacity*(system->variables+1)*sizeof(double));system->priorities=realloc(system->priorities,system->capacity*sizeof(float));system->relations=realloc(system->relations,system->capacity*sizeof(int));if(!system->rows || !system->priorities || !system->relations)stop("Allocation failed","UILayout rows");}
    memcpy(system->rows+(size_t)system->count*(system->variables+1),row,(system->variables+1)*sizeof(double));system->relations[system->count]=relation;system->priorities[system->count++]=priority;
}
static void layout_rows_value(struct LayoutRows *system,double *row,unsigned index,double value,int relation,float priority){memset(row,0,(system->variables+1)*sizeof(double));row[index]=1;row[system->variables]=value;layout_rows_add(system,row,relation,priority);}
static int layout_rows_solve(struct LayoutRows *system,double *values){
    unsigned n=system->variables,soft=0;for(unsigned i=0;i<system->count;++i)soft+=system->priorities[i]<1000;
    unsigned columns=n*2+soft,capacity=system->count*2+soft+1,rows=0;
    double *matrix=calloc((size_t)capacity*columns,sizeof(double)),*bounds=calloc(capacity,sizeof(double)),*cost=calloc(columns,sizeof(double)),*solution=calloc(columns,sizeof(double));float *levels=calloc(soft+1,sizeof(float));
    if(!matrix || !bounds || !cost || !solution || !levels)stop("Allocation failed","UILayout priorities");
    unsigned error=0;
    for(unsigned i=0;i<system->count;++i){double *source=system->rows+(size_t)i*(n+1);int relation=system->relations[i];unsigned copies=relation ? 1 : 2;int optional=system->priorities[i]<1000;
        for(unsigned k=0;k<copies;++k){double sign=relation>0 || k ? -1 : 1;double *target=matrix+(size_t)rows*columns;for(unsigned j=0;j<n;++j){target[j]=source[j]*sign;target[n+j]=-target[j];}bounds[rows++]=source[n]*sign;if(optional)target[n*2+error]=-1;}
        if(optional)levels[error++]=system->priorities[i];
    }
    float previous=1001;int success=0;
    for(unsigned pass=0;pass<=soft;++pass){float priority=0;for(unsigned i=0;i<soft;++i)if(levels[i]<previous && levels[i]>priority)priority=levels[i];memset(cost,0,columns*sizeof(double));for(unsigned i=0;i<soft;++i)if(levels[i]==priority)cost[n*2+i]=-1;
        if(!layout_lp_solve(matrix,bounds,rows,columns,cost,solution))goto done;
        if(!priority){success=1;break;}
        double *frozen=matrix+(size_t)rows*columns,total=0;for(unsigned i=0;i<soft;++i)if(levels[i]==priority){frozen[n*2+i]=1;total+=solution[n*2+i];}bounds[rows++]=total+1e-7;previous=priority;
    }
    if(success)for(unsigned i=0;i<n;++i)values[i]=solution[i]-solution[n+i];
done:
    free(matrix);free(bounds);free(cost);free(solution);free(levels);return success;
}
static int layout_extended(struct Sequence *constraints,struct Sequence *objects,double *values,int rtl,int self_sizing){
    unsigned n=objects->count*4;double *row=calloc(n+1,sizeof(double));if(!row)stop("Allocation failed","UILayout row");int success=0;
    /* A second solve measures wrapping at the width selected by the first. */
    for(unsigned pass=0;pass<3;++pass){struct LayoutRows system={.variables=n};struct ViewState *root=view_state(objects->items[0]);double fixed[]={0,0,root->bounds.width,root->bounds.height};
        for(unsigned j=0;j<(self_sizing ? 2U : 4U);++j)layout_rows_value(&system,row,j,fixed[j],0,1000);
        for(size_t i=0;i<constraints->count;++i){struct LayoutConstraint *c=(void *)constraints->items[i];memset(row,0,(n+1)*sizeof(double));row[n]=c->constant;layout_attribute(row,objects,c->first,c->attribute,1,rtl,n);layout_attribute(row,objects,c->second,c->other_attribute,-c->multiplier,rtl,n);layout_rows_add(&system,row,c->relation,c->priority);}
        for(size_t i=0;i<objects->count;++i){struct ViewState *v=view_state(objects->items[i]);struct GuestSize size=pass && values[i*4+2]>0 ? ui_view_constrained_size(v->object,values[i*4+2]) : view_intrinsic_for_layout(v->object);double preferred[]={size.width,size.height};double frame[]={v->frame.x,v->frame.y,v->frame.width,v->frame.height};
            for(unsigned j=0;j<2;++j){layout_rows_value(&system,row,i*4+j+2,0,1,1000);if(preferred[j]>=0 && !v->translates){layout_rows_value(&system,row,i*4+j+2,preferred[j],-1,v->hugging[j]);layout_rows_value(&system,row,i*4+j+2,preferred[j],1,v->compression[j]);}}
            for(unsigned j=0;j<4;++j)layout_rows_value(&system,row,i*4+j,frame[j],0,i && v->translates ? 1000 : 1);
        }
        success=layout_rows_solve(&system,values);free(system.rows);free(system.priorities);free(system.relations);if(!success)break;
    }
    free(row);return success;
}
