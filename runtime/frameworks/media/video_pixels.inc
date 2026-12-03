/* YUV planes have independent strides; write directly into the requested output. */
#include <arm_neon.h>
struct MediaVideoPlane { unsigned char *bytes; size_t row,pixel; };
static int media_video_plane(JNIEnv *env,jobject buffer,jint row,jint pixel,unsigned width,unsigned height,struct MediaVideoPlane *out) {
    if(!buffer || row<=0 || pixel<=0 || !width || !height)return 0;
    jlong capacity=(*env)->GetDirectBufferCapacity(env,buffer);
    unsigned char *bytes=(*env)->GetDirectBufferAddress(env,buffer);
    uint64_t last=(uint64_t)(height-1)*(unsigned)row+(uint64_t)(width-1)*(unsigned)pixel;
    if(!bytes || capacity<=0 || last>=(uint64_t)capacity || (uint64_t)(width-1)*(unsigned)pixel>=(unsigned)row)return 0;
    *out=(struct MediaVideoPlane){bytes,(size_t)row,(size_t)pixel};return 1;
}
static unsigned char media_video_clamp(int value) { return value<0 ? 0 : value>255 ? 255 : (unsigned char)value; }
static uint8x8_t media_video_luma8(uint8x8_t r,uint8x8_t g,uint8x8_t b) {
    uint16x8_t sum=vmull_u8(r,vdup_n_u8(66));
    sum=vmlal_u8(sum,g,vdup_n_u8(129));sum=vmlal_u8(sum,b,vdup_n_u8(25));
    return vadd_u8(vrshrn_n_u16(sum,8),vdup_n_u8(16));
}
static void media_video_luma16(unsigned char *out,uint8x16_t r,uint8x16_t g,uint8x16_t b) {
    vst1q_u8(out,vcombine_u8(media_video_luma8(vget_low_u8(r),vget_low_u8(g),vget_low_u8(b)),
        media_video_luma8(vget_high_u8(r),vget_high_u8(g),vget_high_u8(b))));
}
static int16x8_t media_video_average(uint8x16_t top,uint8x16_t bottom) {
    uint16x8_t sum=vaddq_u16(vpaddlq_u8(top),vpaddlq_u8(bottom));
    return vreinterpretq_s16_u16(vmovl_u8(vrshrn_n_u16(sum,2)));
}
static void media_video_chroma(unsigned char *out,size_t stride,uint8x8_t values) {
    if(stride==1){vst1_u8(out,values);return;}
    unsigned char bytes[8];vst1_u8(bytes,values);
    for(unsigned i=0;i<8;++i)out[i*stride]=bytes[i];
}
JNIEXPORT jboolean JNICALL HOST_JNI(VideoWriter_convertPixels)(JNIEnv *env,jclass cls,jobject source,
        jint source_width,jint source_height,jint stride,jboolean bgra,jint width,jint height,
        jobject y_buffer,jint y_row,jint y_pixel,jobject u_buffer,jint u_row,jint u_pixel,jobject v_buffer,jint v_row,jint v_pixel) {
    if(!source || source_width<=0 || source_height<=0 || stride<=0 || width<=0 || height<=0 ||
       width>16384 || height>16384 || (width&1) || (height&1) || (uint64_t)(unsigned)source_width*4>(unsigned)stride)return JNI_FALSE;
    unsigned char *pixels=(*env)->GetDirectBufferAddress(env,source);
    jlong capacity=(*env)->GetDirectBufferCapacity(env,source);
    if(!pixels || capacity<=0 || (uint64_t)(unsigned)stride*(unsigned)source_height>(uint64_t)capacity)return JNI_FALSE;
    struct MediaVideoPlane planes[3];
    if(!media_video_plane(env,y_buffer,y_row,y_pixel,width,height,&planes[0]) ||
       !media_video_plane(env,u_buffer,u_row,u_pixel,width/2,height/2,&planes[1]) ||
       !media_video_plane(env,v_buffer,v_row,v_pixel,width/2,height/2,&planes[2]))return JNI_FALSE;
    unsigned red=bgra ? 2 : 0,blue=bgra ? 0 : 2;
    for(unsigned y=0;y<(unsigned)height;y+=2){
        const unsigned char *rows[2]={pixels+(uint64_t)y*(unsigned)source_height/(unsigned)height*(unsigned)stride,
            pixels+(uint64_t)(y+1)*(unsigned)source_height/(unsigned)height*(unsigned)stride};
        unsigned char *luma[2]={planes[0].bytes+y*planes[0].row,planes[0].bytes+(y+1)*planes[0].row};
        unsigned char *u=planes[1].bytes+(y/2)*planes[1].row,*v=planes[2].bytes+(y/2)*planes[2].row;
        unsigned x=0;
        /* Process native-size blocks with the same rounding as the scalar path. */
        if(source_width==width && source_height==height && planes[0].pixel==1){
            for(;x+16<=(unsigned)width;x+=16){
                uint8x16x4_t top=vld4q_u8(rows[0]+x*4),bottom=vld4q_u8(rows[1]+x*4);
                media_video_luma16(luma[0]+x,top.val[red],top.val[1],top.val[blue]);
                media_video_luma16(luma[1]+x,bottom.val[red],bottom.val[1],bottom.val[blue]);
                int16x8_t r=media_video_average(top.val[red],bottom.val[red]);
                int16x8_t g=media_video_average(top.val[1],bottom.val[1]);
                int16x8_t b=media_video_average(top.val[blue],bottom.val[blue]);
                int16x8_t cb=vsubq_s16(vmulq_n_s16(b,112),vmlaq_n_s16(vmulq_n_s16(r,38),g,74));
                int16x8_t cr=vsubq_s16(vmulq_n_s16(r,112),vmlaq_n_s16(vmulq_n_s16(g,94),b,18));
                media_video_chroma(u+(x/2)*planes[1].pixel,planes[1].pixel,vqmovun_s16(vaddq_s16(vrshrq_n_s16(cb,8),vdupq_n_s16(128))));
                media_video_chroma(v+(x/2)*planes[2].pixel,planes[2].pixel,vqmovun_s16(vaddq_s16(vrshrq_n_s16(cr,8),vdupq_n_s16(128))));
            }
        }
        for(;x<(unsigned)width;x+=2){
            size_t offsets[2]={(uint64_t)x*(unsigned)source_width/(unsigned)width*4,
                (uint64_t)(x+1)*(unsigned)source_width/(unsigned)width*4};
            int sum_r=0,sum_g=0,sum_b=0;
            for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx){
                const unsigned char *pixel=rows[dy]+offsets[dx];int r=pixel[red],g=pixel[1],b=pixel[blue];
                luma[dy][(x+dx)*planes[0].pixel]=media_video_clamp(((66*r+129*g+25*b+128)>>8)+16);
                sum_r+=r;sum_g+=g;sum_b+=b;
            }
            int r=(sum_r+2)/4,g=(sum_g+2)/4,b=(sum_b+2)/4;
            u[(x/2)*planes[1].pixel]=media_video_clamp(((-38*r-74*g+112*b+128)>>8)+128);
            v[(x/2)*planes[2].pixel]=media_video_clamp(((112*r-94*g-18*b+128)>>8)+128);
        }
    }
    return JNI_TRUE;
}
