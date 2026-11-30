package org.stepmania.stepmania;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.util.Log;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

/**
 * Runs before the game: asks where to keep user data (first launch only), unpacks the game data
 * after an install or update, then starts {@link StepManiaActivity}.
 */
public class LauncherActivity extends Activity {
    private static final String TAG = "StepMania";
    private static final int REQUEST_STORAGE = 1;

    private TextView mStatus;
    private ProgressBar mProgress;
    private boolean mBusy;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        layout.setBackgroundColor(Color.BLACK);
        int pad = (int) (32 * getResources().getDisplayMetrics().density);
        layout.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("StepMania");
        title.setTextColor(Color.WHITE);
        title.setTextSize(32);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);

        mStatus = new TextView(this);
        mStatus.setTextColor(Color.LTGRAY);
        mStatus.setGravity(Gravity.CENTER);
        mStatus.setPadding(0, pad / 2, 0, pad / 2);
        layout.addView(mStatus);

        mProgress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        mProgress.setMax(1000);
        mProgress.setVisibility(ProgressBar.INVISIBLE);
        layout.addView(mProgress, new LinearLayout.LayoutParams(
                (int) (320 * getResources().getDisplayMetrics().density),
                ViewGroup.LayoutParams.WRAP_CONTENT));

        setContentView(layout);
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Also runs when coming back from the "All files access" settings page.
        proceed();
    }

    private void proceed() {
        if (mBusy) {
            return;
        }
        if (StoragePaths.getStorageMode(this) == null && !StoragePaths.hasSharedStorageAccess(this)) {
            askWhereToStoreData();
            return;
        }
        if (!GameData.isCurrent(this)) {
            unpackGameData();
            return;
        }
        launchGame();
    }

    private void askWhereToStoreData() {
        mBusy = true;
        String sharedPath = StoragePaths.sharedFolder().getAbsolutePath();
        String privatePath = StoragePaths.privateFolder(this).getAbsolutePath();
        String message = "StepMania keeps songs, themes, noteskins, saves and logs in a data folder.\n\n"
                + "Recommended: " + sharedPath + " on your device storage. You can copy songs into it "
                + "over USB or with a file manager, and it's kept if StepMania is uninstalled. "
                + "This needs the \"All files access\" permission.\n\n"
                + "Alternatively: " + privatePath + ", which needs no permission but is deleted "
                + "when StepMania is uninstalled.";

        new AlertDialog.Builder(this, android.R.style.Theme_Material_Dialog_Alert)
                .setTitle("Where should StepMania keep its data?")
                .setMessage(message)
                .setCancelable(false)
                .setPositiveButton("Use " + sharedPath, (d, w) -> {
                    StoragePaths.setStorageMode(this, StoragePaths.MODE_SHARED);
                    mBusy = false;
                    requestSharedStorageAccess();
                })
                .setNegativeButton("Use app folder", (d, w) -> {
                    StoragePaths.setStorageMode(this, StoragePaths.MODE_PRIVATE);
                    mBusy = false;
                    proceed();
                })
                .show();
    }

    private void requestSharedStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            // onResume() continues once the user comes back from Settings,
            // falling back to the app folder if access wasn't granted.
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (ActivityNotFoundException e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[] {
                    Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE }, REQUEST_STORAGE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] results) {
        proceed();
    }

    private void unpackGameData() {
        mBusy = true;
        mStatus.setText("Preparing game data…");
        mProgress.setProgress(0);
        mProgress.setVisibility(ProgressBar.VISIBLE);

        new Thread(() -> {
            try {
                GameData.extract(this, fraction ->
                        runOnUiThread(() -> mProgress.setProgress((int) (fraction * 1000))));
                runOnUiThread(() -> {
                    mBusy = false;
                    proceed();
                });
            } catch (Exception e) {
                Log.e(TAG, "Unpacking game data failed", e);
                runOnUiThread(() -> {
                    mProgress.setVisibility(ProgressBar.INVISIBLE);
                    mStatus.setText("Couldn't unpack the game data: " + e.getMessage()
                            + "\n\nCheck that there's enough free storage and try again.");
                    mBusy = false;
                });
            }
        }, "UnpackGameData").start();
    }

    private void launchGame() {
        mBusy = true;
        Log.i(TAG, "User data folder: " + StoragePaths.userDataDir(this));
        startActivity(new Intent(this, StepManiaActivity.class));
        overridePendingTransition(0, 0);
        finish();
    }
}
