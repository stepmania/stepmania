package org.stepmania.stepmania;

import android.Manifest;
import android.content.Context;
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
 * <li><b>User data</b> (Songs, Themes, NoteSkins, Save, Logs, ...): always a "StepMania" folder
 * at the top of shared storage, i.e. /sdcard/StepMania, so songs can be copied in over USB or
 * with a file manager and survive reinstalling. Android 11+ requires "All files access" for
 * that; {@link LauncherActivity} won't start the game without it.</li>
 * <li><b>Game data</b> (the bundled themes, noteskins and Data): read straight from the APK's
 * assets, mounted read-only underneath the user data.</li>
 * <li><b>Cache</b>: the song cache, in the app's cache directory.</li>
 * </ul>
 */
final class StoragePaths {
    static final String FOLDER_NAME = "StepMania";

    private StoragePaths() {}

    /** The user data folder: /sdcard/StepMania. */
    static File userDataDir() {
        return new File(Environment.getExternalStorageDirectory(), FOLDER_NAME);
    }

    static boolean hasStorageAccess(Context context) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return context.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    /** Creates the user data folder if needed; false if it isn't usable. */
    static boolean prepareUserDataDir() {
        File dir = userDataDir();
        if (!dir.isDirectory() && !dir.mkdirs()) {
            return false;
        }
        writeReadme(dir);
        return dir.canWrite();
    }

    /** Older builds unpacked the game data here; it's read from the APK now. */
    static void deleteUnpackedGameData(Context context) {
        File[] old = { new File(context.getFilesDir(), "gamedata"),
                new File(context.getFilesDir(), "gamedata.tmp") };
        for (File f : old) {
            if (f.exists()) {
                new Thread(() -> deleteRecursively(f), "DeleteOldGameData").start();
            }
        }
    }

    private static void deleteRecursively(File f) {
        File[] children = f.listFiles();
        if (children != null) {
            for (File child : children) {
                deleteRecursively(child);
            }
        }
        f.delete();
    }

    static File cacheDir(Context context) {
        File dir = new File(context.getCacheDir(), FOLDER_NAME);
        dir.mkdirs();
        return dir;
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
