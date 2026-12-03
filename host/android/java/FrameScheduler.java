package local.ios.host;

import android.app.Activity;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.Looper;
import android.os.Build;
import android.view.Choreographer;
import android.view.Display;
import android.view.Surface;
import java.util.function.Consumer;

final class FrameScheduler implements Choreographer.FrameCallback, DisplayManager.DisplayListener {
    private final Activity activity;
    private final Consumer<String> failure;
    private final DisplayManager displays;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private boolean enabled, foreground = true, pending,closed;
    private double refreshRate;
    private Surface surface;
    private float requestedRate, compatibleRate, appliedRate=-1;
    private static native String frame(long timestamp, double refreshRate);

    FrameScheduler(Activity activity, Consumer<String> failure) {
        this.activity = activity;
        this.failure = failure;
        displays = activity.getSystemService(DisplayManager.class);
        refreshDisplay();
        if (displays != null) displays.registerDisplayListener(this, mainHandler);
    }

    void active(boolean value,float rate) { mainHandler.post(() -> { if(closed)return;enabled=value;requestedRate=rate;refreshDisplay();update(); }); }
    void surface(Surface value) { surface=value;appliedRate=-1;update(); }
    void foreground(boolean value) {
        if (Looper.myLooper() == Looper.getMainLooper()) { foreground = value; if(value)refreshDisplay(); update(); }
        else mainHandler.post(() -> { foreground = value; if(value)refreshDisplay(); update(); });
    }

    private static boolean supportsRate(float refresh, float rate) {
        int divisor = Math.round(refresh / rate);
        return divisor > 0 && Math.abs(refresh / divisor - rate) <= rate * 0.002f;
    }

    void refreshDisplay() {
        if (closed) return;
        Display display = activity.getWindowManager().getDefaultDisplay();
        refreshRate = display.getRefreshRate();
        compatibleRate = 0;
        if (requestedRate <= 0) return;
        Display.Mode current = display.getMode();
        if (supportsRate(current.getRefreshRate(), requestedRate)) {
            compatibleRate = requestedRate;
            return;
        }
        for (Display.Mode mode : display.getSupportedModes()) {
            if (mode.getPhysicalWidth() == current.getPhysicalWidth() &&
                mode.getPhysicalHeight() == current.getPhysicalHeight() &&
                supportsRate(mode.getRefreshRate(), requestedRate)) {
                compatibleRate = requestedRate;
                return;
            }
        }
        // An incompatible vote can throttle callbacks (e.g. to 55 Hz for a
        // 60 Hz request on a 165 Hz display). Let CADisplayLink pace itself.
    }
    @Override public void onDisplayAdded(int id) { refreshDisplay(); update(); }
    @Override public void onDisplayRemoved(int id) { refreshDisplay(); update(); }
    @Override public void onDisplayChanged(int id) { refreshDisplay(); update(); }

    private void update() {
        float rate=enabled && foreground && !closed ? compatibleRate : 0;
        if(Build.VERSION.SDK_INT>=30 && surface!=null && surface.isValid() && appliedRate!=rate) {
            try {
                if(Build.VERSION.SDK_INT>=31)surface.setFrameRate(rate,Surface.FRAME_RATE_COMPATIBILITY_DEFAULT,Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS);
                else surface.setFrameRate(rate,Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
            } catch(IllegalArgumentException | IllegalStateException unavailable) {
                // A frame-rate vote is optional; display callbacks still provide timing.
            }
            appliedRate=rate;
        }
        if (!closed && enabled && foreground && !pending) {
            pending = true;
            Choreographer.getInstance().postFrameCallback(this);
        } else if ((closed || !enabled || !foreground) && pending) {
            Choreographer.getInstance().removeFrameCallback(this);
            pending = false;
        }
    }

    @Override public void doFrame(long timestamp) {
        pending = false;
        if (closed || !enabled || !foreground) return;
        String error = frame(timestamp, refreshRate);
        if (error != null) { enabled = false; failure.accept(error); }
        update();
    }
    void close(){closed=true;enabled=false;update();surface=null;if(displays!=null)displays.unregisterDisplayListener(this);mainHandler.removeCallbacksAndMessages(null);}
}
