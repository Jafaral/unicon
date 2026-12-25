package org.unicon.app;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.os.FileObserver;
import android.provider.MediaStore;
import android.webkit.MimeTypeMap;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;

/**
 * Puts the pictures that the program writes to the directory that it
 * knows as UNICON_PICTURES among the user's pictures, in an album with
 * the app's name, and removes them from the directory.  An app needs no
 * permission to add pictures of its own.
 */
final class Pictures extends FileObserver {

    // it works only as long as something refers to it
    private static Pictures observer;

    private final Context context;
    private final File from;

    private Pictures(Context context, File from) {
        super(from, CLOSE_WRITE | MOVED_TO);
        this.context = context;
        this.from = from;
    }

    /** Called before the program starts. */
    static void watch(Context context) {
        File from = new File(context.getFilesDir(), "pictures");

        if (observer != null || !(from.isDirectory() || from.mkdirs()))
            return;
        observer = new Pictures(context.getApplicationContext(), from);
        observer.startWatching();
        // those that the app had no time for before it ended
        final String[] left = from.list();
        if (left != null && left.length > 0)
            new Thread() {
                @Override
                public void run() {
                    for (String name : left)
                        observer.add(name);
                }
            }.start();
    }

    @Override
    public void onEvent(int event, String name) {
        if (name != null)
            add(name);
    }

    private synchronized void add(String name) {
        File file = new File(from, name);
        String type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(
            name.substring(name.lastIndexOf('.') + 1).toLowerCase(Locale.US));

        if (type == null || !type.startsWith("image/") || !file.isFile() ||
            file.length() == 0)
            return;

        ContentResolver store = context.getContentResolver();
        ContentValues about = new ContentValues();
        about.put(MediaStore.Images.Media.DISPLAY_NAME, name);
        about.put(MediaStore.Images.Media.MIME_TYPE, type);
        about.put(MediaStore.Images.Media.RELATIVE_PATH,
            Environment.DIRECTORY_PICTURES + "/" + album());
        about.put(MediaStore.Images.Media.IS_PENDING, 1);
        Uri to = null;
        try {
            to = store.insert(MediaStore.Images.Media.getContentUri(
                MediaStore.VOLUME_EXTERNAL_PRIMARY), about);
            if (to == null)
                throw new IOException("no place for it");
            copy(file, store.openOutputStream(to));
            about.clear();
            about.put(MediaStore.Images.Media.IS_PENDING, 0);
            store.update(to, about, null, null);
            file.delete();
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("unicon", "cannot keep the picture " + name, e);
            if (to != null)
                store.delete(to, null, null);
        }
    }

    private static void copy(File file, OutputStream stream)
            throws IOException {
        byte[] buf = new byte[65536];
        int n;

        try (InputStream in = new FileInputStream(file);
             OutputStream out = stream) {
            while ((n = in.read(buf)) > 0)
                out.write(buf, 0, n);
        }
    }

    private String album() {
        CharSequence label = context.getApplicationInfo()
            .loadLabel(context.getPackageManager());
        String name = label.toString().replaceAll("[/\\\\:*?\"<>|]", " ").trim();
        return name.isEmpty() ? "Unicon" : name;
    }
}
