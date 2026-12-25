package org.unicon.app;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Why the app stopped the last time.  When it ended with an error, the
 * reason that Android kept, the C stack of a crash, and the end of what
 * the program wrote are left in stopped.txt, in the directory that the
 * program knows as UNICON_APPDATA.  The program may show or send the
 * file, and removes it.
 */
final class LastExit {

    private static final int TAIL = 6000, FRAMES = 40;

    private LastExit() {
    }

    /** Called before the program starts, which begins a new output.txt. */
    static void note(Activity activity) {
        File data = new File(activity.getFilesDir(), "data");
        String reason = null, output = tail(new File(data, "output.txt"));

        try {
            String version = version(activity);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
                reason = reason(activity);
            else if (output.contains("Run-time error"))
                reason = "ended with an error\n";
            if (reason == null || !(data.isDirectory() || data.mkdirs()))
                return;
            String text = version + ", " + Build.MANUFACTURER +
                " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE +
                "\n" + reason + "\n" + output;
            try (FileOutputStream f = new FileOutputStream(
                    new File(data, "stopped.txt"))) {
                f.write(text.getBytes(StandardCharsets.UTF_8));
            }
        } catch (Exception e) {
            android.util.Log.w("unicon", "no reason for the last exit", e);
        }
    }

    /**
     * The version that ran the last time, in words, and the one that runs
     * now if it is another.  The latter is kept for the next time.
     */
    private static String version(Activity activity)
            throws PackageManager.NameNotFoundException {
        SharedPreferences store =
            activity.getSharedPreferences("unicon", Context.MODE_PRIVATE);
        String last = store.getString("version", null), now =
            activity.getPackageManager()
                .getPackageInfo(activity.getPackageName(), 0).versionName;

        store.edit().putString("version", now).apply();
        if (now.equals(last))
            return "version " + now;
        return (last == null ? "a version before " : "version " + last +
            ", before ") + now;
    }

    /**
     * The newest exit that went wrong, in words, or null when none did
     * since this was asked before.
     */
    @android.annotation.TargetApi(Build.VERSION_CODES.R)
    private static String reason(Activity activity) throws IOException {
        ActivityManager manager = (ActivityManager)
            activity.getSystemService(Context.ACTIVITY_SERVICE);
        List<ApplicationExitInfo> exits =
            manager.getHistoricalProcessExitReasons(null, 0, 0);
        SharedPreferences store =
            activity.getSharedPreferences("unicon", Context.MODE_PRIVATE);
        long seen = store.getLong("exit", 0);
        String what = null;

        if (exits.isEmpty())
            return null;
        store.edit().putLong("exit", exits.get(0).getTimestamp()).apply();
        for (ApplicationExitInfo exit : exits) {        // the newest first
            if (exit.getTimestamp() <= seen)
                break;
            if ((what = wrong(exit)) != null)
                return words(exit, what);
        }
        return null;
    }

    /** What was wrong with an exit, or null. */
    @android.annotation.TargetApi(Build.VERSION_CODES.R)
    private static String wrong(ApplicationExitInfo exit) {
        // out of sight, any app may be stopped to make room
        boolean shown = exit.getImportance() <=
            ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE;
        switch (exit.getReason()) {
            case ApplicationExitInfo.REASON_EXIT_SELF:
                if (exit.getStatus() == 0)
                    return null;
                return "ended itself with status " + exit.getStatus();
            case ApplicationExitInfo.REASON_CRASH:
                return "crash in Java";
            case ApplicationExitInfo.REASON_CRASH_NATIVE:
                return "crash in C, signal " + exit.getStatus();
            case ApplicationExitInfo.REASON_ANR:
                return "did not answer the system";
            case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE:
                return "did not start";
            case ApplicationExitInfo.REASON_SIGNALED:
                if (!shown)
                    return null;
                return "stopped by signal " + exit.getStatus();
            case ApplicationExitInfo.REASON_LOW_MEMORY:
                if (!shown)
                    return null;
                return "stopped, the device had no memory left";
            case ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE:
                return "stopped, it used too much of the device";
            default:
                return null;
        }
    }

    @android.annotation.TargetApi(Build.VERSION_CODES.R)
    private static String words(ApplicationExitInfo exit, String what)
            throws IOException {
        StringBuilder s = new StringBuilder(what);
        s.append(new SimpleDateFormat("\nyyyy-MM-dd HH:mm:ss", Locale.US)
            .format(new Date(exit.getTimestamp())));
        s.append(", memory ").append(exit.getRss() / 1024).append(" MB\n");
        if (exit.getDescription() != null)
            s.append(exit.getDescription()).append('\n');
        try (InputStream in = exit.getTraceInputStream()) {
            if (in != null) {
                byte[] trace = read(in, 8 << 20);
                if (exit.getReason() == ApplicationExitInfo.REASON_CRASH_NATIVE)
                    new Tombstone(s).tell(trace);
                else
                    s.append(new String(trace, 0, Math.min(trace.length, TAIL),
                        StandardCharsets.UTF_8));
            }
        }
        return s.toString();
    }

    private static byte[] read(InputStream in, int most) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;

        while (out.size() < most && (n = in.read(buf)) > 0)
            out.write(buf, 0, n);
        return out.toByteArray();
    }

    private static String tail(File file) {
        try (FileInputStream in = new FileInputStream(file)) {
            long skip = file.length() - TAIL;
            if (skip > 0 && in.skip(skip) < skip)
                return "";
            return new String(read(in, 2 * TAIL), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return "";
        }
    }

    /**
     * The signal, the message and the C stack of the thread that crashed,
     * from the record of a crash in C that Android 12 and later give: a
     * protocol buffer, tombstone.proto in the Android sources.
     */
    private static final class Tombstone {
        private final StringBuilder out;
        private long tid;
        private boolean stack;

        Tombstone(StringBuilder s) {
            out = s;
        }

        void tell(byte[] b) {
            try {
                Fields f = new Fields(b, 0, b.length);
                while (f.next())
                    switch (f.number) {
                        case 6:  tid = f.value; break;
                        case 10: signal(f.message()); break;
                        case 14: out.append(f.text()).append('\n'); break;
                        case 16: thread(f.message()); break;
                    }
            } catch (RuntimeException e) {
                out.append("the record of the crash is not all read\n");
            }
            if (!stack)
                words(b);
        }

        /* the texts in it, when no stack was found */
        private void words(byte[] b) {
            int from = 0, most = out.length() + TAIL / 2;
            for (int i = 0; i <= b.length && out.length() < most; i++)
                if (i == b.length || b[i] < ' ' || b[i] == 127) {
                    if (i - from >= 5)
                        out.append(new String(b, from, i - from,
                            StandardCharsets.US_ASCII)).append('\n');
                    from = i + 1;
                }
        }

        private void signal(Fields f) {
            while (f.next())
                switch (f.number) {
                    case 2: case 4: out.append(f.text()).append(' '); break;
                    case 9: out.append("at 0x")
                               .append(Long.toHexString(f.value)); break;
                }
            out.append('\n');
        }

        /* an entry of the map of threads: the number, and the thread */
        private void thread(Fields f) {
            long id = 0;
            while (f.next())
                if (f.number == 1)
                    id = f.value;
                else if (f.number == 2 && id == tid) {
                    Fields t = f.message();
                    int n = 0;
                    while (t.next())
                        if (t.number == 2)
                            out.append("thread ").append(t.text()).append('\n');
                        else if (t.number == 4 && n < FRAMES)
                            frame(n++, t.message());
                }
        }

        private void frame(int n, Fields f) {
            String function = "", file = "", id = "";
            long pc = 0, offset = 0;
            stack = true;
            while (f.next())
                switch (f.number) {
                    case 1: pc = f.value; break;
                    case 4: function = f.text(); break;
                    case 5: offset = f.value; break;
                    case 6: file = f.text(); break;
                    case 8: id = f.text(); break;
                }
            out.append('#').append(n).append(' ')
               .append(Long.toHexString(pc)).append(' ')
               .append(file.substring(file.lastIndexOf('/') + 1));
            if (!function.isEmpty())
                out.append(' ').append(function).append('+').append(offset);
            if (n == 0 && !id.isEmpty())
                out.append(" build ").append(id);
            out.append('\n');
        }
    }

    /** The fields of a message in a protocol buffer, one after another. */
    private static final class Fields {
        private final byte[] b;
        private int at, start;
        private final int end;
        int number;
        long value;             // or the length of a message or a string

        Fields(byte[] bytes, int from, int to) {
            b = bytes;
            at = from;
            end = to;
        }

        private long varint() {
            long v = 0;
            for (int shift = 0; shift < 64; shift += 7) {
                byte c = b[at++];
                v |= (long) (c & 0x7f) << shift;
                if (c >= 0)
                    break;
            }
            return v;
        }

        boolean next() {
            if (at >= end)
                return false;
            long key = varint();
            number = (int) (key >>> 3);
            switch ((int) (key & 7)) {
                case 0:
                    value = varint();
                    break;
                case 1:
                    at += 8;
                    break;
                case 2:
                    value = varint();
                    start = at;
                    at += (int) value;
                    break;
                case 5:
                    at += 4;
                    break;
                default:
                    throw new IllegalStateException();
            }
            return true;
        }

        Fields message() {
            return new Fields(b, start, start + (int) value);
        }

        String text() {
            return new String(b, start, (int) value, StandardCharsets.UTF_8);
        }
    }
}
