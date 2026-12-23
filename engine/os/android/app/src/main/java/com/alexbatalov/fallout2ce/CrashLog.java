package com.alexbatalov.fallout2ce;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Comparator;
import java.util.Date;
import java.util.Locale;

final class CrashLog {
    private static final String TAG = "F2CrashLog";
    static final String CONTACT_EMAIL = "woden3702@gmail.com";
    static final String JAVA_CRASH_PENDING_FILE = "java_crash_pending.txt";
    private static final int MAX_ARCHIVED_FILES = 10;
    private static final int MAX_TAIL_BYTES = 64 * 1024;

    private static volatile boolean installed = false;
    private static volatile Thread.UncaughtExceptionHandler previousHandler = null;

    private CrashLog() {
    }

    static synchronized void install(Context context) {
        if (installed) {
            return;
        }
        final Context appContext = context.getApplicationContext() != null ? context.getApplicationContext() : context;
        // Ensure log directories exist proactively on startup.
        privateLogsFolder(appContext);
        publicLogsFolder(appContext);

        final Thread.UncaughtExceptionHandler current = Thread.getDefaultUncaughtExceptionHandler();
        previousHandler = current;
        Thread.setDefaultUncaughtExceptionHandler((thread, throwable) -> {
            try {
                writeJavaCrash(appContext, thread, throwable);
            } catch (Throwable ignored) {
                // Never mask original uncaught exception.
            }
            if (previousHandler != null) {
                previousHandler.uncaughtException(thread, throwable);
            }
        });
        installed = true;
    }

    static File privateLogsFolder(Context context) {
        File base = context.getExternalFilesDir(null);
        if (base == null) {
            base = context.getFilesDir();
        }
        File dir = new File(base, "logs");
        if (!dir.exists()) {
            //noinspection ResultOfMethodCallIgnored
            dir.mkdirs();
        }
        return dir;
    }

    static File publicLogsFolder(Context context) {
        File[] mediaDirs = context.getExternalMediaDirs();
        if (mediaDirs != null && mediaDirs.length > 0 && mediaDirs[0] != null
                && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(mediaDirs[0]))) {
            File dir = new File(mediaDirs[0], "logs");
            if (dir.exists() || dir.mkdirs()) {
                return dir;
            }
        }
        return null;
    }

    static void writeHangReport(Context context, String reportText) {
        if (reportText == null || reportText.isEmpty()) {
            return;
        }
        String content = buildHeader(context, "HANG / ANR WATCHDOG") + "\n" + reportText + "\n";
        String stamp = timestamp();
        writeToLogs(context, "hang_" + stamp + ".log", content, "hang_");
        writeToLogs(context, "hang_latest.log", content, null);
    }

    static String buildFullDiagnosticText(Context context, String reportText, String category, String userNote) {
        StringBuilder sb = new StringBuilder();
        sb.append(buildHeader(context, "DIAGNOSTIC SNAPSHOT"));
        if (category != null && !category.trim().isEmpty()) {
            sb.append("Category: ").append(category.trim()).append("\n");
        }
        if (userNote != null && !userNote.trim().isEmpty()) {
            sb.append("\n=== PLAYER NOTE ===\n").append(userNote.trim()).append("\n");
        }
        if (reportText != null && !reportText.isEmpty()) {
            sb.append("\n=== CURRENT REPORT ===\n").append(reportText.trim()).append("\n");
        }
        appendLogTail(sb, "session_latest.log", new File(privateLogsFolder(context), "session_latest.log"));
        appendLogTail(sb, "session_prev.log", new File(privateLogsFolder(context), "session_prev.log"));
        appendLogTail(sb, "crash_latest.log", new File(privateLogsFolder(context), "crash_latest.log"));
        appendLogTail(sb, "hang_latest.log", new File(privateLogsFolder(context), "hang_latest.log"));
        return sb.toString();
    }

    static File createDiagnosticSnapshot(Context context, String reportText) {
        String fileName = "diagnostic_" + timestamp() + ".log";
        String text = buildFullDiagnosticText(context, reportText, null, null);
        File privateFile = writeToLogs(context, fileName, text, "diagnostic_");
        writeToLogs(context, "diagnostic_latest.log", text, null);
        return privateFile;
    }

    static void shareDiagnosticReport(Activity activity, String reportText) {
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            return;
        }
        final Context appContext = activity.getApplicationContext() != null ? activity.getApplicationContext() : activity;
        new Thread(() -> {
            File snapshot = createDiagnosticSnapshot(appContext, reportText);
            if (snapshot == null || !snapshot.isFile()) {
                Log.w(TAG, "Failed to create diagnostic snapshot");
                return;
            }
            activity.runOnUiThread(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) {
                    return;
                }
                launchShareChooser(activity, snapshot, reportText);
            });
        }, "crashlog-share").start();
    }

    private static void launchShareChooser(Activity activity, File snapshot, String reportText) {
        String authority = activity.getPackageName() + ".logs";
        Uri streamUri = Uri.parse("content://" + authority + "/" + snapshot.getName());
        Intent share = new Intent(Intent.ACTION_SEND);
        share.setType("text/plain");
        share.putExtra(Intent.EXTRA_EMAIL, new String[] { CONTACT_EMAIL });
        share.putExtra(Intent.EXTRA_SUBJECT, "Fallout 2 Handheld Diagnostic Log (" + Build.MODEL + ")");
        String summary = (reportText != null && !reportText.isEmpty())
            ? reportText
            : "Fallout 2 Handheld offline diagnostic log attached.";
        share.putExtra(Intent.EXTRA_TEXT, summary);
        share.putExtra(Intent.EXTRA_STREAM, streamUri);
        share.setClipData(ClipData.newRawUri("diagnostic_log", streamUri));
        share.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);

        Intent chooser = Intent.createChooser(share, activity.getString(R.string.share_logs_chooser));
        chooser.setClipData(ClipData.newRawUri("diagnostic_log", streamUri));
        chooser.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            activity.startActivity(chooser);
        } catch (ActivityNotFoundException e) {
            Log.w(TAG, "No share handler", e);
        }
    }

    private static void writeJavaCrash(Context context, Thread thread, Throwable throwable) {
        String stack = Log.getStackTraceString(throwable);
        StringBuilder full = new StringBuilder();
        full.append(buildHeader(context, "JAVA UNCAUGHT EXCEPTION"));
        full.append("Thread: ").append(thread != null ? thread.getName() : "unknown").append("\n");
        full.append("Exception: ").append(throwable != null ? throwable.toString() : "unknown").append("\n\n");
        full.append(stack).append("\n");
        appendLogTail(full, "session_latest.log", new File(privateLogsFolder(context), "session_latest.log"));

        String stamp = timestamp();
        String text = full.toString();
        writeToLogs(context, "java_crash_" + stamp + ".log", text, "java_crash_");
        writeToLogs(context, "crash_latest.log", text, null);

        // Concise summary in private logs folder for C++ errorReportStart() on next launch.
        StringBuilder pending = new StringBuilder();
        pending.append("Java crash on thread ").append(thread != null ? thread.getName() : "?").append("\n");
        String[] lines = stack.split("\n");
        for (int i = 0; i < Math.min(lines.length, 8); i++) {
            String trimmed = lines[i].trim();
            if (!trimmed.isEmpty()) {
                pending.append("Stack: ").append(trimmed).append("\n");
            }
        }
        File dir = privateLogsFolder(context);
        writeUtf8File(new File(dir, JAVA_CRASH_PENDING_FILE), pending.toString());
    }

    private static File writeToLogs(Context context, String fileName, String content, String prunePrefix) {
        File privateDir = privateLogsFolder(context);
        File primary = new File(privateDir, fileName);
        writeUtf8File(primary, content);
        if (prunePrefix != null) {
            pruneOldFiles(privateDir, prunePrefix, MAX_ARCHIVED_FILES);
        }

        File publicDir = publicLogsFolder(context);
        if (publicDir != null && !publicDir.equals(privateDir)) {
            File mirror = new File(publicDir, fileName);
            writeUtf8File(mirror, content);
            if (prunePrefix != null) {
                pruneOldFiles(publicDir, prunePrefix, MAX_ARCHIVED_FILES);
            }
        }
        return primary;
    }

    private static void appendLogTail(StringBuilder out, String label, File file) {
        if (file == null || !file.isFile() || file.length() == 0) {
            return;
        }
        byte[] data = readTailBytes(file, MAX_TAIL_BYTES);
        if (data.length == 0) {
            return;
        }
        out.append("\n=== ").append(label).append(" (last ").append(data.length).append(" bytes) ===\n");
        out.append(new String(data, StandardCharsets.UTF_8));
        if (data[data.length - 1] != '\n') {
            out.append('\n');
        }
    }

    static byte[] readTailBytes(File file, int maxBytes) {
        if (file == null || maxBytes <= 0) {
            return new byte[0];
        }
        try (RandomAccessFile raf = new RandomAccessFile(file, "r")) {
            long len = raf.length();
            if (len <= 0) {
                return new byte[0];
            }
            long start = len > maxBytes ? len - maxBytes : 0L;
            if (start > 0) {
                raf.seek(start);
            }
            int limit = (int) Math.min(len - start, maxBytes);
            byte[] buf = new byte[limit];
            int total = 0;
            while (total < limit) {
                int n = raf.read(buf, total, limit - total);
                if (n <= 0) {
                    break;
                }
                total += n;
            }
            int trimStart = 0;
            if (start > 0) {
                // Skip leading UTF-8 continuation bytes (0x80..0xBF) so a
                // truncated tail never splits a multi-byte character.
                while (trimStart < total && (buf[trimStart] & 0xC0) == 0x80) {
                    trimStart++;
                }
            }
            if (trimStart == 0 && total == buf.length) {
                return buf;
            }
            if (trimStart >= total) {
                return new byte[0];
            }
            return Arrays.copyOfRange(buf, trimStart, total);
        } catch (IOException e) {
            return new byte[0];
        }
    }

    private static String buildHeader(Context context, String kind) {
        String version = BuildConfig.VERSION_NAME;
        long code = BuildConfig.VERSION_CODE;
        try {
            PackageInfo pi = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            if (pi != null && pi.versionName != null) {
                version = pi.versionName;
            }
        } catch (PackageManager.NameNotFoundException ignored) {
        }
        return "========================================\n"
            + "Fallout 2 Handheld Offline Log: " + kind + "\n"
            + "Time: " + new SimpleDateFormat("yyyy-MM-dd HH:mm:ss Z", Locale.US).format(new Date()) + "\n"
            + "Version: " + version + " (" + code + "), Repo: " + UpdateRelease.RELEASE_REPOSITORY + "\n"
            + "Device: " + Build.MANUFACTURER + " " + Build.MODEL + " (Android " + Build.VERSION.RELEASE + " API " + Build.VERSION.SDK_INT + ")\n"
            + "PID: " + android.os.Process.myPid() + "\n"
            + "========================================\n";
    }

    private static String timestamp() {
        return new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
    }

    static void writeUtf8File(File file, String content) {
        if (file == null) {
            return;
        }
        File parent = file.getParentFile();
        if (parent != null && !parent.isDirectory()) {
            //noinspection ResultOfMethodCallIgnored
            parent.mkdirs();
        }
        String suffix = "." + Long.toHexString(System.nanoTime()) + "." + Thread.currentThread().getId() + ".tmp";
        File tmp = new File(parent, file.getName() + suffix);
        try {
            try (FileOutputStream out = new FileOutputStream(tmp)) {
                out.write(content.getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            if (!tmp.renameTo(file)) {
                File backup = new File(parent, file.getName() + ".bak");
                boolean movedOld = file.exists() && file.renameTo(backup);
                if (tmp.renameTo(file)) {
                    if (movedOld) {
                        //noinspection ResultOfMethodCallIgnored
                        backup.delete();
                    }
                } else {
                    if (movedOld && !file.exists()) {
                        //noinspection ResultOfMethodCallIgnored
                        backup.renameTo(file);
                    }
                    throw new IOException("can't replace " + file);
                }
            }
        } catch (IOException e) {
            //noinspection ResultOfMethodCallIgnored
            tmp.delete();
            try {
                Log.w(TAG, "Failed writing " + file, e);
            } catch (RuntimeException ignored) {
                // Pure JVM unit tests stub android.util.Log.
            }
        }
    }

    private static void pruneOldFiles(File dir, String prefix, int keepCount) {
        File[] matches = dir.listFiles((d, name) -> name.startsWith(prefix) && name.endsWith(".log") && !name.endsWith("_latest.log"));
        if (matches == null || matches.length <= keepCount) {
            return;
        }
        Arrays.sort(matches, Comparator.comparingLong(File::lastModified));
        for (int i = 0; i < matches.length - keepCount; i++) {
            //noinspection ResultOfMethodCallIgnored
            matches[i].delete();
        }
    }
}
