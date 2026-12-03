package local.ios.host;

import android.media.Image;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaFormat;
import android.media.MediaMuxer;
import android.os.SystemClock;
import java.io.File;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;

final class VideoWriter {
    private final String path;
    private final int width, height, bitrate, frameRate;
    private final boolean quickTime;
    private MediaCodec codec;
    private MediaMuxer muxer;
    private int status, input = -1, track = -1;
    private boolean muxing, ended, ownsOutput;
    private long lastTime = -1;
    private String error;

    VideoWriter(String path, int width, int height, int bitrate, int frameRate, boolean quickTime) {
        this.path=path; this.width=width; this.height=height; this.bitrate=bitrate; this.frameRate=frameRate; this.quickTime=quickTime;
    }
    synchronized int status() { return status; }
    synchronized String error() { return error; }
    static Object[] thumbnail(String path,long timeUs,boolean transform) {
        android.media.MediaExtractor extractor=new android.media.MediaExtractor();
        android.media.MediaMetadataRetriever retriever=new android.media.MediaMetadataRetriever();android.graphics.Bitmap bitmap=null;
        try {
            extractor.setDataSource(path);boolean found=false;
            for(int i=0;i<extractor.getTrackCount();i++) {
                String mime=extractor.getTrackFormat(i).getString(MediaFormat.KEY_MIME);
                if(mime!=null && mime.startsWith("video/")){extractor.selectTrack(i);found=true;break;}
            }
            if(!found || timeUs<0)return null;
            extractor.seekTo(timeUs,android.media.MediaExtractor.SEEK_TO_CLOSEST_SYNC);long actual=extractor.getSampleTime();if(actual<0)return null;
            retriever.setDataSource(path);bitmap=retriever.getFrameAtTime(actual,android.media.MediaMetadataRetriever.OPTION_CLOSEST_SYNC);if(bitmap==null)return null;
            if(!transform) {
                String rotation=retriever.extractMetadata(android.media.MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION);int angle=rotation==null ? 0 : Integer.parseInt(rotation);
                if(angle!=0){android.graphics.Matrix matrix=new android.graphics.Matrix();matrix.postRotate(-angle);android.graphics.Bitmap unrotated=android.graphics.Bitmap.createBitmap(bitmap,0,0,bitmap.getWidth(),bitmap.getHeight(),matrix,true);if(unrotated!=bitmap)bitmap.recycle();bitmap=unrotated;}
            }
            java.io.ByteArrayOutputStream bytes=new java.io.ByteArrayOutputStream();if(!bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG,100,bytes))return null;
            return new Object[]{bytes.toByteArray(),new long[]{actual}};
        } catch(Exception failure){return null;}
        finally {if(bitmap!=null)bitmap.recycle();extractor.release();try{retriever.release();}catch(Exception ignored){}}
    }
    private void fail(Exception failure) {
        error=failure.toString(); status=3; release(); if(ownsOutput)new File(path).delete();
    }
    synchronized boolean start() {
        if(status!=0) return false;
        try {
            if(width<=0 || height<=0 || (width&1)!=0 || (height&1)!=0 || bitrate<=0 || frameRate<=0)
                throw new IllegalArgumentException("Invalid H.264 output dimensions, bitrate or frame rate");
            File file=new File(path), parent=file.getParentFile();
            if(file.exists()) throw new IllegalStateException("Output file already exists");
            if(parent!=null && !parent.isDirectory() && !parent.mkdirs())
                throw new IllegalStateException("Output directory is unavailable");
            if(!file.createNewFile()) throw new IllegalStateException("Output file already exists");
            ownsOutput=true;
            MediaFormat format=MediaFormat.createVideoFormat("video/avc",width,height);
            format.setInteger(MediaFormat.KEY_COLOR_FORMAT,MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible);
            format.setInteger(MediaFormat.KEY_BIT_RATE,bitrate);
            format.setInteger(MediaFormat.KEY_FRAME_RATE,frameRate);
            format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL,1);
            codec=MediaCodec.createEncoderByType("video/avc");
            codec.configure(format,null,null,MediaCodec.CONFIGURE_FLAG_ENCODE); codec.start();
            muxer=new MediaMuxer(path,MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4);
            status=1; return true;
        } catch(Exception failure) { fail(failure); return false; }
    }
    private void drain(long waitUs) throws Exception {
        MediaCodec.BufferInfo info=new MediaCodec.BufferInfo();
        for(;;) {
            int index=codec.dequeueOutputBuffer(info,waitUs); waitUs=0;
            if(index==MediaCodec.INFO_TRY_AGAIN_LATER) return;
            if(index==MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                if(muxing) throw new IllegalStateException("Encoder changed its output format twice");
                track=muxer.addTrack(codec.getOutputFormat()); muxer.start(); muxing=true; continue;
            }
            if(index<0) continue;
            try {
                if((info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)!=0) info.size=0;
                if(info.size>0) {
                    ByteBuffer data=codec.getOutputBuffer(index);
                    if(!muxing || data==null) throw new IllegalStateException("Encoder output has no format or buffer");
                    data.position(info.offset); data.limit(info.offset+info.size);
                    muxer.writeSampleData(track,data,info);
                }
                if((info.flags&MediaCodec.BUFFER_FLAG_END_OF_STREAM)!=0) ended=true;
            } finally { codec.releaseOutputBuffer(index,false); }
        }
    }
    synchronized boolean ready() {
        if(status!=1) return false;
        try { drain(0); if(input<0) input=codec.dequeueInputBuffer(0); return input>=0; }
        catch(Exception failure) { fail(failure); return false; }
    }
    private static native boolean convertPixels(ByteBuffer source,int sourceWidth,int sourceHeight,int stride,boolean bgra,int width,int height,
        ByteBuffer y,int yRow,int yPixel,ByteBuffer u,int uRow,int uPixel,ByteBuffer v,int vRow,int vPixel);
    synchronized boolean append(ByteBuffer pixels,int sourceWidth,int sourceHeight,int stride,boolean bgra,long timeUs) {
        if(!ready()) return false;
        try {
            if(timeUs<0 || timeUs<=lastTime || sourceWidth<=0 || sourceHeight<=0 || stride<(long)sourceWidth*4 ||
               (long)stride*sourceHeight>pixels.capacity()) throw new IllegalArgumentException("Invalid video sample");
            Image image=codec.getInputImage(input);
            if(image==null || image.getPlanes().length!=3) throw new IllegalStateException("Encoder has no flexible YUV input image");
            Image.Plane[] planes=image.getPlanes();
            if(!convertPixels(pixels,sourceWidth,sourceHeight,stride,bgra,width,height,
                planes[0].getBuffer().slice(),planes[0].getRowStride(),planes[0].getPixelStride(),
                planes[1].getBuffer().slice(),planes[1].getRowStride(),planes[1].getPixelStride(),
                planes[2].getBuffer().slice(),planes[2].getRowStride(),planes[2].getPixelStride()))
                throw new IllegalArgumentException("Invalid encoder pixel plane layout");
            codec.queueInputBuffer(input,0,width*height*3/2,timeUs,0);input=-1;lastTime=timeUs;drain(0);return true;
        } catch(Exception failure) { fail(failure); return false; }
    }
    synchronized boolean finish() {
        if(status!=1) return false;
        try {
            long deadline=SystemClock.elapsedRealtime()+10000;
            while(input<0 && SystemClock.elapsedRealtime()<deadline) { drain(0);input=codec.dequeueInputBuffer(10000); }
            if(input<0) throw new IllegalStateException("Encoder did not accept end of stream");
            codec.queueInputBuffer(input,0,0,Math.max(0,lastTime+1),MediaCodec.BUFFER_FLAG_END_OF_STREAM);input=-1;
            while(!ended && SystemClock.elapsedRealtime()<deadline) drain(10000);
            if(!ended || !muxing || lastTime<0) throw new IllegalStateException("Recording has no complete video stream");
            muxer.stop();muxing=false;muxer.release();muxer=null;codec.stop();codec.release();codec=null;
            // AVC sample entries and timing boxes are shared by MOV and MP4.
            // Advertise the requested QuickTime container instead of an MP4 brand.
            if(quickTime) try(RandomAccessFile file=new RandomAccessFile(path,"rw")) {
                int size=file.readInt(),type=file.readInt();
                if(type!=0x66747970 || size<16 || size>4096) throw new IllegalStateException("Missing movie file type box");
                file.writeInt(0x71742020);file.writeInt(0);
                for(int offset=16;offset<size;offset+=4) file.writeInt(0x71742020);
            }
            status=2;return true;
        } catch(Exception failure) { fail(failure); return false; }
    }
    synchronized void cancel() { if(status==2 || status==4)return;status=4;release();if(ownsOutput)new File(path).delete(); }
    private void release() {
        if(codec!=null) { try { codec.stop(); } catch(Exception ignored) {} try { codec.release(); } catch(Exception ignored) {} codec=null; }
        if(muxer!=null) { if(muxing)try { muxer.stop(); } catch(Exception ignored) {} try { muxer.release(); } catch(Exception ignored) {} muxer=null; }
        muxing=false;input=-1;
    }
}
