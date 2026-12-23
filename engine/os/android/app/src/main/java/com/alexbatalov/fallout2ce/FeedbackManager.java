package com.alexbatalov.fallout2ce;

import android.content.Context;
import android.os.Build;
import android.os.Process;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;

// Android coordinator for one-click direct email feedback (woden3702@gmail.com)
// with multi-CDN hot-updatable relay discovery and silent offline outbox retry.
final class FeedbackManager {
    private static final String TAG = "F2Feedback";
    static final int STATE_IDLE = 0;
    static final int STATE_SENDING = 1;
    static final int STATE_SENT = 2;
    static final int STATE_QUEUED_OFFLINE = 3;
    static final int STATE_ERROR = 4;

    private static final String ENDPOINTS_CACHE_FILE = "feedback_endpoints_cache.json";
    private static final long STARTUP_FLUSH_DELAY_MS = 8000L;

    private static volatile Context appContext = null;
    private static volatile File outboxDir = null;
    private static volatile File endpointsCacheFile = null;
    private static volatile String customEndpoint = "";

    private static volatile int currentState = STATE_IDLE;
    private static volatile String lastTicket = "";
    private static volatile String lastError = "";
    private static volatile int cachedOutboxCount = 0;
    private static final AtomicBoolean flushScheduled = new AtomicBoolean(false);
    private static final AtomicBoolean submitting = new AtomicBoolean(false);

    private FeedbackManager() {
    }

    static void initialize(Context context) {
        if (context == null) {
            return;
        }
        Context app = context.getApplicationContext() != null ? context.getApplicationContext() : context;
        appContext = app;
        File base = Build.VERSION.SDK_INT >= 21 ? app.getNoBackupFilesDir() : app.getFilesDir();
        outboxDir = new File(base, "feedback_outbox");
        endpointsCacheFile = new File(base, ENDPOINTS_CACHE_FILE);
        cachedOutboxCount = FeedbackClient.countOutboxFiles(outboxDir);

        if (cachedOutboxCount > 0 && flushScheduled.compareAndSet(false, true)) {
            Thread flusher = new Thread(() -> {
                Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
                try {
                    Thread.sleep(STARTUP_FLUSH_DELAY_MS);
                } catch (InterruptedException ignored) {
                    return;
                }
                flushOutboxNow();
            }, "feedback-outbox-flush");
            flusher.setDaemon(true);
            flusher.start();
        }
    }

    static void configureEndpoint(String endpoint) {
        customEndpoint = endpoint != null ? endpoint.trim() : "";
    }

    static int state() {
        return currentState;
    }

    static String ticket() {
        return lastTicket;
    }

    static String error() {
        return lastError;
    }

    static int outboxCount() {
        return cachedOutboxCount;
    }

    static void reset() {
        if (submitting.get()) {
            return;
        }
        currentState = STATE_IDLE;
        lastTicket = "";
        lastError = "";
    }

    static void submitAsync(
            final String category,
            final String summary,
            final String userNote,
            final String summaryReport,
            final String engineFullText) {
        if (!submitting.compareAndSet(false, true)) {
            return;
        }
        currentState = STATE_SENDING;
        lastTicket = "";
        lastError = "";

        final Context ctx = appContext;
        final File outbox = outboxDir;
        Thread worker = new Thread(() -> {
            Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
            try {
                String fullDiagnostic = (ctx != null)
                        ? CrashLog.buildFullDiagnosticText(ctx, engineFullText != null && !engineFullText.isEmpty() ? engineFullText : summaryReport, category, userNote)
                        : (engineFullText != null ? engineFullText : (summaryReport != null ? summaryReport : ""));
                String buildLine = "Fallout 2 Handheld v" + BuildConfig.VERSION_NAME + " (" + BuildConfig.VERSION_CODE + ") Android " + Build.VERSION.RELEASE + " " + Build.MODEL;
                String json = FeedbackClient.buildPayloadJson(
                        category,
                        summary,
                        userNote,
                        buildLine,
                        summaryReport,
                        fullDiagnostic,
                        System.currentTimeMillis() / 1000L);
                byte[] gzip = FeedbackClient.gzipBytes(json.getBytes(StandardCharsets.UTF_8));

                List<String> endpoints = resolveEndpoints(true);
                if (endpoints.isEmpty()) {
                    enqueueSafely(outbox, gzip);
                    lastError = "relay_unconfigured";
                    currentState = STATE_QUEUED_OFFLINE;
                    return;
                }

                FeedbackClient.SubmitResult res = FeedbackClient.submitWithFailover(endpoints, gzip, false);
                if (res.ok) {
                    lastTicket = res.ticket;
                    lastError = "";
                    currentState = STATE_SENT;
                    // Opportunistically flush older offline reports while endpoint is healthy.
                    flushOutboxInternal(outbox, endpoints);
                } else if (res.permanentRejection) {
                    lastError = res.error;
                    currentState = STATE_ERROR;
                } else {
                    enqueueSafely(outbox, gzip);
                    lastError = res.error;
                    currentState = STATE_QUEUED_OFFLINE;
                }
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "Feedback submit failed", e);
                lastError = "io_error";
                currentState = STATE_ERROR;
            } finally {
                submitting.set(false);
            }
        }, "feedback-submit");
        worker.setDaemon(true);
        worker.start();
    }

    private static void flushOutboxNow() {
        File outbox = outboxDir;
        if (outbox == null || FeedbackClient.countOutboxFiles(outbox) == 0) {
            return;
        }
        List<String> endpoints = resolveEndpoints(true);
        if (endpoints.isEmpty()) {
            return;
        }
        flushOutboxInternal(outbox, endpoints);
    }

    private static void flushOutboxInternal(File outbox, List<String> endpoints) {
        if (outbox == null || endpoints.isEmpty()) {
            return;
        }
        FeedbackClient.OutboxFlushResult res = FeedbackClient.flushOutbox(outbox, endpoints, false);
        cachedOutboxCount = res.remaining;
        if (res.sent > 0) {
            Log.i(TAG, "Flushed " + res.sent + " offline feedback item(s); remaining=" + res.remaining);
        }
    }

    private static void enqueueSafely(File outbox, byte[] gzip) {
        if (outbox == null) {
            return;
        }
        try {
            FeedbackClient.enqueueOutbox(outbox, gzip, System.currentTimeMillis());
            cachedOutboxCount = FeedbackClient.countOutboxFiles(outbox);
        } catch (IOException e) {
            Log.w(TAG, "Failed to persist feedback outbox", e);
        }
    }

    private static List<String> resolveEndpoints(boolean refreshRemote) {
        Set<String> urls = new LinkedHashSet<>();
        String override = customEndpoint;
        if (FeedbackClient.isAllowedEndpointUrl(override, false)) {
            urls.add(override);
        }
        String builtIn = BuildConfig.FEEDBACK_RELAY_URL;
        if (builtIn != null && FeedbackClient.isAllowedEndpointUrl(builtIn.trim(), false)) {
            urls.add(builtIn.trim());
        }
        File cache = endpointsCacheFile;
        if (refreshRemote) {
            List<String> remote = FeedbackClient.fetchEndpointsManifest(false);
            if (!remote.isEmpty()) {
                urls.addAll(remote);
                if (cache != null) {
                    StringBuilder json = new StringBuilder("{\"version\":1,\"endpoints\":[");
                    for (int i = 0; i < remote.size(); i++) {
                        if (i > 0) {
                            json.append(',');
                        }
                        FeedbackClient.appendJsonString(json, remote.get(i));
                    }
                    json.append("]}");
                    CrashLog.writeUtf8File(cache, json.toString());
                }
                appendDefaultEndpoints(urls);
                return new ArrayList<>(urls);
            }
        }
        if (cache != null && cache.isFile()) {
            String cachedJson = MainActivity.readText(cache);
            urls.addAll(FeedbackClient.parseEndpointsManifestJson(cachedJson, false));
        }
        appendDefaultEndpoints(urls);
        return new ArrayList<>(urls);
    }

    private static void appendDefaultEndpoints(Set<String> urls) {
        for (String endpoint : FeedbackClient.DEFAULT_FEEDBACK_ENDPOINTS) {
            if (FeedbackClient.isAllowedEndpointUrl(endpoint, false)) {
                urls.add(endpoint);
            }
        }
    }
}
