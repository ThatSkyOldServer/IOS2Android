#include "time.inc"
#include "video_pixels.inc"
#include "pixel_buffer.inc"
#include "asset_writer.inc"
#include "asset_image.inc"
static Word media_export(unsigned index) {
    const char *name=symbols[index];Word result=media_time_export(name);if(result)return result;
    result=media_pixel_export(name);if(result)return result;
    static const struct { const char *name,*value; } constants[]={
        {"_AVFileTypeQuickTimeMovie","com.apple.quicktime-movie"},{"_AVFileTypeMPEG4","public.mpeg-4"},
        {"_AVAssetImageGeneratorApertureModeEncodedPixels","encodedPixels"},
        {"_AVMediaTypeVideo","vide"},{"_AVMediaTypeAudio","soun"},{"_AVVideoCodecH264","avc1"},
        {"_kCVPixelBufferWidthKey","Width"},{"_kCVPixelBufferHeightKey","Height"},{"_kCVPixelBufferPixelFormatTypeKey","PixelFormatType"}
    };
    for(unsigned i=0;i<COUNT(constants);++i)if(!strcmp(name,constants[i].name)){symbol_objects[index][0]=copy_string(constants[i].value);return (Word)symbol_objects[index];}
    static const char *names[]={"AVVideoWidthKey","AVVideoHeightKey","AVVideoCodecKey","AVVideoCompressionPropertiesKey","AVVideoAverageBitRateKey","AVVideoExpectedSourceFrameRateKey",
        "kCVImageBufferColorPrimariesKey","kCVImageBufferColorPrimaries_ITU_R_709_2","kCVImageBufferTransferFunctionKey","kCVImageBufferTransferFunction_ITU_R_709_2","kCVImageBufferYCbCrMatrixKey","kCVImageBufferYCbCrMatrix_ITU_R_601_4"};
    for(unsigned i=0;i<COUNT(names);++i)if(name[0]=='_' && !strcmp(name+1,names[i])){symbol_objects[index][0]=copy_string(names[i]);return (Word)symbol_objects[index];}
    return 0;
}
