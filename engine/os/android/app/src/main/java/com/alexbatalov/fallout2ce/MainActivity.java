package com.alexbatalov.fallout2ce;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.BroadcastReceiver;
import android.content.Intent;
import android.content.Context;
import android.content.IntentFilter;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.content.res.Configuration;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.Window;
import android.view.WindowInsets;

import org.libsdl.app.SDLActivity;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.List;

public class MainActivity extends SDLActivity {
    private static final String TAG = "Fallout2";
    private static final int MAX_SMALL_TEXT_BYTES = 1024 * 1024;
    // Cached display cutout safe insets (left, top, right, bottom) updated on
    // the UI thread so SDL's thread never queries View.getRootWindowInsets().
    private static volatile int[] cachedSafeInsets = new int[4];
    // Cached DisplayMetrics.density updated in onCreate / onConfigurationChanged
    // so SDL's thread gets live runtime density (even across wm size/density overrides).
    private static volatile float cachedDisplayDensity = 0.0f;
    private boolean noExit = false;
    private boolean activityResumed = false;
    // The game played: its folder and its private one (Games.java).
    private Games.Game game;
    // The game's hang watchdog (error_report.h): the game runs on SDL's
    // thread, so the system's "isn't responding" never sees it stop. Looked
    // at every few seconds while the game is in front.
    private static final long WATCH_INTERVAL_MS = 5000;
    private final Handler watchHandler = new Handler(Looper.getMainLooper());
    private final HangWatchdog watchdog = new HangWatchdog();
    private android.app.AlertDialog hangDialog;
    private final Runnable watch = new Runnable() {
        @Override
        public void run() {
            long state;
            try {
                state = nativeWatchState();
            } catch (UnsatisfiedLinkError e) {
                return;
            }
            boolean stalled = watchdog.stalled(SystemClock.uptimeMillis(), state);
            if (hangDialog != null && hangDialog.isShowing()) {
                // It came back by itself.
                if (!stalled) {
                    hangDialog.dismiss();
                }
            } else if (stalled) {
                showHang(HangWatchdog.loading(state));
            }
            watchHandler.postDelayed(this, WATCH_INTERVAL_MS);
        }
    };
    // The list of games or the import screen closes the game (GameProcess):
    // as on Exit, the marks of the run removed.
    private final BroadcastReceiver closeReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            try {
                nativeClosing();
            } catch (UnsatisfiedLinkError ignored) {
                // The game didn't start.
            }
            finish();
        }
    };
    private final BroadcastReceiver updateReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            UpdateManager.installResult(MainActivity.this, intent);
        }
    };

    @Override
    protected void attachBaseContext(Context newBase) {
        super.attachBaseContext(AppLanguage.wrap(newBase));
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        CrashLog.install(this);
        // The game played (Games.java: an earlier build's game moved into
        // its folder first).
        try {
            game = Games.current(this);
        } catch (IOException e) {
            throw new IllegalStateException("games' folders: " + e.getMessage(), e);
        }
        final File gameFolder = game.folder;
        // A replacement of the game's files cut short (the app died while
        // moving them in): finished before the game reads them.
        if (GameFiles.isCommitPending(gameFolder)) {
            try {
                GameFiles.finish(gameFolder);
            } catch (IOException e) {
                e.printStackTrace();
            }
        }
        // The same for an import of saves.
        if (GameSaves.isCommitPending(gameFolder)) {
            try {
                GameSaves.finish(gameFolder);
            } catch (IOException e) {
                e.printStackTrace();
            }
        }
        // A game imported before its config's music folders were fixed on
        // import (a computer's paths: no music).
        try {
            GameImport.fixConfig(GameFiles.configFile(gameFolder));
        } catch (IOException e) {
            e.printStackTrace();
        }
        // The engine's bundled read-only data (ce.dat: fonts, UI text, walkthrough,
        // touch art): store in private internal storage (native ext4/f2fs, zero
        // Android Scoped Storage FUSE) with external app storage as fallback.
        File internalDir = getFilesDir();
        if (!installBundledFiles(internalDir)) {
            File externalDir = getExternalFilesDir(null);
            if (externalDir != null && !externalDir.equals(internalDir)) {
                installBundledFiles(externalDir);
            }
        }

        UpdateManager.initialize(this);
        FeedbackManager.initialize(this);
        registerUpdateReceiver();
        super.onCreate(savedInstanceState);
        updateDisplayDensity();

        // Not this game: the list of games (the game failed at its last
        // start, or isn't there while others are), or the import screen
        // (no game at all, or copied in part).
        Intent other = otherScreen(gameFolder);
        if (other != null) {
            startActivity(other);
            noExit = true;
            finish();
            return;
        }

        installSafeInsetsListener();

        // Played now (the list of games: the one played last first).
        try {
            Games.setCurrent(this, game.id);
        } catch (IOException e) {
            Log.w(TAG, "start not counted", e);
        }

        // A start under way until the game's menu (game_card.cc removes it).
        File starting = Games.startingMark(this);
        if (starting != null) {
            try (OutputStream out = new FileOutputStream(starting)) {
                out.write((game.id + "\n").getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                Log.w(TAG, "start not marked", e);
            }
        }
    }

    // Where to go instead of the game, null: the game.
    private Intent otherScreen(File gameFolder) {
        // This game's start that didn't reach its menu. The mark of another
        // game's (it failed, then this one was added or chosen) isn't this
        // one's failure: it was blamed on the game started next.
        File mark = Games.startingMark(this);
        boolean failed = mark != null && mark.isFile() && game.id.equals(readText(mark).trim());
        boolean installed = GameImport.isInstalled(gameFolder);
        if (failed || !installed) {
            try {
                if (!Games.list(this).isEmpty()) {
                    return new Intent(this, GamesActivity.class).putExtra(GamesActivity.FAILED, failed && installed ? game.id : null);
                }
            } catch (IOException e) {
                Log.w(TAG, "no list of games", e);
            }
        }
        return installed ? null : new Intent(this, ImportActivity.class);
    }

    @SuppressLint("UnspecifiedRegisterReceiverFlag") // Signature permission on all APIs, private flag on 33+.
    private void registerUpdateReceiver() {
        IntentFilter filter = new IntentFilter(UpdateManager.INSTALL_ACTION);
        IntentFilter close = new IntentFilter(GameProcess.closeAction(this));
        String permission = GameProcess.permission(this);
        if (Build.VERSION.SDK_INT >= 33) {
            registerReceiver(updateReceiver, filter, permission, null, RECEIVER_NOT_EXPORTED);
            registerReceiver(closeReceiver, close, permission, null, RECEIVER_NOT_EXPORTED);
        } else {
            registerReceiver(updateReceiver, filter, permission, null);
            registerReceiver(closeReceiver, close, permission, null);
        }
    }

    interface BundledCopier {
        void copy(File destination) throws IOException;
    }

    // Critical files inside ce.dat that must exist and be non-empty; if any
    // were removed externally, reinstall automatically even when .bundled matches.
    private static final String[] BUNDLED_REQUIRED_FILES = {
        "fonts/cjk/MiSans-Medium.ttf",
        "fonts/cjk/MiSansLatin-Medium.ttf",
        "fonts/cjk/MiSansLatin-Demibold.ttf",
        "fonts/cjk/font.ini",
        "fonts/FalloutClassicDialog.ttf",
        "text/chinese/game/ce.msg",
        "text/english/game/ce.msg",
        "text/chinese/game/handheld_guide.txt",
    };

    // The engine's own data (ce.dat, a folder in the app's assets, see
    // app/build.gradle) unpacked when the app is new, updated, or missing files.
    private boolean installBundledFiles(File target) {
        if (target == null) {
            return false;
        }

        String stamp;
        try {
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            stamp = info.versionName + " " + info.lastUpdateTime;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }

        if (!installBundledDir(target, stamp, BUNDLED_REQUIRED_FILES, destination -> copyAssets("ce.dat", destination))) {
            Log.e(TAG, "Failed to install bundled ce.dat into " + target + "; keeping existing files if present");
            return false;
        }
        return true;
    }

    static boolean installBundledDir(File target, String stamp, BundledCopier copier) {
        return installBundledDir(target, stamp, null, copier);
    }

    // Stages new bundled files into ce.dat.tmp + .bundled before swapping into
    // ce.dat so a partial/failed copy never destroys a working previous copy.
    static boolean installBundledDir(File target, String stamp, String[] requiredFiles, BundledCopier copier) {
        if (target == null) {
            return false;
        }
        File ceDat = new File(target, "ce.dat");
        File tempDir = new File(target, "ce.dat.tmp");
        File backupDir = new File(target, "ce.dat.old");

        // Recover an interrupted swap before touching backupDir: if a previous
        // run moved ce.dat -> ce.dat.old and died before moving ce.dat.tmp -> ce.dat,
        // restore backupDir first so a later copy failure never destroys it.
        if (!ceDat.exists() && backupDir.isDirectory()) {
            //noinspection ResultOfMethodCallIgnored
            backupDir.renameTo(ceDat);
        }

        File stampFile = new File(ceDat, ".bundled");
        if (stampFile.isFile() && stamp.equals(readText(stampFile)) && hasRequiredBundledFiles(ceDat, requiredFiles)) {
            return true;
        }

        deleteRecursively(tempDir);
        try {
            copier.copy(tempDir);
            if (!tempDir.isDirectory()) {
                throw new IOException("staged directory missing: " + tempDir);
            }
            if (!hasRequiredBundledFiles(tempDir, requiredFiles)) {
                throw new IOException("staged ce.dat missing required bundled assets");
            }
            File tempStamp = new File(tempDir, ".bundled");
            try (FileOutputStream out = new FileOutputStream(tempStamp)) {
                out.write(stamp.getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            File activeBackup = backupDir;
            if (activeBackup.exists() && !deleteRecursively(activeBackup)) {
                activeBackup = new File(target, "ce.dat.old." + System.currentTimeMillis());
            }
            boolean hadOld = ceDat.exists();
            if (hadOld && !ceDat.renameTo(activeBackup)) {
                throw new IOException("can't move existing " + ceDat + " aside");
            }
            if (!tempDir.renameTo(ceDat)) {
                if (hadOld && activeBackup.exists() && !activeBackup.renameTo(ceDat)) {
                    warnLog("Failed to restore previous ce.dat after rename failure");
                }
                throw new IOException("can't activate staged " + tempDir);
            }
            if (hadOld) {
                deleteRecursively(activeBackup);
            }
            return true;
        } catch (IOException e) {
            deleteRecursively(tempDir);
            warnLog("Failed to install bundled ce.dat: " + e.getMessage());
            return false;
        }
    }

    private static boolean hasRequiredBundledFiles(File root, String[] requiredFiles) {
        if (requiredFiles == null) {
            return true;
        }
        for (String rel : requiredFiles) {
            File file = new File(root, rel);
            if (!file.isFile() || file.length() <= 0) {
                return false;
            }
        }
        return true;
    }

    private static void warnLog(String message) {
        try {
            Log.e(TAG, message);
        } catch (RuntimeException ignored) {
            // Pure JVM unit tests stub android.util.Log.
        }
    }

    private void copyAssets(String path, File target) throws IOException {
        AssetManager assets = getAssets();
        String[] names = assets.list(path);
        if (names == null || names.length == 0) {
            try (InputStream in = assets.open(path); FileOutputStream out = new FileOutputStream(target)) {
                byte[] buffer = new byte[65536];
                int read;
                while ((read = in.read(buffer)) != -1) {
                    if (read > 0) {
                        out.write(buffer, 0, read);
                    }
                }
                out.getFD().sync();
            } catch (FileNotFoundException e) {
                // Empty asset directory: assets.list() returns empty and open() throws FNFE.
                if (names != null) {
                    if (!target.isDirectory() && !target.mkdirs()) {
                        throw new IOException("can't make empty asset dir " + target, e);
                    }
                    return;
                }
                throw e;
            }
            return;
        }

        if (!target.isDirectory() && !target.mkdirs()) {
            throw new IOException("can't make " + target);
        }
        for (String name : names) {
            copyAssets(path + "/" + name, new File(target, name));
        }
    }

    private static boolean deleteRecursively(File file) {
        if (file == null || !file.exists()) {
            return true;
        }
        boolean ok = true;
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) {
                if (!deleteRecursively(child)) {
                    ok = false;
                }
            }
        }
        return file.delete() && ok;
    }

    static String readText(File file) {
        try (InputStream in = new FileInputStream(file)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int total = 0;
            int read;
            while (total < MAX_SMALL_TEXT_BYTES
                && (read = in.read(buffer, 0, Math.min(buffer.length, MAX_SMALL_TEXT_BYTES - total))) != -1) {
                if (read > 0) {
                    out.write(buffer, 0, read);
                    total += read;
                }
            }
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return "";
        }
    }

    @Override
    protected void onDestroy() {
        unregisterReceiver(updateReceiver);
        unregisterReceiver(closeReceiver);
        super.onDestroy();

        if (!noExit) {
            // Needed to make sure libc calls exit handlers, which releases
            // in-game resources.
            System.exit(0);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        activityResumed = true;
        refreshSafeInsets();
        UpdateManager.resumed(true);
        // Frames stop while it's away: counted from now.
        watchdog.reset(SystemClock.uptimeMillis());
        watchHandler.removeCallbacks(watch);
        watchHandler.postDelayed(watch, WATCH_INTERVAL_MS);
    }

    @Override
    protected void onPause() {
        activityResumed = false;
        watchHandler.removeCallbacks(watch);
        if (hangDialog != null) {
            hangDialog.dismiss();
        }
        UpdateManager.resumed(false);
        super.onPause();
    }

    // The game shows no new frames: what it is and the report, from the
    // game's own texts (prepared by it before it stopped).
    private void showHang(boolean loading) {
        if (isFinishing() || isDestroyed()) {
            return;
        }
        String texts;
        try {
            texts = nativeReportTexts();
        } catch (UnsatisfiedLinkError e) {
            return;
        }
        try {
            org.json.JSONObject parsed = new org.json.JSONObject(texts);
            final String hangReport = parsed.optString("hangReport").replace("{state}", loading ? "loading" : "playing");
            final Context appContext = getApplicationContext() != null ? getApplicationContext() : this;
            new Thread(() -> CrashLog.writeHangReport(appContext, hangReport), "hang-report").start();
        } catch (org.json.JSONException ignored) {
        }
        if (isFinishing() || isDestroyed()) {
            return;
        }
        hangDialog = ProblemDialog.hang(this, texts, loading, () -> watchdog.waited(SystemClock.uptimeMillis()), () -> {
            // Closed on purpose: not "closed unexpectedly" at the next start.
            nativeClosing();
            finishAndRemoveTask();
            android.os.Process.killProcess(android.os.Process.myPid());
        });
        if (hangDialog != null) {
            hangDialog.show();
        }
    }

    // The game's hang watchdog and its texts (error_report.cc): frames << 1
    // | loading; the platform's texts (JSON); the game is closed by it.
    private static native long nativeWatchState();
    private static native String nativeReportTexts();
    private static native void nativeClosing();

    // Called from native code (error_report.cc) when the previous run (its
    // process [pid]) didn't end cleanly: why, as the system tells (Android
    // 11+); "none" when it wasn't the game's failure - the phone restarted
    // (no record of that process), the app was stopped or updated; "" when
    // the system doesn't tell.
    public String exitReason(int pid) {
        if (Build.VERSION.SDK_INT < 30) {
            return "";
        }
        try {
            ActivityManager manager = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
            List<ApplicationExitInfo> exits = manager.getHistoricalProcessExitReasons(getPackageName(), pid, 1);
            if (exits.isEmpty()) {
                return "none";
            }
            ApplicationExitInfo info = exits.get(0);
            switch (info.getReason()) {
            case ApplicationExitInfo.REASON_CRASH:
                return "crash";
            case ApplicationExitInfo.REASON_CRASH_NATIVE:
                return "native-crash";
            case ApplicationExitInfo.REASON_ANR:
                return "anr";
            case ApplicationExitInfo.REASON_LOW_MEMORY:
                return "low-memory";
            case ApplicationExitInfo.REASON_SIGNALED:
                return "signal " + info.getStatus();
            case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE:
                return "init-failure";
            case ApplicationExitInfo.REASON_EXIT_SELF:
                return info.getStatus() != 0 ? "exit " + info.getStatus() : "none";
            default:
                return "none";
            }
        } catch (RuntimeException e) {
            Log.w(TAG, "No exit reasons", e);
        }
        return "";
    }

    // Called from native code (error_report.cc) when the process [pid] ended
    // with a crash: where it fell, in the report's lines (TombstoneReader);
    // "" when the system kept no record of it (before Android 12 it never
    // does).
    public String exitStack(int pid) {
        if (Build.VERSION.SDK_INT < 31) {
            return "";
        }
        try {
            ActivityManager manager = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
            List<ApplicationExitInfo> exits = manager.getHistoricalProcessExitReasons(getPackageName(), pid, 1);
            if (exits.isEmpty() || exits.get(0).getReason() != ApplicationExitInfo.REASON_CRASH_NATIVE) {
                return "";
            }
            try (InputStream record = exits.get(0).getTraceInputStream()) {
                return record != null ? TombstoneReader.reportLines(TombstoneReader.read(record)) : "";
            }
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "No crash record", e);
        }
        return "";
    }

    // One-click feedback relay bridge (error_report.cc).
    public static void feedbackConfigure(String endpoint) { FeedbackManager.configureEndpoint(endpoint); }
    public static void feedbackSubmit(String category, String summary, String userNote, String summaryReport, String engineFullText) {
        FeedbackManager.submitAsync(category, summary, userNote, summaryReport, engineFullText);
    }
    public static int feedbackState() { return FeedbackManager.state(); }
    public static String feedbackTicket() { return FeedbackManager.ticket(); }
    public static String feedbackError() { return FeedbackManager.error(); }
    public static void feedbackReset() { FeedbackManager.reset(); }

    // The native updater's non-blocking bridge (app_update.cc).
    public static void updateConfigure(String repository) { UpdateManager.configure(repository); }
    public static void updateCheck(boolean manual) { UpdateManager.check(manual); }
    public static int updateState() { return UpdateManager.state(); }
    public static int updateError() { return UpdateManager.error(); }
    public static String updateString(int field) { return UpdateManager.string(field); }
    public static long[] updateProgress() { return UpdateManager.progress(); }
    public static long[] updateSnapshot() { return UpdateManager.snapshot(); }
    public static boolean updateReady() { return UpdateManager.ready(); }
    public static void updateDownload() { UpdateManager.download(); }
    public static void updatePause() { UpdateManager.pause(); }
    public static void updateCancel() { UpdateManager.cancel(); }
    public static void updateDelete() { UpdateManager.deleteDownload(); }
    public static void updateSetActive(boolean active) { UpdateManager.setActive(active); }
    public static void updateInstall() {
        if (mSingleton != null) {
            final Activity activity = mSingleton;
            final long token = UpdateManager.activeToken();
            activity.runOnUiThread(() -> UpdateManager.install(activity, token));
        }
    }

    // Called from native code (touch.cc): the system's touch & hold delay
    // (Accessibility), so a long press takes as long as in other apps.
    public static int getLongPressTimeout() {
        return ViewConfiguration.getLongPressTimeout();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            refreshSafeInsets();
            if (activityResumed) {
                watchdog.reset(SystemClock.uptimeMillis());
                watchHandler.removeCallbacks(watch);
                watchHandler.postDelayed(watch, WATCH_INTERVAL_MS);
            }
        } else {
            // Notification shade, Game Turbo/Space overlay, or floating window
            // pauses SDL via nativePause() without triggering onPause().
            watchHandler.removeCallbacks(watch);
            if (hangDialog != null) {
                hangDialog.dismiss();
            }
        }
    }

    private void installSafeInsetsListener() {
        if (Build.VERSION.SDK_INT < 28) {
            return;
        }
        Window window = getWindow();
        if (window == null) {
            return;
        }
        View decorView = window.getDecorView();
        if (decorView != null) {
            decorView.setOnApplyWindowInsetsListener((view, windowInsets) -> {
                updateSafeInsetsFrom(windowInsets);
                return view.onApplyWindowInsets(windowInsets);
            });
            updateSafeInsetsFrom(decorView.getRootWindowInsets());
            decorView.requestApplyInsets();
        }
    }

    private void refreshSafeInsets() {
        if (Build.VERSION.SDK_INT < 28) {
            return;
        }
        Window window = getWindow();
        if (window == null) {
            return;
        }
        View decorView = window.getDecorView();
        if (decorView != null) {
            updateSafeInsetsFrom(decorView.getRootWindowInsets());
        }
    }

    private static void updateSafeInsetsFrom(WindowInsets windowInsets) {
        int[] insets = new int[4];
        if (Build.VERSION.SDK_INT >= 28 && windowInsets != null) {
            DisplayCutout cutout = windowInsets.getDisplayCutout();
            if (cutout != null) {
                insets[0] = cutout.getSafeInsetLeft();
                insets[1] = cutout.getSafeInsetTop();
                insets[2] = cutout.getSafeInsetRight();
                insets[3] = cutout.getSafeInsetBottom();
            }
        }
        cachedSafeInsets = insets;
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        updateDisplayDensity();
    }

    private void updateDisplayDensity() {
        android.util.DisplayMetrics dm = getResources() != null ? getResources().getDisplayMetrics() : null;
        if (dm != null && dm.density > 0.0f) {
            cachedDisplayDensity = dm.density;
        }
    }

    // Called from native code (hud_layout.cc): live display density.
    public static float getDisplayDensity() {
        return cachedDisplayDensity;
    }

    // Called from native code (hud_layout.cc): display cutout safe insets in
    // pixels - left, top, right, bottom. Reads the UI-thread cached snapshot
    // so SDL's thread never touches View/Window APIs across threads.
    public static int[] getSafeInsets() {
        int[] cached = cachedSafeInsets;
        return new int[] { cached[0], cached[1], cached[2], cached[3] };
    }

    // Called from native code (platform/android/paths.cc): the game's folder
    // (the engine works in it) and its private one (the records of its saves).
    public String gameFolder() {
        return game != null ? game.folder.getAbsolutePath() : null;
    }

    public String gameDataFolder() {
        return game != null ? game.data.getAbsolutePath() : null;
    }

    public String logsFolder() {
        File dir = CrashLog.privateLogsFolder(this);
        return dir != null ? dir.getAbsolutePath() : "";
    }

    public String publicLogsFolder() {
        File dir = CrashLog.publicLogsFolder(this);
        return dir != null ? dir.getAbsolutePath() : "";
    }

    public void shareLogs(String reportText) {
        CrashLog.shareDiagnosticReport(this, reportText);
    }

    // Called from native code (game_card.cc): the game's name in the list
    // of games (the main menu's button to it).
    public String gameName() {
        if (game == null) {
            return null;
        }
        try {
            for (Games.Info info : Games.list(this)) {
                if (info.game.id.equals(game.id)) {
                    return Games.displayName(this, info);
                }
            }
        } catch (IOException e) {
            Log.w(TAG, "no list of games", e);
        }
        return getString(R.string.games_unnamed, game.id);
    }

    // Called from native code (game_card.cc, the main menu): the list of
    // games over the game (paused behind; back returns to it).
    public void openGames() {
        runOnUiThread(() -> startActivity(new Intent(this, GamesActivity.class).putExtra(GamesActivity.FROM_GAME, game.id)));
    }

    // Called from native code (mui_preferences.cc, "Game files"): the app's
    // import screen for [mode] (ImportActivity.MODE), in its own process.
    // The saves' import and export go over the game (paused behind it, it
    // reads the saves again when back); replacing the game ([mode] null)
    // closes it (its process exits, see onDestroy) and the import screen
    // starts it again when done.
    public void openGameFiles(String mode) {
        runOnUiThread(() -> {
            Intent intent = new Intent(this, ImportActivity.class);
            if (mode != null) {
                intent.putExtra(ImportActivity.MODE, mode);
            }
            startActivity(intent);
            if (mode == null) {
                finish();
            }
        });
    }

    // Debug builds: the game's command line from the launch intent, for
    // automated tests on a device:
    // adb shell am start -n <package>/.MainActivity --es args "--dev-autotest=<dir> ..."
    @Override
    protected String[] getArguments() {
        // Not when opened again from recent apps: that intent is the old one.
        final boolean fromHistory = (getIntent().getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0;
        final String args = BuildConfig.DEBUG && !fromHistory ? getIntent().getStringExtra("args") : null;
        if (args == null || args.trim().isEmpty()) {
            return new String[0];
        }
        return args.trim().split("\\s+");
    }

    @Override
    protected String[] getLibraries() {
        return new String[]{
            "fallout2-ce",
        };
    }
}
