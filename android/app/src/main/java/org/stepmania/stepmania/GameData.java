package org.stepmania.stepmania;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetFileDescriptor;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Unpacks the game data archive (assets/gamedata.zip, built from Themes, NoteSkins, Data, ...)
 * into private storage. It's re-extracted whenever the APK is installed or updated.
 */
final class GameData {
    private static final String ASSET = "gamedata.zip";
    private static final String STAMP = ".stamp";

    interface ProgressListener {
        /** @param fraction 0..1 */
        void onProgress(float fraction);
    }

    private GameData() {}

    static boolean isCurrent(Context context) {
        File stamp = new File(StoragePaths.gameDataDir(context), STAMP);
        if (!stamp.isFile()) {
            return false;
        }
        try (InputStream in = new FileInputStream(stamp)) {
            byte[] buf = new byte[256];
            int n = in.read(buf);
            return n > 0 && new String(buf, 0, n, StandardCharsets.UTF_8).equals(currentStamp(context));
        } catch (IOException e) {
            return false;
        }
    }

    static void extract(Context context, ProgressListener listener) throws IOException {
        File dest = StoragePaths.gameDataDir(context);
        File tmp = new File(context.getFilesDir(), "gamedata.tmp");
        deleteRecursively(tmp);
        if (!tmp.mkdirs()) {
            throw new IOException("Couldn't create " + tmp);
        }
        String tmpCanonical = tmp.getCanonicalPath() + File.separator;

        long total;
        try (AssetFileDescriptor fd = context.getAssets().openFd(ASSET)) {
            total = fd.getLength();
        }

        byte[] buf = new byte[1 << 16];
        try (CountingInputStream counter = new CountingInputStream(context.getAssets().open(ASSET));
             ZipInputStream zip = new ZipInputStream(new BufferedInputStream(counter, 1 << 16))) {
            ZipEntry entry;
            float lastReported = -1;
            while ((entry = zip.getNextEntry()) != null) {
                File out = new File(tmp, entry.getName());
                if (!out.getCanonicalPath().startsWith(tmpCanonical)) {
                    throw new IOException("Bad path in game data: " + entry.getName());
                }
                if (entry.isDirectory()) {
                    out.mkdirs();
                    continue;
                }
                File parent = out.getParentFile();
                if (parent != null) {
                    parent.mkdirs();
                }
                try (OutputStream os = new FileOutputStream(out)) {
                    int n;
                    while ((n = zip.read(buf)) > 0) {
                        os.write(buf, 0, n);
                    }
                }
                float fraction = total > 0 ? (float) counter.count / total : 0;
                if (listener != null && fraction - lastReported >= 0.01f) {
                    lastReported = fraction;
                    listener.onProgress(Math.min(fraction, 1f));
                }
            }
        }

        try (OutputStream os = new FileOutputStream(new File(tmp, STAMP))) {
            os.write(currentStamp(context).getBytes(StandardCharsets.UTF_8));
        }

        deleteRecursively(dest);
        if (!tmp.renameTo(dest)) {
            throw new IOException("Couldn't move game data into place");
        }
        if (listener != null) {
            listener.onProgress(1f);
        }
    }

    private static String currentStamp(Context context) {
        try {
            PackageInfo info = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            return info.getLongVersionCode() + ":" + info.lastUpdateTime;
        } catch (PackageManager.NameNotFoundException e) {
            return "unknown";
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

    private static final class CountingInputStream extends FilterInputStream {
        long count;

        CountingInputStream(InputStream in) {
            super(in);
        }

        @Override
        public int read() throws IOException {
            int b = super.read();
            if (b >= 0) {
                count++;
            }
            return b;
        }

        @Override
        public int read(byte[] b, int off, int len) throws IOException {
            int n = super.read(b, off, len);
            if (n > 0) {
                count += n;
            }
            return n;
        }
    }
}
