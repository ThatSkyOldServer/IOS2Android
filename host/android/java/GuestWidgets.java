package local.ios.host;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Handler;
import android.view.PixelCopy;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.widget.DatePicker;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TimePicker;
import java.util.Calendar;
import java.util.HashMap;
import java.util.TimeZone;

final class GuestWidgets {
    interface Callback {
        LabelOverlay overlay(long owner);
        SurfaceView surface();
        void bind(long token,View view);
        void remove(long token);
        void changed(long token,double seconds);
    }
    private final Context context;
    private final Handler handler;
    private final Callback callback;
    private final HashMap<Long,View> views=new HashMap<>();
    private boolean closed;
    GuestWidgets(Context context,Handler handler,Callback callback){this.context=context;this.handler=handler;this.callback=callback;}
    View view(long token){return views.get(token);}
    void sync(long token,long owner,int kind,int mode,float[] g,double[] dates,long window,String zone,int offset,boolean enabled){
        if(closed)return;View view=views.get(token);
        if(window==0){if(view!=null){callback.remove(token);LabelOverlay.detach(view);views.remove(token);}return;}
        LabelOverlay parent=callback.overlay(owner);if(parent==null)return;
        if(view==null){view=kind==1 ? new Backdrop() : new DateControl(token);views.put(token,view);}
        LabelOverlay.attach(parent,view);
        view.setLayoutParams(new FrameLayout.LayoutParams(Math.max(0,(int)Math.ceil(g[2])),Math.max(0,(int)Math.ceil(g[3]))));
        view.setTranslationX(g[0]);view.setTranslationY(g[1]);view.setAlpha(g[4]);view.setVisibility(g[4]>0 && g[2]>0 && g[3]>0 ? View.VISIBLE : View.GONE);view.setEnabled(enabled);
        if(view instanceof Backdrop)((Backdrop)view).style(mode);else ((DateControl)view).update(mode,dates,zone,offset,enabled);
        callback.bind(token,view);
    }
    void close(){closed=true;for(View view:views.values())LabelOverlay.detach(view);views.clear();}
    private final class DateControl extends FrameLayout {
        final long token;final LinearLayout row;final DatePicker date;final TimePicker time;Calendar value=Calendar.getInstance();boolean updating;int mode=-1;double minimum=Double.NaN,maximum=Double.NaN;
        DateControl(long token){
            super(context);this.token=token;row=new LinearLayout(context);row.setOrientation(LinearLayout.HORIZONTAL);
            int dateStyle=context.getResources().getIdentifier("GuestDatePicker","style",context.getPackageName());
            int timeStyle=context.getResources().getIdentifier("GuestTimePicker","style",context.getPackageName());
            int theme=context.getResources().getIdentifier("GuestPickerTheme","style",context.getPackageName());
            Context pickerContext=new android.view.ContextThemeWrapper(context,theme);
            date=new DatePicker(pickerContext,null,0,dateStyle);
            time=new TimePicker(pickerContext,null,0,timeStyle);
            row.addView(date);row.addView(time);addView(row,new FrameLayout.LayoutParams(-2,-2));
            date.init(value.get(Calendar.YEAR),value.get(Calendar.MONTH),value.get(Calendar.DAY_OF_MONTH),(picker,y,m,d)->{if(updating)return;value.set(y,m,d);changed();});
            time.setOnTimeChangedListener((picker,h,m)->{if(updating)return;value.set(Calendar.HOUR_OF_DAY,h);value.set(Calendar.MINUTE,m);changed();});
        }
        void changed(){double seconds=value.getTimeInMillis()/1000.0;if(!Double.isNaN(minimum))seconds=Math.max(minimum,seconds);if(!Double.isNaN(maximum))seconds=Math.min(maximum,seconds);value.setTimeInMillis((long)(seconds*1000));callback.changed(token,seconds);}
        @Override public boolean dispatchTouchEvent(android.view.MotionEvent event){
            return HostActivity.dispatchGuestWidget(this,token,event,super::dispatchTouchEvent);
        }
        void update(int mode,double[] dates,String zone,int offset,boolean enabled){
            updating=true;
            try {
                TimeZone tz=offset!=Integer.MIN_VALUE ? new java.util.SimpleTimeZone(offset*1000,"GMT") : zone==null ? TimeZone.getDefault() : TimeZone.getTimeZone(zone);value=Calendar.getInstance(tz);value.setTimeInMillis((long)(dates[0]*1000));minimum=dates[1];maximum=dates[2];
                Calendar limit=Calendar.getInstance();limit.clear();limit.set(1,0,1);long min=Double.isNaN(minimum) ? limit.getTimeInMillis() : localDate(minimum);limit.clear();limit.set(9999,11,31);long max=Double.isNaN(maximum) ? limit.getTimeInMillis() : localDate(maximum);
                date.setMaxDate(Math.max(date.getMaxDate(),max));date.setMinDate(min);date.setMaxDate(max);
                date.updateDate(value.get(Calendar.YEAR),value.get(Calendar.MONTH),value.get(Calendar.DAY_OF_MONTH));time.setHour(value.get(Calendar.HOUR_OF_DAY));time.setMinute(value.get(Calendar.MINUTE));
                date.setVisibility(mode==0 ? GONE : VISIBLE);time.setVisibility(mode==1 ? GONE : VISIBLE);setEnabled(enabled);enableChildren(row,enabled);this.mode=mode;requestLayout();
            } finally {updating=false;}
        }
        long localDate(double seconds){Calendar source=(Calendar)value.clone();source.setTimeInMillis((long)(seconds*1000));Calendar local=Calendar.getInstance();local.clear();local.set(source.get(Calendar.YEAR),source.get(Calendar.MONTH),source.get(Calendar.DAY_OF_MONTH));return local.getTimeInMillis();}
        void enableChildren(View view,boolean enabled){view.setEnabled(enabled);if(view instanceof ViewGroup){ViewGroup group=(ViewGroup)view;for(int i=0;i<group.getChildCount();i++)enableChildren(group.getChildAt(i),enabled);}}
        @Override protected void onMeasure(int widthSpec,int heightSpec){int width=MeasureSpec.getSize(widthSpec),height=MeasureSpec.getSize(heightSpec);row.measure(MeasureSpec.makeMeasureSpec(0,MeasureSpec.UNSPECIFIED),MeasureSpec.makeMeasureSpec(0,MeasureSpec.UNSPECIFIED));setMeasuredDimension(width,height);}
        @Override protected void onLayout(boolean changed,int l,int t,int r,int b){int w=row.getMeasuredWidth(),h=row.getMeasuredHeight();row.layout(0,0,w,h);float scale=Math.min(1,Math.min(getWidth()/(float)Math.max(1,w),getHeight()/(float)Math.max(1,h)));row.setPivotX(0);row.setPivotY(0);row.setScaleX(scale);row.setScaleY(scale);row.setTranslationX((getWidth()-w*scale)/2);row.setTranslationY((getHeight()-h*scale)/2);}
    }
    /* Capture the surface and lower siblings before blur; exclude foreground children. */
    private final class Backdrop extends View {
        final Paint paint=new Paint(Paint.FILTER_BITMAP_FLAG);final RectF destination=new RectF();final int[] location=new int[2],surfaceLocation=new int[2];final Runnable refresh=this::capture;
        Bitmap image,pending;int[] pixels,scratch;int mode=-1;boolean copying;int generation;
        Backdrop(){super(context);setWillNotDraw(false);setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);}
        void style(int style){mode=style;handler.removeCallbacks(refresh);if(style>=0 && isShown())handler.post(refresh);invalidate();}
        @Override protected void onAttachedToWindow(){super.onAttachedToWindow();if(mode>=0)handler.post(refresh);}
        @Override protected void onSizeChanged(int w,int h,int oldw,int oldh){super.onSizeChanged(w,h,oldw,oldh);handler.removeCallbacks(refresh);if(w>0 && h>0 && mode>=0 && isShown())handler.post(refresh);}
        @Override protected void onDetachedFromWindow(){handler.removeCallbacks(refresh);generation++;image=null;pending=null;pixels=scratch=null;super.onDetachedFromWindow();}
        @Override protected void onVisibilityChanged(View changed,int visibility){super.onVisibilityChanged(changed,visibility);handler.removeCallbacks(refresh);if(visibility==VISIBLE && mode>=0)handler.post(refresh);}
        void capture(){
            if(closed || mode<0 || !isShown() || getWidth()==0 || getHeight()==0 || copying)return;
            SurfaceView surface=callback.surface();if(surface==null || !surface.getHolder().getSurface().isValid()){handler.postDelayed(refresh,100);return;}
            getLocationOnScreen(location);surface.getLocationOnScreen(surfaceLocation);int x=location[0]-surfaceLocation[0],y=location[1]-surfaceLocation[1];Rect source=new Rect(x,y,x+getWidth(),y+getHeight());
            if(!source.intersect(0,0,surface.getWidth(),surface.getHeight())){handler.postDelayed(refresh,100);return;}
            // The host SurfaceView is opaque even when the guest's output alpha
            // is zero. Match that display contract when PixelCopy converts it.
            int w=Math.max(1,(getWidth()+7)/8),h=Math.max(1,(getHeight()+7)/8);if(pending==null || pending.getWidth()!=w || pending.getHeight()!=h){pending=Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888);pending.setHasAlpha(false);}
            Bitmap target=pending;int serial=generation;copying=true;
            try {PixelCopy.request(surface,source,target,result->{copying=false;if(closed || serial!=generation || !isAttachedToWindow())return;
                if(result==PixelCopy.SUCCESS){Canvas canvas=new Canvas(target);canvas.scale(w/(float)getWidth(),h/(float)getHeight());if(getParent() instanceof LabelOverlay){canvas.translate(-getX(),-getY());((LabelOverlay)getParent()).drawBehind(canvas,this);}blur(target);Bitmap old=image;image=target;pending=old;invalidate();}
                if(mode>=0 && isShown())handler.postDelayed(refresh,33);
            },handler);}catch(IllegalArgumentException failure){copying=false;handler.postDelayed(refresh,100);}
        }
        void blur(Bitmap target){int w=target.getWidth(),h=target.getHeight(),count=w*h;if(pixels==null || pixels.length!=count){pixels=new int[count];scratch=new int[count];}target.getPixels(pixels,0,w,0,0,w,h);
            for(int pass=0;pass<2;pass++){blurAxis(pixels,scratch,w,h,1,w);blurAxis(scratch,pixels,h,w,w,1);}
            target.setPixels(pixels,0,w,0,0,w,h);
        }
        void blurAxis(int[] source,int[] target,int length,int lines,int step,int lineStep){
            for(int line=0;line<lines;line++){int base=line*lineStep,red=0,green=0,blue=0;
                for(int k=-3;k<=3;k++){int color=source[base+Math.max(0,Math.min(length-1,k))*step];red+=(color>>16)&255;green+=(color>>8)&255;blue+=color&255;}
                for(int i=0;i<length;i++){target[base+i*step]=0xff000000|red/7<<16|green/7<<8|blue/7;
                    int remove=source[base+Math.max(0,i-3)*step],add=source[base+Math.min(length-1,i+4)*step];
                    red+=((add>>16)&255)-((remove>>16)&255);green+=((add>>8)&255)-((remove>>8)&255);blue+=(add&255)-(remove&255);}
            }
        }
        @Override protected void onDraw(Canvas canvas){if(mode<0)return;if(image!=null){destination.set(0,0,getWidth(),getHeight());paint.setColor(0xffffffff);canvas.drawBitmap(image,null,destination,paint);}canvas.drawColor(mode==2 ? 0x990a0a0a : mode==0 ? 0xbfffffff : 0x88eeeeee);}
    }
}
