package local.ios.host;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.graphics.Canvas;
import android.graphics.Picture;
import android.view.View;
import android.view.ViewTreeObserver;
import android.widget.ListView;
import java.util.ArrayList;
import java.util.HashMap;

/* Incoming row coordinates refer to the completed batch. */
final class TableRowAnimation implements ViewTreeObserver.OnPreDrawListener,View.OnAttachStateChangeListener {
    interface Rows {
        long key(View child);
        void complete(TableRowAnimation animation,boolean finished);
    }
    static long key(int section,int row){return ((long)section<<32)|(row&0xffffffffL);}
    private static final int NONE=5;
    final long id;
    private final ListView list;
    private final Rows rows;
    private final HashMap<Long,android.graphics.Rect> oldFrames=new HashMap<>();
    private final HashMap<Long,Integer> arrivals=new HashMap<>();
    private final ArrayList<Departure> departures=new ArrayList<>();
    private final ValueAnimator animator=ValueAnimator.ofFloat(0,1);
    private float progress;
    private boolean waiting,running,done;
    private static final class Departure {
        final int x,y,width,height,style;
        final Picture image=new Picture();
        Departure(View row,ListView list,int style){
            x=row.getLeft();y=row.getTop();width=row.getWidth();height=row.getHeight();this.style=style;
            // Record just the portion exposed in the list, including row children.
            Canvas canvas=image.beginRecording(list.getWidth(),list.getHeight());
            try{canvas.translate(x,y);canvas.clipRect(0,0,width,height);row.draw(canvas);}
            finally{image.endRecording();}
        }
    }
    TableRowAnimation(ListView list,Rows rows,long id,int[] before,int[] after){
        this.list=list;this.rows=rows;this.id=id;
        int first=list.getFirstVisiblePosition();
        for(int i=0;i<before.length;i+=4){
            int childIndex=before[i]-first;
            if(childIndex<0 || childIndex>=list.getChildCount())continue;
            View child=list.getChildAt(childIndex);
            int style=before[i+3];
            if(style<0)oldFrames.put(key(before[i+1],before[i+2]),new android.graphics.Rect(child.getLeft(),child.getTop(),child.getRight(),child.getBottom()));
            else if(style!=NONE && child.getWidth()>0 && child.getHeight()>0)
                departures.add(new Departure(child,list,style));
        }
        for(int i=0;i<after.length;i+=3)arrivals.put(key(after[i],after[i+1]),after[i+2]);
        list.addOnAttachStateChangeListener(this);
    }
    void apply(){
        if(waiting || running || done)return;
        if(!list.isShown() || !list.isAttachedToWindow() || !ValueAnimator.areAnimatorsEnabled()){finish(true);return;}
        waiting=true;list.getViewTreeObserver().addOnPreDrawListener(this);
        list.invalidate();
    }
    private int arrival(long key){
        Integer style=arrivals.get(key);
        if(style==null && (int)(key>>32)>=0)style=arrivals.get(key((int)(key>>32),-3));
        return style==null ? NONE : style;
    }
    @Override public boolean onPreDraw(){
        removeListener();
        boolean changed=!departures.isEmpty();
        for(int i=0;!changed && i<list.getChildCount();++i){
            View child=list.getChildAt(i);long key=rows.key(child);android.graphics.Rect old=oldFrames.get(key);
            changed=arrival(key)!=NONE || old!=null && (old.top!=child.getTop() || old.height()!=child.getHeight());
        }
        if(!changed){finish(true);return true;}
        running=true;
        animator.setDuration(250);
        animator.addUpdateListener(a->{progress=(float)a.getAnimatedValue();list.invalidate();});
        animator.addListener(new AnimatorListenerAdapter(){
            @Override public void onAnimationEnd(Animator animation){finish(true);}
        });
        animator.start();return true;
    }
    void transformChild(Canvas canvas,View child){
        if(!running)return;
        long key=rows.key(child);int style=arrival(key);
        if(style!=NONE)transform(canvas,child.getLeft(),child.getTop(),child.getWidth(),child.getHeight(),style,1-progress);
        else{
            android.graphics.Rect old=oldFrames.get(key);
            if(old!=null){
                canvas.translate(0,(old.top-child.getTop())*(1-progress));
                if(child.getHeight()>0 && old.height()!=child.getHeight())
                    canvas.scale(1,progress+(1-progress)*old.height()/child.getHeight(),child.getLeft(),child.getTop());
            }
        }
    }
    void drawDepartures(Canvas canvas){
        if(!running)return;
        for(Departure row:departures){
            int save=canvas.save();
            transform(canvas,row.x,row.y,row.width,row.height,row.style,progress);
            canvas.drawPicture(row.image);
            canvas.restoreToCount(save);
        }
    }
    private static void transform(Canvas canvas,int x,int y,int w,int h,int style,float hidden){
        canvas.clipRect(x,y,x+w,y+h);
        switch(style){
            case 1:canvas.translate(w*hidden,0);break;
            case 2:canvas.translate(-w*hidden,0);break;
            case 3:canvas.translate(0,-h*hidden);break;
            case 4:canvas.translate(0,h*hidden);break;
            case 6:canvas.clipRect(x,y+h*hidden/2,x+w,y+h-h*hidden/2);break;
            default:canvas.saveLayerAlpha(x,y,x+w,y+h,Math.round(255*(1-hidden)));
        }
    }
    private void removeListener(){
        if(waiting && list.getViewTreeObserver().isAlive())list.getViewTreeObserver().removeOnPreDrawListener(this);
        waiting=false;
    }
    void finish(boolean finished){
        if(done)return;
        done=true;running=false;removeListener();list.removeOnAttachStateChangeListener(this);
        animator.removeAllListeners();animator.removeAllUpdateListeners();animator.cancel();
        departures.clear();oldFrames.clear();arrivals.clear();list.invalidate();
        rows.complete(this,finished);
    }
    @Override public void onViewAttachedToWindow(View view){}
    @Override public void onViewDetachedFromWindow(View view){finish(false);}
}
