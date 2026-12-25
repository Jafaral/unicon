package org.unicon.app;

import android.annotation.TargetApi;
import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.WindowManager;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import org.libsdl.app.SDLActivity;

/**
 * The activity of a packaged Unicon program: SDL's activity, which
 * loads libSDL3.so and libmain.so and calls the host program's main().
 * It adds five things.  Where the app was built with unicon.immersive,
 * the system's status and navigation bars are hidden while the app has
 * the focus, and a swipe from the edge shows them for a moment.  And it
 * asks for the highest refresh rate of the display, as Android may show
 * an app that does not ask at 60 Hz; the system's settings, such as
 * power saving, still have the last word.  LastExit keeps the reason
 * when the app ended with an error, and Pictures shows the user the
 * pictures that the program makes.  The back button and the back gesture
 * reach the program as a key; Android 13 and later say so in a new way,
 * which SDL does not know yet.
 */
public class UniconActivity extends SDLActivity
        implements SurfaceHolder.Callback {

    private boolean immersive() {
        // by name: this class is compiled before the app's resources are
        int id = getResources().getIdentifier("unicon_immersive", "bool",
            getPackageName());
        return id != 0 && getResources().getBoolean(id);
    }

    private void hideSystemBars() {
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    /** The display's fastest mode with the size that it has now. */
    private Display.Mode fastest() {
        Display display = getWindowManager().getDefaultDisplay();
        Display.Mode now = display.getMode(), best = now;

        for (Display.Mode m : display.getSupportedModes())
            if (m.getPhysicalWidth() == now.getPhysicalWidth() &&
                m.getPhysicalHeight() == now.getPhysicalHeight() &&
                m.getRefreshRate() > best.getRefreshRate())
                best = m;
        return best;
    }

    /** Apart, as Android 12 and earlier have none of its classes. */
    @TargetApi(Build.VERSION_CODES.TIRAMISU)
    private static final class Back implements OnBackInvokedCallback {
        static void listen(Activity activity) {
            activity.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT, new Back());
        }

        @Override
        public void onBackInvoked() {
            onNativeKeyDown(KeyEvent.KEYCODE_BACK);
            onNativeKeyUp(KeyEvent.KEYCODE_BACK);
        }
    }

    /*
     * A back button that is a key reaches Back too, and is no second key
     * for the program.
     */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK &&
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU)
            return true;
        return super.dispatchKeyEvent(event);
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        LastExit.note(this);
        Pictures.watch(this);
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU)
            Back.listen(this);
        if (immersive())
            hideSystemBars();
        WindowManager.LayoutParams attributes = getWindow().getAttributes();
        attributes.preferredDisplayModeId = fastest().getModeId();
        getWindow().setAttributes(attributes);
        if (mSurface != null)
            mSurface.getHolder().addCallback(this);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format,
                               int width, int height) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
            holder.getSurface().setFrameRate(fastest().getRefreshRate(),
                Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && immersive())
            hideSystemBars();
    }
}
