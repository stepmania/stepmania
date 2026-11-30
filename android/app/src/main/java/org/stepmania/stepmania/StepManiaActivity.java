package org.stepmania.stepmania;

import android.app.NativeActivity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.PopupWindow;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Locale;

/**
 * Hosts libStepMania.so. The public methods here are called from native code
 * (src/archutils/Android/AndroidGlue.cpp) on the game thread.
 */
public class StepManiaActivity extends NativeActivity {
    private static final String TAG = "StepMania";

    private String mApkPath;
    private String mUserDataPath;
    private String mCachePath;
    private boolean mStorageReady;

    // Loading screen: a window over the game's surface, drawn by the UI thread, so it shows
    // (and the app stays responsive) while the game thread loads songs.
    private PopupWindow mLoadingWindow;
    private TextView mLoadingText;
    private ProgressBar mLoadingProgress;
    private volatile boolean mLoadingDone;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Resolve paths before the native thread starts asking for them.
        // The game data is read straight out of the APK's assets.
        mApkPath = getApplicationInfo().sourceDir;
        mUserDataPath = StoragePaths.userDataDir().getAbsolutePath();
        mCachePath = StoragePaths.cacheDir(this).getAbsolutePath();

        // Restored from Recents after storage access was revoked: let the
        // launcher explain. The native thread checks isStorageReady().
        mStorageReady = StoragePaths.hasStorageAccess(this);

        super.onCreate(savedInstanceState);

        if (!mStorageReady) {
            startActivity(new Intent(this, LauncherActivity.class));
            finish();
            return;
        }

        Window window = getWindow();
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = window.getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(lp);
        }
        hideSystemBars();

        createLoadingScreen();
        // The popup needs the window attached; post() runs once it is.
        window.getDecorView().post(this::showLoadingScreen);
    }

    @Override
    protected void onDestroy() {
        if (mLoadingWindow != null) {
            mLoadingWindow.dismiss();
        }
        super.onDestroy();
    }

    private void createLoadingScreen() {
        float density = getResources().getDisplayMetrics().density;
        int pad = (int) (32 * density);

        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        layout.setBackgroundColor(Color.BLACK);
        layout.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("StepMania");
        title.setTextColor(Color.WHITE);
        title.setTextSize(32);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);

        mLoadingText = new TextView(this);
        mLoadingText.setText("Loading…");
        mLoadingText.setTextColor(Color.LTGRAY);
        mLoadingText.setGravity(Gravity.CENTER);
        mLoadingText.setMaxLines(3);
        mLoadingText.setPadding(0, pad / 2, 0, pad / 2);
        layout.addView(mLoadingText, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        mLoadingProgress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        mLoadingProgress.setIndeterminate(true);
        layout.addView(mLoadingProgress, new LinearLayout.LayoutParams(
                (int) (320 * density), ViewGroup.LayoutParams.WRAP_CONTENT));

        // Not focusable or touchable: input still goes to the game's window.
        mLoadingWindow = new PopupWindow(layout,
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT, false);
        mLoadingWindow.setTouchable(false);
        mLoadingWindow.setClippingEnabled(false);
        mLoadingWindow.setAnimationStyle(0);
    }

    private void showLoadingScreen() {
        if (mLoadingDone || isFinishing() || isDestroyed()) {
            return;
        }
        try {
            mLoadingWindow.showAtLocation(getWindow().getDecorView(), Gravity.FILL, 0, 0);
        } catch (WindowManager.BadTokenException e) {
            Log.w(TAG, "Couldn't show the loading screen", e);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemBars();
        }
    }

    private void hideSystemBars() {
        Window window = getWindow();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false);
            WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.systemBars());
                controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            window.getDecorView().setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            | View.SYSTEM_UI_FLAG_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    // ---- Called from native code ------------------------------------------------------------

    /** Loading progress, as text and done/total (total <= 0 when unknown). UTF-8 bytes: song
     *  names needn't be valid modified UTF-8, which JNI's NewStringUTF insists on. */
    public void setLoadingStatus(byte[] text, int progress, int total) {
        String status = new String(text, StandardCharsets.UTF_8);
        runOnUiThread(() -> {
            if (mLoadingDone) {
                return;
            }
            if (!status.isEmpty()) {
                mLoadingText.setText(status);
            }
            if (total > 0) {
                mLoadingProgress.setIndeterminate(false);
                mLoadingProgress.setMax(total);
                mLoadingProgress.setProgress(progress);
            } else {
                mLoadingProgress.setIndeterminate(true);
            }
        });
    }

    /** The game has drawn its first frame. */
    public void hideLoadingScreen() {
        mLoadingDone = true;
        runOnUiThread(() -> mLoadingWindow.dismiss());
    }

    public boolean isStorageReady() {
        return mStorageReady;
    }

    public String getApkPath() {
        return mApkPath;
    }

    public String getUserDataPath() {
        return mUserDataPath;
    }

    public String getStepManiaCachePath() {
        return mCachePath;
    }

    public String getPreferredLanguage() {
        return Locale.getDefault().toLanguageTag();
    }

    public String getClipboardText() {
        ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        if (cm == null || !cm.hasPrimaryClip()) {
            return "";
        }
        ClipData clip = cm.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) {
            return "";
        }
        CharSequence text = clip.getItemAt(0).coerceToText(this);
        return text != null ? text.toString() : "";
    }

    /**
     * Game controllers as Android reports them: anything with a gamepad or joystick source.
     * This covers Xbox/PlayStation/Switch-style pads, arcade sticks, and USB dance pads, which
     * normally show up as generic HID joysticks.
     */
    public int[] getGameControllerDeviceIds() {
        int[] ids = InputDevice.getDeviceIds();
        int[] result = new int[ids.length];
        int count = 0;
        for (int id : ids) {
            InputDevice device = InputDevice.getDevice(id);
            if (device == null || device.isVirtual()) {
                continue;
            }
            int sources = device.getSources();
            if ((sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                    || (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
                result[count++] = id;
            }
        }
        return Arrays.copyOf(result, count);
    }

    /**
     * True for controllers with Android's standard gamepad layout (A/B/X/Y, D-pad, sticks), as
     * opposed to generic HID joysticks such as most dance pads, which report numbered buttons.
     */
    public boolean isStandardGamepad(int id) {
        InputDevice device = InputDevice.getDevice(id);
        return device != null && device.hasKeys(KeyEvent.KEYCODE_BUTTON_A)[0];
    }

    /** Vendor/product IDs and sources, logged when a controller is registered. */
    public String describeInputDevice(int id) {
        InputDevice device = InputDevice.getDevice(id);
        if (device == null) {
            return "unknown device";
        }
        return String.format(Locale.ROOT, "vendor %04x product %04x sources 0x%08x",
                device.getVendorId(), device.getProductId(), device.getSources());
    }

    public String getInputDeviceName(int id) {
        InputDevice device = InputDevice.getDevice(id);
        return device != null ? device.getName() : "";
    }

    /** Stable across reconnects (unlike the device ID), so a pad keeps its player slot. */
    public String getInputDeviceDescriptor(int id) {
        InputDevice device = InputDevice.getDevice(id);
        return device != null ? device.getDescriptor() : "";
    }

    public boolean openUrl(String url) {
        try {
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(intent);
            return true;
        } catch (Exception e) {
            Log.w(TAG, "Couldn't open " + url, e);
            return false;
        }
    }
}
