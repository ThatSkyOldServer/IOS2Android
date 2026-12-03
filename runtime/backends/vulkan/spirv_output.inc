/* Clamp XR alpha at fragment entry exits while preserving RGB and helper returns. */
struct MetalSpirvAlpha {
    uint32_t variable,scalar,component,pointer,zero,one,index;
    unsigned vector;
};
static uint32_t *metal_spirv_clamp_alpha(const uint32_t *code,size_t bytes,const char *entry,
        uint32_t mask,size_t *result_bytes) {
    if(bytes<20 || bytes%4 || code[0]!=0x07230203 || !code[3] || code[3]>UINT32_MAX/sizeof(void *))return NULL;
    size_t words=bytes/4;uint32_t bound=code[3],entry_id=0,glsl=0,uint_type=0;
    const uint32_t **definitions=calloc(bound,sizeof(*definitions));
    uint32_t *locations=malloc((size_t)bound*sizeof(*locations)),*components=calloc(bound,sizeof(*components));
    unsigned char *builtins=calloc(bound,1);
    uint32_t *output=NULL;struct MetalSpirvAlpha alpha[8];unsigned alpha_count=0;
    if(!definitions || !locations || !components || !builtins)goto done;
    for(uint32_t i=0;i<bound;++i)locations[i]=UINT32_MAX;
    const uint32_t *interfaces=NULL;size_t interface_count=0;
    for(size_t i=5;i<words;) {
        const uint32_t *op=code+i;unsigned count=op[0]>>16,kind=op[0]&65535;
        if(!count || count>words-i)goto done;
        if(kind==11 && count>=3) {
            const char *name=(const char *)(op+2);size_t capacity=(count-2)*4;
            if(!memchr(name,0,capacity))goto done;
            if(!strcmp(name,"GLSL.std.450"))glsl=op[1];
        } else if(kind==15 && count>=4 && op[1]==4) {
            const char *name=(const char *)(op+3);size_t capacity=(count-3)*4;
            if(!memchr(name,0,capacity))goto done;
            if(!strcmp(name,entry)) {
                size_t start=3+(strlen(name)+4)/4;
                entry_id=op[2];interfaces=op+start;interface_count=count-start;
            }
        } else if(kind==71 && count>=3) {
            if(op[1]>=bound)goto done;
            if(op[2]==11)builtins[op[1]]=1;
            if(op[2]==30 && count==4)locations[op[1]]=op[3];
            if(op[2]==31 && count==4)components[op[1]]=op[3];
        }
        uint32_t id=0;
        if(kind>=19 && kind<=33 && count>=2)id=op[1];
        if((kind==43 || kind==59) && count>=4)id=op[2];
        if(id) {if(id>=bound)goto done;definitions[id]=op;}
        if(kind==21 && count==4 && op[2]==32 && op[3]==0)uint_type=op[1];
        i+=count;
    }
    if(!entry_id)goto done;
    for(size_t i=0;i<interface_count;++i) {
        uint32_t variable=interfaces[i];if(variable>=bound)goto done;
        const uint32_t *var=definitions[variable];
        if(!var || (var[0]&65535)!=59 || var[3]!=3 || builtins[variable])continue;
        uint32_t location=locations[variable];
        /* Interface blocks require member locations; reject unsupported output layouts. */
        if(location==UINT32_MAX)goto done;
        if(location>=8 || !(mask&(1U<<location)))continue;
        if(var[1]>=bound)goto done;
        const uint32_t *pointer=definitions[var[1]];
        if(!pointer || (pointer[0]&65535)!=32 || (pointer[0]>>16)!=4 || pointer[3]>=bound)goto done;
        const uint32_t *type=definitions[pointer[3]];
        if(!type)goto done;
        unsigned vector=(type[0]&65535)==23;
        uint32_t scalar=pointer[3],lanes=1,component=components[variable];
        if(vector) {if((type[0]>>16)!=4)goto done;scalar=type[2];lanes=type[3];}
        if(component>3 || lanes>4 || component+lanes>4 || scalar>=bound)goto done;
        const uint32_t *number=definitions[scalar];
        if(!number || (number[0]&65535)!=22 || (number[0]>>16)!=3 || (number[2]!=16 && number[2]!=32))goto done;
        if(component+lanes<4)continue; /* Missing alpha is supplied as one. */
        if(alpha_count==8)goto done;
        alpha[alpha_count++]=(struct MetalSpirvAlpha){.variable=variable,.scalar=scalar,.component=3-component,.vector=vector};
    }
    if(!alpha_count) {
        output=malloc(bytes);if(output){memcpy(output,code,bytes);*result_bytes=bytes;}
        goto done;
    }
    size_t returns=0;uint32_t function=0;
    for(size_t i=5;i<words;i+=code[i]>>16) {
        unsigned kind=code[i]&65535;
        if(kind==54)function=code[i+2];
        if(kind==56)function=0;
        if(kind==253 && function==entry_id)++returns;
    }
    if(!returns || returns>(SIZE_MAX/4-words-256)/(alpha_count*24))goto done;
    size_t capacity=words+256+returns*alpha_count*24;
    output=malloc(capacity*4);if(!output)goto done;
    uint32_t next=bound;size_t used=0;
#define ALPHA_EMIT(...) do { const uint32_t instruction[]={__VA_ARGS__}; memcpy(output+used,instruction,sizeof(instruction));used+=sizeof(instruction)/4; } while(0)
    memcpy(output,code,20);used=5;
    unsigned need_import=!glsl,declared=0;function=0;
    if(need_import)glsl=next++;
    for(size_t i=5;i<words;) {
        unsigned count=code[i]>>16,kind=code[i]&65535;
        if(kind==14 && need_import) {
            ALPHA_EMIT((6U<<16)|11,glsl,0x4c534c47,0x6474732e,0x3035342e,0);
            need_import=0;
        }
        if(kind==54 && !declared) {
            if(!uint_type){uint_type=next++;ALPHA_EMIT((4U<<16)|21,uint_type,32,0);}
            for(unsigned a=0;a<alpha_count;++a) {
                struct MetalSpirvAlpha *item=alpha+a;
                for(unsigned b=0;b<a;++b)if(alpha[b].scalar==item->scalar) {
                    item->pointer=alpha[b].pointer;item->zero=alpha[b].zero;item->one=alpha[b].one;break;
                }
                if(!item->pointer) {
                    for(uint32_t id=1;id<bound;++id) {
                        const uint32_t *type=definitions[id];
                        if(type && (type[0]&65535)==32 && (type[0]>>16)==4 && type[2]==3 && type[3]==item->scalar){item->pointer=id;break;}
                    }
                    if(!item->pointer){item->pointer=next++;ALPHA_EMIT((4U<<16)|32,item->pointer,3,item->scalar);}
                    item->zero=next++;item->one=next++;
                    ALPHA_EMIT((4U<<16)|43,item->scalar,item->zero,0);
                    ALPHA_EMIT((4U<<16)|43,item->scalar,item->one,definitions[item->scalar][2]==16 ? 0x3c00 : 0x3f800000);
                }
                item->index=next++;ALPHA_EMIT((4U<<16)|43,uint_type,item->index,item->component);
            }
            declared=1;
        }
        if(kind==54)function=code[i+2];
        if(kind==253 && function==entry_id)for(unsigned a=0;a<alpha_count;++a) {
            const struct MetalSpirvAlpha *item=alpha+a;uint32_t pointer=item->variable;
            if(item->vector){pointer=next++;ALPHA_EMIT((5U<<16)|65,item->pointer,pointer,item->variable,item->index);}
            uint32_t value=next++,clamped=next++;
            ALPHA_EMIT((4U<<16)|61,item->scalar,value,pointer);
            ALPHA_EMIT((8U<<16)|12,item->scalar,clamped,glsl,43,value,item->zero,item->one);
            ALPHA_EMIT((3U<<16)|62,pointer,clamped);
        }
        memcpy(output+used,code+i,count*4);used+=count;i+=count;
        if(kind==56)function=0;
    }
    output[3]=next;*result_bytes=used*4;
#undef ALPHA_EMIT
done:
    free(definitions);free(locations);free(components);free(builtins);return output;
}
