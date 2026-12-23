package com.alexbatalov.fallout2ce;

import android.app.Activity;
import android.app.Application;
import android.app.PendingIntent;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.net.Uri;
import android.os.Build;
import android.os.Process;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

// One updater per game process. JNI only reads lock-free volatile snapshots or
// queues background work; all network, multi-mirror segmented HTTP Range
// downloads, APK verification and disk copies run at THREAD_PRIORITY_BACKGROUND.
final class UpdateManager {
    // Kept in sync with AppUpdateState / AppUpdateError / AppUpdateRoute (app_update.h).
    static final int UNSUPPORTED = -1, IDLE = 0, CHECKING = 1, UP_TO_DATE = 2,
        AVAILABLE = 3, DOWNLOADING = 4, DOWNLOADED = 5, INSTALLING = 6, ERROR = 7,
        PERMISSION = 8, NO_ASSET = 9, PAUSED = 10;
    static final int NO_ERROR = 0, CHECK_ERROR = 1, SERVICE_ERROR = 2,
        DOWNLOAD_ERROR = 3, INVALID_APK = 4, INSTALL_ERROR = 5;
    static final int ROUTE_NONE = UpdateDownloader.ROUTE_NONE;
    static final int ROUTE_DIRECT = UpdateDownloader.ROUTE_DIRECT;
    static final int ROUTE_MIRROR = UpdateDownloader.ROUTE_MIRROR;

    // In addition to the receiver's signature permission, a per-process
    // action rejects callbacks left over from a previous process.
    static final String INSTALL_ACTION = UpdateRelease.RELEASE_PACKAGE + ".UPDATE_INSTALL." + UUID.randomUUID();
    private static final String TAG = "FalloutUpdate";
    private static final long MIRROR_CONFIG_TTL_MS = 6 * 60 * 60 * 1000L;
    private static final long EXTERNAL_INSTALL_UNLOCK_MS = 3000L;

    private static final ThreadFactory BG_THREAD_FACTORY = new ThreadFactory() {
        private final AtomicInteger counter = new AtomicInteger(1);

        @Override
        public Thread newThread(Runnable r) {
            Thread t = new Thread(() -> {
                try {
                    Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
                } catch (RuntimeException ignored) {
                }
                r.run();
            }, "ota-worker-" + counter.getAndIncrement());
            t.setDaemon(true);
            return t;
        }
    };

    private static final ExecutorService worker = Executors.newSingleThreadExecutor(BG_THREAD_FACTORY);

    private static Application context;
    private static SharedPreferences preferences;
    private static String repository;
    private static String appVersion = "";
    private static long installedVersion;
    private static JSONObject release;
    private static File readyFile;

    // Lock-free snapshot mirrors read by SDL thread without synchronized contention.
    private static volatile int vState = UNSUPPORTED;
    private static volatile int vError = NO_ERROR;
    private static volatile boolean vReady = false;
    private static final AtomicLong vDownloaded = new AtomicLong(0);
    private static volatile long vTotal = 0;
    private static volatile long vSpeedBytesPerSec = 0;
    private static volatile int vRouteKind = ROUTE_NONE;

    private static int state = UNSUPPORTED;
    private static int error = NO_ERROR;
    private static String problem = "";
    private static int generation;
    private static boolean restoring;
    private static boolean pendingCheck, pendingManual;
    private static boolean automaticCheckAttempted;
    private static volatile UpdateDownloader activeDownloader;
    private static boolean foreground, activeScreen;
    private static long screenToken, sessionScreenToken;
    private static int sessionId = -1;
    private static PendingIntent sessionResult;
    private static volatile long externalInstallLaunchedAtMs;
    private static volatile boolean externalInstallLeftForeground;
    private static volatile List<String> extraDownloadPrefixes = Collections.emptyList();
    private static volatile List<String> extraApiPrefixes = Collections.emptyList();

    private UpdateManager() {
    }

    private static void setStateLocked(int newState) {
        state = newState;
        vState = newState;
    }

    private static void setErrorLocked(int newError) {
        error = newError;
        vError = newError;
    }

    private static void setReadyLocked(File file) {
        readyFile = file;
        vReady = file != null;
    }

    private static void setProgressLocked(long done, long totalBytes) {
        vDownloaded.set(Math.max(0L, done));
        vTotal = Math.max(0L, totalBytes);
    }

    static synchronized void initialize(Context app) {
        if (context != null) return;
        context = (Application) app.getApplicationContext();
        preferences = context.getSharedPreferences("updates", Context.MODE_PRIVATE);
        loadCachedMirrorConfig();
        try {
            PackageInfo info = context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
            installedVersion = code(info);
            appVersion = info.versionName != null ? info.versionName : "";
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "Cannot read installed version", e);
        }
        configure("");
    }

    static synchronized void configure(String override) {
        if (context == null) return;
        String selected = UpdateRelease.repository(context.getPackageName(), BuildConfig.BUILD_TYPE, BuildConfig.DEBUG, override);
        if (selected == null ? repository == null : selected.equals(repository)) return;
        UpdateDownloader dl = activeDownloader;
        if (dl != null) dl.requestCancel();
        final int previousSession = sessionId;
        finishSession();
        if (previousSession >= 0) worker.execute(() -> abandon(context.getPackageManager().getPackageInstaller(), previousSession));
        repository = selected;
        int run = ++generation;
        release = null;
        setReadyLocked(null);
        setStateLocked(selected == null ? UNSUPPORTED : IDLE);
        setErrorLocked(NO_ERROR);
        setProgressLocked(0, 0);
        vSpeedBytesPerSec = 0;
        vRouteKind = ROUTE_NONE;
        externalInstallLaunchedAtMs = 0;
        externalInstallLeftForeground = false;
        pendingCheck = pendingManual = false;
        restoring = false;
        automaticCheckAttempted = false;
        if (selected == null) return;
        restoring = true;
        worker.execute(() -> restore(run, selected));
    }

    // Lock-free snapshot for SDL native polling (zero mutex contention).
    static long[] snapshot() {
        return new long[] {
            vState,
            vError,
            vReady ? 1L : 0L,
            vDownloaded.get(),
            vTotal,
            vSpeedBytesPerSec,
            vRouteKind
        };
    }

    static synchronized int state() { return state; }
    static synchronized int error() { return error; }
    static synchronized boolean ready() { return readyFile != null; }
    static synchronized String string(int field) {
        if (field == 3) return problem;
        if (release == null) return "";
        return release.optString(field == 0 ? "tag" : field == 1 ? "name" : "notes", "");
    }
    static long[] progress() { return new long[] { vDownloaded.get(), vTotal }; }

    static synchronized void setActive(boolean value) {
        activeScreen = value;
        screenToken++;
    }

    static synchronized long activeToken() { return activeScreen ? screenToken : -1; }

    static synchronized void resumed(boolean value) {
        foreground = value;
        if (!value) {
            if (externalInstallLaunchedAtMs > 0 && state == INSTALLING) {
                externalInstallLeftForeground = true;
            }
            return;
        }
        if (state == PERMISSION && canInstall()) {
            setStateLocked(DOWNLOADED);
        }
        if (state == INSTALLING && externalInstallLaunchedAtMs > 0) {
            long elapsed = SystemClock.elapsedRealtime() - externalInstallLaunchedAtMs;
            if (externalInstallLeftForeground || elapsed >= EXTERNAL_INSTALL_UNLOCK_MS) {
                externalInstallLaunchedAtMs = 0;
                externalInstallLeftForeground = false;
                if (readyFile != null) {
                    setStateLocked(DOWNLOADED);
                    setErrorLocked(NO_ERROR);
                }
            }
        }
    }

    static synchronized void check(boolean manual) {
        if (repository == null) return;
        if (restoring) {
            pendingCheck = true;
            pendingManual |= manual;
            return;
        }
        if (!manual) {
            if (automaticCheckAttempted) return;
            automaticCheckAttempted = true;
        }
        if (state == CHECKING || state == DOWNLOADING || state == INSTALLING) return;
        long now = System.currentTimeMillis();
        long last = preferences.getLong("last_check." + repository, 0);
        if (!UpdateRelease.shouldCheck(now, last, manual)) return;
        setStateLocked(CHECKING);
        setErrorLocked(NO_ERROR);
        final int run = generation;
        final String repo = repository;
        worker.execute(() -> {
            try {
                maybeRefreshMirrorConfig(repo);
                MetadataResult result = fetchLatestMetadata(repo);
                synchronized (UpdateManager.class) {
                    if (run != generation) return;
                    preferences.edit().putLong("last_check." + repo, System.currentTimeMillis()).apply();
                }
                JSONObject candidate = result.candidate;
                if (candidate == null) {
                    if (result.latestTagVersion <= installedVersion) {
                        clearStorageDir();
                    }
                    synchronized (UpdateManager.class) {
                        if (run != generation) return;
                        release = null;
                        setReadyLocked(null);
                        setProgressLocked(0, 0);
                        vSpeedBytesPerSec = 0;
                        vRouteKind = ROUTE_NONE;
                        setStateLocked(result.latestTagVersion > installedVersion ? NO_ASSET : UP_TO_DATE);
                    }
                    return;
                }

                boolean same;
                synchronized (UpdateManager.class) {
                    if (run != generation) return;
                    same = release != null
                        && release.optString("tag").equals(candidate.optString("tag"))
                        && release.optString("url").equals(candidate.optString("url"))
                        && release.optLong("size") == candidate.optLong("size")
                        && release.optString("digest").equalsIgnoreCase(candidate.optString("digest"));
                }

                File dir = storageDir(context);
                String tag = candidate.getString("tag");
                File complete = new File(dir, tag + ".apk");
                File verifiedReady = null;
                UpdateDownloader.ResumeInfo resumeInfo = null;
                if (!same) {
                    // Check whether a matching complete APK or partial resume already exists.
                    if (complete.isFile() && passes(complete, candidate)) {
                        verifiedReady = complete;
                    } else {
                        resumeInfo = UpdateDownloader.inspectExisting(
                            dir, tag, candidate.getString("url"),
                            candidate.getLong("size"), candidate.getString("digest"),
                            UpdateDownloader.DEFAULT_BLOCK_SIZE);
                        if (resumeInfo == null) {
                            clearStorageDir();
                        }
                    }
                } else {
                    synchronized (UpdateManager.class) {
                        verifiedReady = readyFile;
                    }
                    if (verifiedReady == null) {
                        resumeInfo = UpdateDownloader.inspectExisting(
                            dir, tag, candidate.getString("url"),
                            candidate.getLong("size"), candidate.getString("digest"),
                            UpdateDownloader.DEFAULT_BLOCK_SIZE);
                    }
                }
                saveRelease(candidate);
                synchronized (UpdateManager.class) {
                    if (run != generation) return;
                    release = candidate;
                    setReadyLocked(verifiedReady);
                    long size = candidate.getLong("size");
                    if (verifiedReady != null) {
                        setProgressLocked(size, size);
                        setStateLocked(DOWNLOADED);
                    } else if (resumeInfo != null && resumeInfo.completedBytes > 0) {
                        setProgressLocked(resumeInfo.completedBytes, size);
                        setStateLocked(PAUSED);
                    } else {
                        setProgressLocked(0, size);
                        setStateLocked(AVAILABLE);
                    }
                    setErrorLocked(NO_ERROR);
                }
            } catch (Exception e) {
                fail(run, e instanceof ServiceException ? SERVICE_ERROR : CHECK_ERROR, "Check", e);
            }
        });
    }

    private static final class MetadataResult {
        final JSONObject candidate;
        final long latestTagVersion;

        MetadataResult(JSONObject candidate, long latestTagVersion) {
            this.candidate = candidate;
            this.latestTagVersion = latestTagVersion;
        }
    }

    private static MetadataResult fetchLatestMetadata(String repo) throws IOException {
        String apiUrl = "https://api.github.com/repos/" + repo + "/releases/latest";
        List<String> apiCandidates = UpdateRelease.candidateApiUrls(apiUrl, extraApiPrefixes);
        Exception apiError = null;

        // Tier 1: Race direct GitHub API and domestic API mirror concurrently.
        String jsonBody = raceTextGet(apiCandidates, 5000, 6000, UpdateRelease.MAX_METADATA_SIZE);
        if (jsonBody != null) {
            try {
                JSONObject response = new JSONObject(jsonBody);
                String tag = response.optString("tag_name");
                long version = UpdateRelease.versionCode(tag);
                if (version > 0) {
                    JSONObject candidate = buildCandidateFromApi(response, repo);
                    return new MetadataResult(candidate, version);
                }
            } catch (Exception e) {
                apiError = e;
                Log.w(TAG, "API JSON parse failed, trying fallback", e);
            }
        }

        // Tier 2: Zero-API-quota fallback (immune to api.github.com 403/429 rate-limits).
        try {
            MetadataResult fallback = fetchMetadataWithoutApi(repo);
            if (fallback != null) {
                return fallback;
            }
        } catch (Exception e) {
            if (apiError == null) apiError = e;
            Log.w(TAG, "Zero-API metadata fallback failed", e);
        }

        if (apiError instanceof ServiceException) throw (ServiceException) apiError;
        if (apiError instanceof IOException) throw (IOException) apiError;
        throw new ServiceException();
    }

    private static JSONObject buildCandidateFromApi(JSONObject response, String repo) throws JSONException {
        if (response.optBoolean("draft") || response.optBoolean("prerelease")) return null;
        String tag = response.optString("tag_name");
        long version = UpdateRelease.versionCode(tag);
        if (version < 0) Log.i(TAG, "Ignoring an unrecognized release tag");
        if (version <= installedVersion) return null;
        JSONArray assets = response.optJSONArray("assets");
        if (assets == null) return null;
        String[] names = new String[assets.length()];
        for (int index = 0; index < names.length; index++) {
            names[index] = assets.getJSONObject(index).optString("name");
        }
        int index = UpdateRelease.assetIndex(names, Build.SUPPORTED_ABIS);
        if (index == -1) return null;
        JSONObject asset = assets.getJSONObject(index);
        String name = asset.optString("name");
        String url = asset.optString("browser_download_url");
        long size = asset.optLong("size");
        String digest = asset.optString("digest");
        if (!UpdateRelease.validDigest(digest)) {
            // Try matching .apk.sha256 sidecar asset across domestic mirrors.
            String shaUrl = url + ".sha256";
            String sidecar = raceTextGet(
                UpdateRelease.candidateDownloadUrls(shaUrl, extraDownloadPrefixes), 4000, 5000, 4096);
            digest = UpdateRelease.parseSha256Sidecar(sidecar, name);
        }
        if (digest == null || !UpdateRelease.validAsset(url, repo, tag, size, digest)) return null;
        String notes = response.isNull("body") ? "" : response.optString("body");
        if (notes.length() > UpdateRelease.MAX_NOTES_LENGTH) {
            notes = notes.substring(0, UpdateRelease.MAX_NOTES_LENGTH) + "\n…";
        }
        return new JSONObject().put("repo", repo).put("tag", tag).put("version", version)
            .put("notes", notes).put("url", url).put("size", size).put("digest", digest);
    }

    private static final class DiscoveredTag {
        final String tag;
        final boolean fromReleaseRedirect;

        DiscoveredTag(String tag, boolean fromReleaseRedirect) {
            this.tag = tag;
            this.fromReleaseRedirect = fromReleaseRedirect;
        }
    }

    private static MetadataResult fetchMetadataWithoutApi(String repo) throws IOException {
        DiscoveredTag discovered = discoverLatestTagNoApi(repo);
        if (discovered == null) return null;
        String tag = discovered.tag;
        long version = UpdateRelease.versionCode(tag);
        if (version <= 0) return null;
        if (version <= installedVersion) {
            return new MetadataResult(null, version);
        }
        if (!UpdateRelease.RELEASE_REPOSITORY.equalsIgnoreCase(repo)) {
            return null;
        }
        String assetName = UpdateRelease.expectedHandheldAssetName(tag, Build.SUPPORTED_ABIS);
        if (assetName == null) {
            return discovered.fromReleaseRedirect ? new MetadataResult(null, version) : null;
        }
        String canonicalApkUrl = "https://github.com/" + repo + "/releases/download/" + tag + "/" + assetName;
        String canonicalShaUrl = canonicalApkUrl + ".sha256";

        List<String> shaCandidates = UpdateRelease.candidateDownloadUrls(canonicalShaUrl, extraDownloadPrefixes);
        String sidecar = raceTextGet(shaCandidates, 4500, 5500, 4096);
        String digest = UpdateRelease.parseSha256Sidecar(sidecar, assetName);
        if (digest == null) {
            return null;
        }

        List<String> apkCandidates = UpdateRelease.candidateDownloadUrls(canonicalApkUrl, extraDownloadPrefixes);
        long size = probeApkSize(apkCandidates);
        if (size <= 0 || !UpdateRelease.validAsset(canonicalApkUrl, repo, tag, size, digest)) {
            return null;
        }

        String notes = fetchChangelogNotesBestEffort(repo, tag);
        try {
            JSONObject candidate = new JSONObject()
                .put("repo", repo)
                .put("tag", tag)
                .put("version", version)
                .put("notes", notes)
                .put("url", canonicalApkUrl)
                .put("size", size)
                .put("digest", digest);
            return new MetadataResult(candidate, version);
        } catch (JSONException e) {
            throw new IOException("Cannot build fallback release metadata", e);
        }
    }

    private static DiscoveredTag discoverLatestTagNoApi(String repo) {
        // First try GitHub releases/latest 302 Location (direct + mirror prefixes).
        String latestUrl = "https://github.com/" + repo + "/releases/latest";
        List<String> latestCandidates = new ArrayList<String>();
        for (String prefix : extraApiPrefixes) {
            if (UpdateRelease.validMirrorPrefix(prefix) && !prefix.isEmpty()) {
                latestCandidates.add(prefix + latestUrl);
            }
        }
        for (String prefix : UpdateRelease.DEFAULT_API_PREFIXES) {
            if (UpdateRelease.validMirrorPrefix(prefix)) {
                latestCandidates.add(prefix + latestUrl);
            }
        }
        for (String candidate : latestCandidates) {
            HttpURLConnection conn = null;
            try {
                if (!UpdateRelease.trustedTransportUrl(candidate, false)) continue;
                conn = (HttpURLConnection) new URL(candidate).openConnection();
                conn.setConnectTimeout(4500);
                conn.setReadTimeout(4500);
                conn.setInstanceFollowRedirects(false);
                conn.setRequestProperty("User-Agent", "fallout2-ce-mobile/" + appVersion);
                int status = conn.getResponseCode();
                if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                    String tag = UpdateRelease.extractTagFromRedirectLocation(conn.getHeaderField("Location"));
                    if (tag != null) return new DiscoveredTag(tag, true);
                }
            } catch (IOException ignored) {
            } finally {
                if (conn != null) conn.disconnect();
            }
        }

        // Next try jsDelivr CDN main/VERSION (ultra-fast in China).
        List<String> versionUrls = new ArrayList<String>();
        for (String root : UpdateRelease.JSDELIVR_GH_ROOTS) {
            versionUrls.add(root + repo + "@main/VERSION");
        }
        String verText = raceTextGet(versionUrls, 4000, 5000, 128);
        if (verText != null) {
            String trimmed = verText.trim();
            String candidateTag = trimmed.startsWith("v") ? trimmed : "v" + trimmed;
            if (UpdateRelease.versionCode(candidateTag) > 0) {
                return new DiscoveredTag(candidateTag, false);
            }
        }
        return null;
    }

    private static long probeApkSize(List<String> candidates) {
        for (String candidate : candidates) {
            HttpURLConnection conn = null;
            try {
                conn = openGetWithRedirects(candidate, "bytes=0-63", 4500, 4500);
                if (conn == null) continue;
                int status = conn.getResponseCode();
                if (UpdateRelease.isHtmlContentType(conn.getContentType())) continue;
                if (status == 206) {
                    long[] cr = UpdateRelease.parseContentRange(conn.getHeaderField("Content-Range"));
                    if (cr == null || cr[0] != 0 || cr[2] <= 0 || cr[2] > UpdateRelease.MAX_APK_SIZE) continue;
                    byte[] magic = new byte[4];
                    try (InputStream in = conn.getInputStream()) {
                        int filled = 0;
                        while (filled < 4) {
                            int r = in.read(magic, filled, 4 - filled);
                            if (r == -1) break;
                            filled += r;
                        }
                        if (UpdateRelease.hasZipMagic(magic, filled)) {
                            return cr[2];
                        }
                    }
                } else if (status == 200) {
                    long len = conn.getContentLengthLong();
                    if (len > 0 && len <= UpdateRelease.MAX_APK_SIZE) {
                        byte[] magic = new byte[4];
                        try (InputStream in = conn.getInputStream()) {
                            int filled = 0;
                            while (filled < 4) {
                                int r = in.read(magic, filled, 4 - filled);
                                if (r == -1) break;
                                filled += r;
                            }
                            if (UpdateRelease.hasZipMagic(magic, filled)) {
                                return len;
                            }
                        }
                    }
                }
            } catch (IOException ignored) {
            } finally {
                if (conn != null) conn.disconnect();
            }
        }
        return -1;
    }

    private static String fetchChangelogNotesBestEffort(String repo, String tag) {
        List<String> urls = new ArrayList<String>();
        for (String root : UpdateRelease.JSDELIVR_GH_ROOTS) {
            urls.add(root + repo + "@" + tag + "/CHANGELOG.md");
        }
        String md = raceTextGet(urls, 3500, 4500, 256 * 1024);
        if (md == null) return "";
        return UpdateRelease.extractChangelogNotes(md, tag);
    }

    private static void loadCachedMirrorConfig() {
        if (preferences == null) return;
        String cached = preferences.getString("mirror_config_json", "");
        if (!cached.isEmpty()) {
            applyMirrorConfigJson(cached);
        }
    }

    private static void maybeRefreshMirrorConfig(String repo) {
        if (preferences == null || !UpdateRelease.RELEASE_REPOSITORY.equalsIgnoreCase(repo)) return;
        long now = System.currentTimeMillis();
        long last = preferences.getLong("mirror_config_time", 0);
        if (now >= last && now - last < MIRROR_CONFIG_TTL_MS) return;

        List<String> urls = new ArrayList<String>();
        for (String root : UpdateRelease.JSDELIVR_GH_ROOTS) {
            urls.add(root + repo + "@main/releases/ota_mirrors.json");
        }
        String body = raceTextGet(urls, 3000, 3500, 16 * 1024);
        if (body != null && applyMirrorConfigJson(body)) {
            preferences.edit()
                .putString("mirror_config_json", body)
                .putLong("mirror_config_time", now)
                .apply();
        }
    }

    private static boolean applyMirrorConfigJson(String body) {
        try {
            JSONObject obj = new JSONObject(body);
            List<String> dl = new ArrayList<String>();
            JSONArray dlArr = obj.optJSONArray("download_prefixes");
            if (dlArr != null) {
                for (int i = 0; i < dlArr.length(); i++) {
                    String prefix = dlArr.optString(i, "");
                    if (!prefix.isEmpty() && UpdateRelease.validMirrorPrefix(prefix)) {
                        dl.add(prefix);
                    }
                }
            }
            List<String> api = new ArrayList<String>();
            JSONArray apiArr = obj.optJSONArray("api_prefixes");
            if (apiArr != null) {
                for (int i = 0; i < apiArr.length(); i++) {
                    String prefix = apiArr.optString(i, "");
                    if (!prefix.isEmpty() && UpdateRelease.validMirrorPrefix(prefix)) {
                        api.add(prefix);
                    }
                }
            }
            if (dl.isEmpty() && api.isEmpty()) return false;
            extraDownloadPrefixes = Collections.unmodifiableList(dl);
            extraApiPrefixes = Collections.unmodifiableList(api);
            return true;
        } catch (JSONException e) {
            return false;
        }
    }

    private static String raceTextGet(List<String> candidates, int connectTimeoutMs, int readTimeoutMs, int maxBytes) {
        if (candidates == null || candidates.isEmpty()) return null;
        final int count = Math.min(candidates.size(), 4);
        final AtomicReference<String> winner = new AtomicReference<String>();
        final CountDownLatch done = new CountDownLatch(1);
        final AtomicInteger remaining = new AtomicInteger(count);
        List<Thread> threads = new ArrayList<Thread>(count);
        for (int i = 0; i < count; i++) {
            final String url = candidates.get(i);
            Thread t = new Thread(() -> {
                HttpURLConnection conn = null;
                try {
                    if (winner.get() != null) return;
                    conn = openGetWithRedirects(url, null, connectTimeoutMs, readTimeoutMs);
                    if (conn == null) return;
                    int status = conn.getResponseCode();
                    if (status != 200) return;
                    if (UpdateRelease.isHtmlContentType(conn.getContentType())) return;
                    try (InputStream in = conn.getInputStream()) {
                        String text = UpdateDownloader.readSmallText(in, maxBytes);
                        if (text != null && !text.isEmpty() && winner.compareAndSet(null, text)) {
                            done.countDown();
                        }
                    }
                } catch (IOException ignored) {
                } finally {
                    if (conn != null) conn.disconnect();
                    if (remaining.decrementAndGet() == 0) {
                        done.countDown();
                    }
                }
            }, "ota-meta-" + (i + 1));
            t.setDaemon(true);
            threads.add(t);
            t.start();
        }
        try {
            done.await(readTimeoutMs + 1500L, TimeUnit.MILLISECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        return winner.get();
    }

    private static HttpURLConnection openGetWithRedirects(String address, String rangeHeader,
                                                          int connectTimeoutMs, int readTimeoutMs) throws IOException {
        String current = address;
        for (int redirects = 0; redirects <= UpdateDownloader.MAX_REDIRECTS; redirects++) {
            if (!UpdateRelease.trustedTransportUrl(current, false)) {
                return null;
            }
            URL url = new URL(current);
            HttpURLConnection conn = (HttpURLConnection) url.openConnection();
            conn.setConnectTimeout(connectTimeoutMs);
            conn.setReadTimeout(readTimeoutMs);
            conn.setInstanceFollowRedirects(false);
            conn.setRequestProperty("User-Agent", "fallout2-ce-mobile/" + appVersion);
            conn.setRequestProperty("Accept", acceptHeaderForUrl(url));
            conn.setRequestProperty("Accept-Encoding", "identity");
            if (rangeHeader != null) {
                conn.setRequestProperty("Range", rangeHeader);
            }
            int status;
            try {
                status = conn.getResponseCode();
            } catch (IOException e) {
                conn.disconnect();
                throw e;
            }
            if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                String location = conn.getHeaderField("Location");
                conn.disconnect();
                if (location == null || location.isEmpty()) return null;
                current = new URL(url, location).toExternalForm();
                continue;
            }
            return conn;
        }
        return null;
    }

    static synchronized void download() {
        if (release == null || restoring || state == CHECKING || state == DOWNLOADING || state == INSTALLING) return;
        final JSONObject selected = release;
        final int run = generation;
        final long size = selected.optLong("size");
        final UpdateDownloader downloader = new UpdateDownloader(
            UpdateDownloader.Config.production("fallout2-ce-mobile/" + appVersion, BG_THREAD_FACTORY));
        activeDownloader = downloader;
        setStateLocked(DOWNLOADING);
        setErrorLocked(NO_ERROR);
        vTotal = size;
        vSpeedBytesPerSec = 0;
        worker.execute(() -> {
            File dir = storageDir(context);
            try {
                String tag = selected.getString("tag");
                String url = selected.getString("url");
                String digest = selected.getString("digest");
                synchronized (UpdateManager.class) {
                    if (run != generation || downloader.isCancelRequested()) return;
                    setReadyLocked(null);
                }
                if (!dir.isDirectory() && !dir.mkdirs()) {
                    throw new IOException("Cannot create update directory");
                }
                saveRelease(selected);

                // Keep room for remaining bytes plus installer staged copy.
                UpdateDownloader.ResumeInfo existing = UpdateDownloader.inspectExisting(
                    dir, tag, url, size, digest, UpdateDownloader.DEFAULT_BLOCK_SIZE);
                long remainingBytes = existing != null ? Math.max(0L, size - existing.completedBytes) : size;
                if (dir.getUsableSpace() < remainingBytes + size + 8 * 1024 * 1024L) {
                    throw new IOException("Not enough space for update");
                }

                List<String> candidates = UpdateRelease.candidateDownloadUrls(url, extraDownloadPrefixes);
                UpdateDownloader.Outcome outcome = downloader.download(
                    dir, tag, url, size, digest, candidates,
                    (done, totalBytes, speedBps, routeKind) -> {
                        if (run == generation) {
                            vDownloaded.set(done);
                            vTotal = totalBytes;
                            vSpeedBytesPerSec = speedBps;
                            vRouteKind = routeKind;
                        }
                    });

                if (outcome == UpdateDownloader.Outcome.PAUSED) {
                    synchronized (UpdateManager.class) {
                        if (run == generation) {
                            vDownloaded.set(downloader.lastDownloadedBytes());
                            vTotal = size;
                            vSpeedBytesPerSec = 0;
                            setStateLocked(PAUSED);
                            setErrorLocked(NO_ERROR);
                        }
                    }
                    return;
                }
                if (outcome == UpdateDownloader.Outcome.CANCELLED) {
                    UpdateDownloader.deletePartialFiles(dir, tag);
                    synchronized (UpdateManager.class) {
                        if (run == generation) {
                            setProgressLocked(0, size);
                            vSpeedBytesPerSec = 0;
                            vRouteKind = ROUTE_NONE;
                            setStateLocked(AVAILABLE);
                            setErrorLocked(NO_ERROR);
                        }
                    }
                    return;
                }

                File part = UpdateDownloader.partFile(dir, tag);
                verify(part, selected);
                File complete = new File(dir, tag + ".apk");
                if (complete.exists() && !complete.delete()) {
                    throw new IOException("Cannot replace old APK");
                }
                synchronized (UpdateManager.class) {
                    if (run != generation || downloader.isCancelRequested()) {
                        UpdateDownloader.deletePartialFiles(dir, tag);
                        return;
                    }
                    if (!part.renameTo(complete)) {
                        throw new IOException("Cannot finish APK");
                    }
                    UpdateDownloader.deletePartialFiles(dir, tag);
                    setReadyLocked(complete);
                    setProgressLocked(size, size);
                    vSpeedBytesPerSec = 0;
                    setStateLocked(DOWNLOADED);
                    setErrorLocked(NO_ERROR);
                }
            } catch (Exception e) {
                if (downloader.isCancelRequested()) {
                    synchronized (UpdateManager.class) {
                        if (run == generation) {
                            setProgressLocked(0, size);
                            vSpeedBytesPerSec = 0;
                            vRouteKind = ROUTE_NONE;
                            setStateLocked(AVAILABLE);
                            setErrorLocked(NO_ERROR);
                        }
                    }
                } else if (downloader.isPauseRequested()) {
                    synchronized (UpdateManager.class) {
                        if (run == generation) {
                            vDownloaded.set(downloader.lastDownloadedBytes());
                            vSpeedBytesPerSec = 0;
                            setStateLocked(PAUSED);
                            setErrorLocked(NO_ERROR);
                        }
                    }
                } else {
                    if (e instanceof UpdateDownloader.InvalidApkDigestException || e instanceof InvalidApkException) {
                        try {
                            UpdateDownloader.deletePartialFiles(dir, selected.optString("tag"));
                        } catch (RuntimeException ignored) {
                        }
                        synchronized (UpdateManager.class) {
                            if (run == generation) {
                                setProgressLocked(0, size);
                                vSpeedBytesPerSec = 0;
                            }
                        }
                        fail(run, INVALID_APK, "Download",
                            new InvalidApkException(e.getMessage() != null ? e.getMessage() : "digest"));
                    } else {
                        // Preserve .part & .state so Retry resumes seamlessly!
                        vDownloaded.set(downloader.lastDownloadedBytes());
                        vSpeedBytesPerSec = 0;
                        fail(run, DOWNLOAD_ERROR, "Download", e);
                    }
                }
            } finally {
                if (activeDownloader == downloader) {
                    activeDownloader = null;
                }
            }
        });
    }

    static synchronized void pause() {
        if (state != DOWNLOADING) return;
        UpdateDownloader dl = activeDownloader;
        if (dl != null) {
            dl.requestPause();
            vSpeedBytesPerSec = 0;
            setStateLocked(PAUSED);
            setErrorLocked(NO_ERROR);
        }
    }

    static synchronized void cancel() {
        if (state != DOWNLOADING && state != PAUSED) return;
        UpdateDownloader dl = activeDownloader;
        if (dl != null) {
            dl.requestCancel();
        }
        final JSONObject selected = release;
        setProgressLocked(0, selected != null ? selected.optLong("size") : 0);
        vSpeedBytesPerSec = 0;
        vRouteKind = ROUTE_NONE;
        setStateLocked(selected != null ? AVAILABLE : IDLE);
        setErrorLocked(NO_ERROR);
        if (selected != null) {
            final String tag = selected.optString("tag");
            worker.execute(() -> UpdateDownloader.deletePartialFiles(storageDir(context), tag));
        }
    }

    static synchronized void deleteDownload() {
        if (state == CHECKING || state == DOWNLOADING || state == INSTALLING || release == null) return;
        setReadyLocked(null);
        setProgressLocked(0, release.optLong("size"));
        vSpeedBytesPerSec = 0;
        vRouteKind = ROUTE_NONE;
        setStateLocked(AVAILABLE);
        setErrorLocked(NO_ERROR);
        final JSONObject selected = release;
        worker.execute(() -> {
            try {
                clearStorageDir();
                saveRelease(selected);
            } catch (IOException e) { Log.w(TAG, "Cannot remove download", e); }
        });
    }

    // Called on the activity's UI thread. Prefers ACTION_VIEW via UpdateFileProvider
    // (reliable across MIUI/HyperOS, ColorOS, OriginOS, HarmonyOS, ZUI) and falls
    // back to PackageInstaller.Session if no package installer activity resolves.
    static synchronized void install(Activity activity, long token) {
        if (!activeScreen || token != screenToken || !foreground || readyFile == null
            || (state != DOWNLOADED && state != PERMISSION && state != ERROR)) return;
        if (!canInstall()) {
            setStateLocked(PERMISSION);
            try {
                activity.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + context.getPackageName())));
            } catch (RuntimeException e) { fail(generation, INSTALL_ERROR, "Permission", e); }
            return;
        }
        final File apk = readyFile;
        final JSONObject selected = release;
        final int run = generation;
        setStateLocked(INSTALLING);
        setErrorLocked(NO_ERROR);
        worker.execute(() -> {
            try {
                verify(apk, selected);
            } catch (Exception e) {
                if (e instanceof InvalidApkException) {
                    synchronized (UpdateManager.class) { setReadyLocked(null); }
                    if (!apk.delete()) Log.w(TAG, "Cannot remove invalid APK");
                }
                fail(run, e instanceof InvalidApkException ? INVALID_APK : INSTALL_ERROR, "Install", e);
                return;
            }

            synchronized (UpdateManager.class) {
                if (!activeScreen || token != screenToken || !foreground || run != generation) {
                    if (run == generation) setStateLocked(DOWNLOADED);
                    return;
                }
            }

            // Launch ACTION_VIEW on the UI thread first (best domestic ROM compatibility).
            final boolean[] viewLaunched = new boolean[1];
            final CountDownLatch latch = new CountDownLatch(1);
            activity.runOnUiThread(() -> {
                try {
                    Uri uri = UpdateFileProvider.contentUri(context.getPackageName(), apk);
                    Intent viewIntent = new Intent(Intent.ACTION_VIEW)
                        .setDataAndType(uri, UpdateFileProvider.APK_MIME_TYPE)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
                    synchronized (UpdateManager.class) {
                        if (!activeScreen || token != screenToken || !foreground || run != generation) {
                            if (run == generation) setStateLocked(DOWNLOADED);
                            return;
                        }
                        externalInstallLaunchedAtMs = SystemClock.elapsedRealtime();
                        externalInstallLeftForeground = false;
                    }
                    activity.startActivity(viewIntent);
                    viewLaunched[0] = true;
                } catch (ActivityNotFoundException | SecurityException | IllegalArgumentException e) {
                    synchronized (UpdateManager.class) {
                        externalInstallLaunchedAtMs = 0;
                        externalInstallLeftForeground = false;
                    }
                    Log.w(TAG, "ACTION_VIEW installer unavailable, falling back to PackageInstaller", e);
                } finally {
                    latch.countDown();
                }
            });
            try {
                latch.await(5000L, TimeUnit.MILLISECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
            if (viewLaunched[0]) {
                return;
            }

            installViaPackageInstaller(apk, token, run);
        });
    }

    private static void installViaPackageInstaller(File apk, long token, int run) {
        PackageInstaller installer = context.getPackageManager().getPackageInstaller();
        int id = -1;
        boolean committed = false;
        try {
            PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(context.getPackageName());
            params.setSize(apk.length());
            if (Build.VERSION.SDK_INT >= 31) params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED);
            id = installer.createSession(params);
            try (PackageInstaller.Session session = installer.openSession(id)) {
                try (InputStream in = new FileInputStream(apk); OutputStream out = session.openWrite("base.apk", 0, apk.length())) {
                    byte[] buffer = new byte[65536];
                    int count;
                    while ((count = in.read(buffer)) != -1) out.write(buffer, 0, count);
                    session.fsync(out);
                }
                synchronized (UpdateManager.class) {
                    if (!activeScreen || token != screenToken || !foreground || run != generation) {
                        if (run == generation) setStateLocked(DOWNLOADED);
                        return;
                    }
                    sessionId = id;
                    sessionScreenToken = token;
                    Intent result = new Intent(INSTALL_ACTION).setPackage(context.getPackageName());
                    int flags = PendingIntent.FLAG_UPDATE_CURRENT;
                    if (Build.VERSION.SDK_INT >= 31) flags |= PendingIntent.FLAG_MUTABLE;
                    sessionResult = PendingIntent.getBroadcast(context, id, result, flags);
                    session.commit(sessionResult.getIntentSender());
                    committed = true;
                }
            }
        } catch (Exception e) {
            fail(run, INSTALL_ERROR, "Install", e);
        } finally {
            if (!committed && id != -1) {
                abandon(installer, id);
                synchronized (UpdateManager.class) { if (sessionId == id) finishSession(); }
            }
        }
    }

    static synchronized void installResult(Activity activity, Intent intent) {
        if (sessionId < 0 || !INSTALL_ACTION.equals(intent.getAction())
            || intent.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1) != sessionId) return;
        int result = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        if (result == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            Intent confirmation = intent.getParcelableExtra(Intent.EXTRA_INTENT);
            if (activeScreen && sessionScreenToken == screenToken && foreground && confirmation != null) {
                try { activity.startActivity(confirmation.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); }
                catch (RuntimeException e) {
                    abandon(context.getPackageManager().getPackageInstaller(), sessionId);
                    finishSession();
                    fail(generation, INSTALL_ERROR, "Confirmation", e);
                }
            } else {
                abandon(context.getPackageManager().getPackageInstaller(), sessionId);
                finishSession();
                setStateLocked(DOWNLOADED);
            }
        } else if (result == PackageInstaller.STATUS_SUCCESS) {
            finishSession();
            setStateLocked(UP_TO_DATE);
            setReadyLocked(null);
            release = null;
            worker.execute(UpdateManager::clearStorageDir);
        } else if (result == PackageInstaller.STATUS_FAILURE_ABORTED) {
            finishSession();
            setStateLocked(DOWNLOADED);
            setErrorLocked(NO_ERROR);
        } else {
            finishSession();
            Log.w(TAG, "Installer status " + result + ": " + intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
            setStateLocked(ERROR);
            setErrorLocked(INSTALL_ERROR);
            problem = "installer status " + result;
        }
    }

    private static void finishSession() {
        if (sessionResult != null) sessionResult.cancel();
        sessionResult = null;
        sessionId = -1;
    }

    private static boolean canInstall() {
        return Build.VERSION.SDK_INT < 26 || context.getPackageManager().canRequestPackageInstalls();
    }

    private static void abandon(PackageInstaller installer, int id) {
        try { installer.abandonSession(id); }
        catch (RuntimeException e) { Log.w(TAG, "Cannot abandon session", e); }
    }

    private static long code(PackageInfo info) {
        return Build.VERSION.SDK_INT >= 28 ? info.getLongVersionCode() : info.versionCode;
    }

    @SuppressWarnings("deprecation")
    static byte[][] signers(PackageInfo info) {
        if (info == null) return null;
        Signature[] values = Build.VERSION.SDK_INT >= 28 && info.signingInfo != null
            ? info.signingInfo.getApkContentsSigners() : null;
        if (values == null || values.length == 0) values = info.signatures;
        if (values == null || values.length == 0) return null;
        byte[][] bytes = new byte[values.length][];
        for (int index = 0; index < values.length; index++) {
            if (values[index] == null) return null;
            bytes[index] = values[index].toByteArray();
        }
        return bytes;
    }

    @SuppressWarnings("deprecation")
    private static void verify(File apk, JSONObject selected) throws PackageManager.NameNotFoundException, IOException {
        PackageManager pm = context.getPackageManager();
        int flags = Build.VERSION.SDK_INT >= 28
            ? PackageManager.GET_SIGNING_CERTIFICATES | PackageManager.GET_SIGNATURES
            : PackageManager.GET_SIGNATURES;
        PackageInfo installed = pm.getPackageInfo(context.getPackageName(), flags);
        String reason = apkProblem(pm, context.getPackageName(), installed, apk, selected);
        if (reason != null) {
            Log.w(TAG, "Update APK rejected: " + reason + " (Android " + Build.VERSION.SDK_INT + ")");
            throw new InvalidApkException(reason);
        }
    }

    private static boolean passes(File apk, JSONObject selected) throws PackageManager.NameNotFoundException, IOException {
        try {
            verify(apk, selected);
            return true;
        } catch (InvalidApkException e) {
            return false;
        }
    }

    @SuppressWarnings("deprecation")
    static String apkProblem(PackageManager pm, String packageName, PackageInfo installed, File apk, JSONObject selected) throws IOException {
        long size = selected.optLong("size");
        if (size <= 0 || size > UpdateRelease.MAX_APK_SIZE || apk.length() != size) return "size " + apk.length() + " of " + size;
        if (!UpdateRelease.matchesDigest(apk, selected.optString("digest"))) return "digest";
        int flags = Build.VERSION.SDK_INT >= 28 ? PackageManager.GET_SIGNING_CERTIFICATES | PackageManager.GET_SIGNATURES : PackageManager.GET_SIGNATURES;
        PackageInfo candidate = pm.getPackageArchiveInfo(apk.getAbsolutePath(), flags);
        if (candidate == null) return "not parsed";
        if (!packageName.equals(candidate.packageName)) return "package " + candidate.packageName;
        if (UpdateRelease.RELEASE_PACKAGE.equals(packageName)
            && (candidate.applicationInfo == null || (candidate.applicationInfo.flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0)) return "debuggable";
        if (!UpdateRelease.tagMatchesVersionName(selected.optString("tag"), candidate.versionName)) {
            return "version name " + candidate.versionName;
        }
        if (code(candidate) != selected.optLong("version") || code(candidate) <= code(installed)) return "version code " + code(candidate) + " over " + code(installed);
        byte[][] installedSigners = signers(installed);
        byte[][] candidateSigners = signers(candidate);
        if (!UpdateRelease.sameSigners(installedSigners, candidateSigners)) {
            return "signers " + (installedSigners == null ? "none" : installedSigners.length) + " installed, " + (candidateSigners == null ? "none" : candidateSigners.length) + " in the APK";
        }
        if (!UpdateRelease.matchesPinnedReleaseSigner(packageName, candidateSigners)) {
            return "pinned signer mismatch";
        }
        return null;
    }

    // Stored in no-backup internal files so Android's cache cleaner never
    // evicts a paused resumable download under storage pressure.
    static File storageDir(Context ctx) {
        File base = null;
        if (Build.VERSION.SDK_INT >= 21) {
            base = ctx.getNoBackupFilesDir();
        }
        if (base == null) {
            base = ctx.getFilesDir();
        }
        return new File(base, "update");
    }

    private static void deleteDirFiles(File dir) {
        if (dir == null || !dir.isDirectory()) return;
        File[] files = dir.listFiles();
        if (files != null) {
            for (File file : files) {
                if (file.isFile() && !file.delete()) {
                    Log.w(TAG, "Cannot remove update file " + file.getName());
                }
            }
        }
    }

    private static void clearStorageDir() {
        if (context == null) return;
        deleteDirFiles(storageDir(context));
    }

    private static void saveRelease(JSONObject value) throws IOException {
        File directory = storageDir(context);
        if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("Cannot create update directory");
        File temp = new File(directory, "release.tmp");
        try (FileOutputStream out = new FileOutputStream(temp)) {
            out.write(value.toString().getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        }
        File target = new File(directory, "release.json");
        if (target.exists() && !target.delete()) {
            // Continue attempting atomic rename.
        }
        if (!temp.renameTo(target)) throw new IOException("Cannot keep release metadata");
    }

    private static void restore(int run, String repo) {
        JSONObject saved = null;
        File apk = null;
        UpdateDownloader.ResumeInfo resumeInfo = null;
        try {
            synchronized (UpdateManager.class) { if (run != generation) return; }
            // Clean legacy cacheDir/update left by older builds.
            deleteDirFiles(new File(context.getCacheDir(), "update"));
            PackageInstaller installer = context.getPackageManager().getPackageInstaller();
            for (PackageInstaller.SessionInfo session : installer.getMySessions()) {
                abandon(installer, session.getSessionId());
            }
            File dir = storageDir(context);
            File metadata = new File(dir, "release.json");
            if (metadata.isFile()) {
                try (InputStream in = new FileInputStream(metadata)) {
                    saved = new JSONObject(readLimited(in));
                }
                String tag = saved.optString("tag");
                String url = saved.optString("url");
                long size = saved.optLong("size");
                String digest = saved.optString("digest");
                if (!repo.equals(saved.optString("repo"))
                    || UpdateRelease.versionCode(tag) != saved.optLong("version")
                    || saved.optLong("version") <= installedVersion
                    || !UpdateRelease.validAsset(url, repo, tag, size, digest)) {
                    saved = null;
                    clearStorageDir();
                } else {
                    File complete = new File(dir, tag + ".apk");
                    if (complete.isFile() && passes(complete, saved)) {
                        apk = complete;
                        UpdateDownloader.deletePartialFiles(dir, tag);
                    } else {
                        if (complete.exists() && !complete.delete()) {
                            Log.w(TAG, "Cannot remove invalid cached APK");
                        }
                        // Preserve valid resumable partial download across restarts!
                        resumeInfo = UpdateDownloader.inspectExisting(
                            dir, tag, url, size, digest, UpdateDownloader.DEFAULT_BLOCK_SIZE);
                        if (resumeInfo == null) {
                            UpdateDownloader.deletePartialFiles(dir, tag);
                        }
                    }
                }
            } else {
                clearStorageDir();
            }
        } catch (Exception e) {
            saved = null;
            apk = null;
            resumeInfo = null;
            clearStorageDir();
            Log.w(TAG, "Cannot restore update", e);
        }
        synchronized (UpdateManager.class) {
            if (run != generation) return;
            release = saved;
            setReadyLocked(apk);
            long size = saved == null ? 0 : saved.optLong("size");
            if (apk != null) {
                setProgressLocked(apk.length(), size);
                setStateLocked(DOWNLOADED);
            } else if (resumeInfo != null && resumeInfo.completedBytes > 0) {
                setProgressLocked(resumeInfo.completedBytes, size);
                setStateLocked(PAUSED);
            } else {
                setProgressLocked(0, size);
                setStateLocked(saved == null ? IDLE : AVAILABLE);
            }
            setErrorLocked(NO_ERROR);
            restoring = false;
            if (pendingCheck) {
                boolean manual = pendingManual;
                pendingCheck = pendingManual = false;
                check(manual);
            }
        }
    }

    static String acceptHeaderForUrl(URL url) {
        return url != null && "api.github.com".equalsIgnoreCase(url.getHost())
            ? "application/vnd.github+json" : "*/*";
    }

    private static String readLimited(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        long started = System.nanoTime();
        int count;
        while ((count = in.read(buffer)) != -1) {
            if (System.nanoTime() - started > 30 * 1000000000L) throw new IOException("Release metadata timed out");
            if (out.size() + count > UpdateRelease.MAX_METADATA_SIZE) throw new IOException("Release metadata too large");
            out.write(buffer, 0, count);
        }
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }

    private static synchronized void fail(int run, int reason, String operation, Exception e) {
        Log.w(TAG, operation + " failed", e);
        if (run == generation) {
            setStateLocked(ERROR);
            setErrorLocked(reason);
            problem = operation.toLowerCase(Locale.ROOT) + " " + e.getClass().getSimpleName()
                + (e instanceof InvalidApkException && e.getMessage() != null ? ": " + e.getMessage() : "");
        }
    }

    private static final class ServiceException extends IOException { }
    private static final class InvalidApkException extends IOException {
        InvalidApkException(String check) { super(check); }
    }
}
