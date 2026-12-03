package local.ios.host;

import android.os.Handler;
import android.view.MotionEvent;
import android.view.View;
import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.IdentityHashMap;
import java.util.concurrent.atomic.AtomicLong;

/** Retains the original Android packets until the guest recognizers decide their delivery. */
final class WidgetTouches implements View.OnAttachStateChangeListener {
    interface Delivery { boolean dispatch(MotionEvent event); }
    interface Bridge {
        String sample(long root,long stream,long packet,int action,int changed,long time,int[] ids,float[] positions);
        void failed(String error);
    }
    private static final AtomicLong nextStream=new AtomicLong();
    private static final class Packet {
        final long id;
        final MotionEvent event;
        boolean ready;
        Packet(long id,MotionEvent event){this.id=id;this.event=MotionEvent.obtain(event);}
    }
    private static final class Stream {
        final long id=nextStream.incrementAndGet();
        final View view;
        final long root;
        final Delivery delivery;
        final ArrayDeque<Packet> packets=new ArrayDeque<>();
        long nextPacket;
        boolean ended,cancelled,bypass;
        MotionEvent lastDelivered;
        Stream(View view,long root,Delivery delivery){this.view=view;this.root=root;this.delivery=delivery;}
    }
    private final IdentityHashMap<View,ArrayDeque<Stream>> targets=new IdentityHashMap<>();
    private final HashMap<Long,Stream> streams=new HashMap<>();
    private final Handler handler;
    private final Bridge bridge;
    private int submitting;
    private View submittingView;
    private boolean dispatching,closed;
    WidgetTouches(Handler handler,Bridge bridge){this.handler=handler;this.bridge=bridge;}

    boolean dispatch(View view,long root,MotionEvent event,Delivery delivery){
        int action=event.getActionMasked();
        if(closed || dispatching || root==0 || (action!=0 && action!=1 && action!=2 && action!=3 && action!=5 && action!=6))
            return delivery.dispatch(event);
        ArrayDeque<Stream> queue=targets.get(view);
        Stream stream=queue==null ? null : queue.peekLast();
        if(action==MotionEvent.ACTION_DOWN){
            if(stream!=null && !stream.ended)abort(stream);
            if(queue==null){
                queue=new ArrayDeque<>();targets.put(view,queue);view.addOnAttachStateChangeListener(this);
            }
            stream=new Stream(view,root,delivery);queue.addLast(stream);streams.put(stream.id,stream);
        }else if(stream==null || stream.ended)return delivery.dispatch(event);

        Packet packet=null;
        if(!stream.cancelled){
            packet=new Packet(++stream.nextPacket,event);
            stream.packets.addLast(packet);
        }
        stream.ended=action==MotionEvent.ACTION_UP || action==MotionEvent.ACTION_CANCEL;
        if(!stream.bypass){
            ++submitting;
            View previous=submittingView;
            submittingView=view;
            String error;
            try{error=sample(stream,packet==null ? 0 : packet.id,event);}
            finally{--submitting;submittingView=previous;}
            if(error!=null){
                if(error.isEmpty() && action==MotionEvent.ACTION_DOWN){
                    if(queue.size()==1){
                        forget(stream);targets.remove(view);view.removeOnAttachStateChangeListener(this);
                        return delivery.dispatch(event);
                    }
                    stream.bypass=true;
                }else{
                    abort(stream);
                    bridge.failed(error);
                }
            }
        }
        if(packet!=null && stream.bypass)packet.ready=true;
        if(action==MotionEvent.ACTION_CANCEL)stream.cancelled=true;
        drain(view);
        return true;
    }

    private String sample(Stream stream,long packet,MotionEvent event){
        int count=event.getPointerCount(),action=event.getActionMasked();
        int[] ids=new int[count];
        float[] positions=new float[count*4];
        for(int i=0;i<count;++i)ids[i]=event.getPointerId(i);
        int history=action==MotionEvent.ACTION_MOVE ? event.getHistorySize() : 0;
        for(int h=0;h<=history;++h){
            boolean current=h==history;
            for(int i=0;i<count;++i){
                positions[i*4]=current ? event.getX(i) : event.getHistoricalX(i,h);
                positions[i*4+1]=current ? event.getY(i) : event.getHistoricalY(i,h);
                positions[i*4+2]=current ? event.getPressure(i) : event.getHistoricalPressure(i,h);
                positions[i*4+3]=event.getToolType(i);
            }
            String error=bridge.sample(stream.root,stream.id,current ? packet : 0,action,
                    current ? ids[event.getActionIndex()] : -1,current ? event.getEventTime() : event.getHistoricalEventTime(h),ids,positions);
            if(error!=null)return error;
        }
        return null;
    }

    void decision(long streamId,long packetId,boolean cancelled){
        Stream stream=streams.get(streamId);
        if(stream==null)return;
        if(cancelled)stream.cancelled=true;
        else for(Packet packet:stream.packets)if(packet.id==packetId){packet.ready=true;break;}
        // A long-press timer can decide between Android input callbacks.
        if(stream.view!=submittingView)handler.post(()->drain(stream.view));
    }
    private void drain(View view){
        if(dispatching)return;
        ArrayDeque<Stream> queue=targets.get(view);
        if(queue==null)return;
        dispatching=true;
        try{
            while(!queue.isEmpty()){
                Stream stream=queue.peekFirst();
                if(stream.cancelled){
                    cancelAndroid(stream);
                    recyclePackets(stream);
                }else{
                    while(!stream.cancelled && !stream.packets.isEmpty() && stream.packets.peekFirst().ready){
                        MotionEvent event=stream.packets.removeFirst().event;
                        if(stream.lastDelivered!=null)stream.lastDelivered.recycle();
                        stream.lastDelivered=event;
                        stream.delivery.dispatch(event);
                    }
                    if(stream.cancelled)continue;
                }
                if(!stream.ended || !stream.packets.isEmpty())break;
                queue.removeFirst();forget(stream);
            }
            if(queue.isEmpty() && targets.get(view)==queue){targets.remove(view);view.removeOnAttachStateChangeListener(this);}
        }finally{dispatching=false;}
    }
    private void cancelAndroid(Stream stream){
        MotionEvent last=stream.lastDelivered;
        stream.lastDelivered=null;
        if(last!=null){
            try{
                if(last.getActionMasked()!=MotionEvent.ACTION_UP && last.getActionMasked()!=MotionEvent.ACTION_CANCEL){
                    last.setAction(MotionEvent.ACTION_CANCEL);stream.delivery.dispatch(last);
                }
            }finally{last.recycle();}
        }
    }
    private void abort(Stream stream){
        stream.cancelled=stream.ended=true;
        if(!stream.bypass){
            Runnable cancel=()->bridge.sample(stream.root,stream.id,0,MotionEvent.ACTION_CANCEL,-1,
                    android.os.SystemClock.uptimeMillis(),new int[0],new float[0]);
            if(submitting==0 && !dispatching)cancel.run();else handler.post(cancel);
        }
    }
    private static void recyclePackets(Stream stream){while(!stream.packets.isEmpty())stream.packets.removeFirst().event.recycle();}
    private void forget(Stream stream){
        streams.remove(stream.id);recyclePackets(stream);
        if(stream.lastDelivered!=null){stream.lastDelivered.recycle();stream.lastDelivered=null;}
    }
    @Override public void onViewDetachedFromWindow(View view){
        ArrayDeque<Stream> queue=targets.get(view);
        if(queue==null)return;
        for(Stream stream:queue)abort(stream);
        if(submitting!=0 || dispatching)handler.post(()->drain(view));else drain(view);
    }
    @Override public void onViewAttachedToWindow(View view){}
    void cancelAll(){
        for(View view:targets.keySet().toArray(new View[0]))onViewDetachedFromWindow(view);
    }
    void close(){closed=true;cancelAll();}
}
