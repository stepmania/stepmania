package org.stepmania.stepmania;

import android.Manifest;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Environment;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Where StepMania keeps its files.
 *
 * <ul>
 * <li><b>User data</b> (Songs, Themes, NoteSkins, Save, Logs, ...): a "StepMania" folder at the
 * top of shared storage, i.e. /sdcard/StepMania, so songs can be copied in over USB or with a
 * file manager and survive reinstalling. Android 11+ requires "All files access" for that; if
 * the user declines, the app-specific folder (Android/data/&lt;package&gt;/files) is used.</li>
 * <li><b>Game data</b> (the bundled themes, noteskins and Data): unpacked from the APK into
 * private storage and mounted read-only underneath the user data.</li>
 * <li><b>Cache</b>: the song cache, in the app's cache directory.</li>
 * </ul>
 */
final class StoragePaths {
    static final String FOLDER_NAME = "StepMania";

    private static final String PREFS = "stepmania";
    private static final String KEY_STORAGE_MODE = "storage_mode";
    static final String MODE_SHARED = "shared";
    static final String MODE_PRIVATE = "private";

    private StoragePaths() {}

    /** The designated folder on shared storage: /sdcard/StepMania. */
    static File sharedFolder() {
        return new File(Environment.getExternalStorageDirectory(), FOLDER_NAME);
    }

    /** Fallback: app-specific external storage, needing no permission. */
    static File privateFolder(Context context) {
        File dir = context.getExternalFilesDir(null);
        return dir != null ? dir : new File(context.getFilesDir(), "user");
    }

    static boolean hasSharedStorageAccess(Context context) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return context.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    /** The user's choice, or null if they haven't been asked yet. */
    static String getStorageMode(Context context) {
        return prefs(context).getString(KEY_STORAGE_MODE, null);
    }

    static void setStorageMode(Context context, String mode) {
        prefs(context).edit().putString(KEY_STORAGE_MODE, mode).apply();
    }

    static File userDataDir(Context context) {
        if (!MODE_PRIVATE.equals(getStorageMode(context)) && hasSharedStorageAccess(context)) {
            File shared = sharedFolder();
            if (shared.isDirectory() || shared.mkdirs()) {
                writeReadme(shared);
                return shared;
            }
        }
        File dir = privateFolder(context);
        dir.mkdirs();
        writeReadme(dir);
        return dir;
    }

    static File gameDataDir(Context context) {
        return new File(context.getFilesDir(), "gamedata");
    }

    static File cacheDir(Context context) {
        File dir = new File(context.getCacheDir(), FOLDER_NAME);
        dir.mkdirs();
        return dir;
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    private static void writeReadme(File dir) {
        File readme = new File(dir, "README.txt");
        if (readme.exists()) {
            return;
        }
        String text = "This is StepMania's data folder.\n\n"
                + "Songs/         Song packs: Songs/<Pack name>/<Song folder>/\n"
                + "Courses/       Courses (.crs)\n"
                + "Themes/        Additional themes\n"
                + "NoteSkins/     Additional noteskins: NoteSkins/<game>/<noteskin>/\n"
                + "Packages/      .smzip packages, loaded automatically\n"
                + "Save/          Preferences, profiles and key mappings\n"
                + "Logs/          log.txt and info.txt, useful for bug reports\n"
                + "Screenshots/   Screenshots\n\n"
                + "Restart StepMania (or use \"Reload Songs\") after adding songs.\n";
        try (FileOutputStream out = new FileOutputStream(readme)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (IOException ignored) {
            // Not important enough to fail over.
        }
    }
}
