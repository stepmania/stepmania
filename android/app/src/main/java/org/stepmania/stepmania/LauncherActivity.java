package org.stepmania.stepmania;

import android.Manifest;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Runs before the game: makes sure StepMania can use its data folder (/sdcard/StepMania), then
 * starts {@link StepManiaActivity}. Without storage access it explains why it's needed, every
 * launch, with a button to grant it. The game data itself needs no preparation: it's read
 * straight from the APK.
 */
public class LauncherActivity extends Activity {
    private static final String TAG = "StepMania";
    private static final int REQUEST_STORAGE = 1;

    private TextView mMessage;
    private LinearLayout mButtons;
    private boolean mLaunched;
    /** Android 10 and older: set once the permission dialog has been refused for good. */
    private boolean mOpenSettingsInstead;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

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

        mMessage = new TextView(this);
        mMessage.setTextColor(Color.LTGRAY);
        mMessage.setTextSize(16);
        mMessage.setGravity(Gravity.CENTER);
        mMessage.setMaxWidth((int) (560 * density));
        mMessage.setPadding(0, pad / 2, 0, pad / 2);
        mMessage.setVisibility(View.GONE);
        layout.addView(mMessage);

        mButtons = new LinearLayout(this);
        mButtons.setOrientation(LinearLayout.HORIZONTAL);
        mButtons.setGravity(Gravity.CENTER);
        mButtons.setVisibility(View.GONE);

        Button grant = new Button(this);
        grant.setText("Grant access");
        grant.setOnClickListener(v -> requestStorageAccess());
        mButtons.addView(grant);

        Button quit = new Button(this);
        quit.setText("Quit");
        quit.setOnClickListener(v -> finishAndRemoveTask());
        mButtons.addView(quit);

        layout.addView(mButtons);
        setContentView(layout);
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Also runs when coming back from the "All files access" settings page.
        proceed();
    }

    private void proceed() {
        if (mLaunched) {
            return;
        }
        String folder = StoragePaths.userDataDir().getAbsolutePath();
        if (!StoragePaths.hasStorageAccess(this)) {
            showMessage("StepMania keeps your songs, themes, noteskins, saves and logs in "
                    + folder + ", so you can add songs over USB or with a file manager, and "
                    + "they're kept if StepMania is uninstalled.\n\n"
                    + "Android needs you to allow StepMania to access files ("
                    + (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                            ? "\"All files access\"" : "the storage permission")
                    + ") before it can use that folder.", true);
            return;
        }
        if (!StoragePaths.prepareUserDataDir()) {
            showMessage("StepMania couldn't create or write to " + folder + ".\n\n"
                    + "Check that the device storage is available and not full, then "
                    + "open StepMania again.", false);
            return;
        }
        launchGame();
    }

    private void showMessage(String text, boolean canGrant) {
        mMessage.setText(text);
        mMessage.setVisibility(View.VISIBLE);
        mButtons.setVisibility(View.VISIBLE);
        mButtons.getChildAt(0).setVisibility(canGrant ? View.VISIBLE : View.GONE);
    }

    private void requestStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            // onResume() continues once the user comes back from Settings.
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (ActivityNotFoundException e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else if (mOpenSettingsInstead) {
            // "Don't ask again" was chosen: the permission can only be granted in Settings.
            startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    Uri.parse("package:" + getPackageName())));
        } else {
            requestPermissions(new String[] {
                    Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE }, REQUEST_STORAGE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] results) {
        if (!StoragePaths.hasStorageAccess(this)
                && !shouldShowRequestPermissionRationale(Manifest.permission.WRITE_EXTERNAL_STORAGE)) {
            mOpenSettingsInstead = true;
        }
        proceed();
    }

    private void launchGame() {
        mLaunched = true;
        Log.i(TAG, "User data folder: " + StoragePaths.userDataDir());
        StoragePaths.deleteUnpackedGameData(this);
        startActivity(new Intent(this, StepManiaActivity.class));
        overridePendingTransition(0, 0);
        finish();
    }
}
