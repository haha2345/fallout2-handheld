package com.alexbatalov.fallout2ce;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Properties;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

// Pure JDK 8 segmented multi-mirror HTTP Range downloader with crash-safe
// breakpoint resume, HTML-hijack rejection, slow-mirror failover, and
// post-download SHA-256 tamper recovery. Zero android.* / org.json.* imports
// so standalone javac CI tests compile cleanly without Android SDK jars.
final class UpdateDownloader {
    static final int DEFAULT_BLOCK_SIZE = 512 * 1024;
    static final int DEFAULT_MAX_THREADS = 3;
    static final int DEFAULT_CONNECT_TIMEOUT_MS = 5000;
    static final int DEFAULT_READ_TIMEOUT_MS = 8000;
    static final long DEFAULT_MIN_BLOCK_SPEED_BPS = 12 * 1024L;
    static final long DEFAULT_STALL_GRACE_MS = 8000L;
    static final int MAX_REDIRECTS = 5;

    static final int ROUTE_NONE = 0;
    static final int ROUTE_DIRECT = 1;
    static final int ROUTE_MIRROR = 2;

    enum Outcome {
        COMPLETED,
        PAUSED,
        CANCELLED,
    }

    interface ProgressListener {
        void onProgress(long downloadedBytes, long totalBytes, long speedBytesPerSec, int routeKind);
    }

    static final class InvalidApkDigestException extends IOException {
        InvalidApkDigestException(String message) {
            super(message);
        }
    }

    static final class ResumeInfo {
        final File partFile;
        final File stateFile;
        final long completedBytes;
        final long totalBytes;
        final int completedBlocks;
        final int totalBlocks;

        ResumeInfo(File partFile, File stateFile, long completedBytes, long totalBytes,
                   int completedBlocks, int totalBlocks) {
            this.partFile = partFile;
            this.stateFile = stateFile;
            this.completedBytes = completedBytes;
            this.totalBytes = totalBytes;
            this.completedBlocks = completedBlocks;
            this.totalBlocks = totalBlocks;
        }
    }

    static final class Config {
        final int blockSize;
        final int maxThreads;
        final int connectTimeoutMs;
        final int readTimeoutMs;
        final long minBlockSpeedBps;
        final long stallGraceMs;
        final boolean allowLoopback;
        final String userAgent;
        final ThreadFactory threadFactory;

        Config(int blockSize, int maxThreads, int connectTimeoutMs, int readTimeoutMs,
               long minBlockSpeedBps, long stallGraceMs, boolean allowLoopback,
               String userAgent, ThreadFactory threadFactory) {
            this.blockSize = blockSize > 0 ? blockSize : DEFAULT_BLOCK_SIZE;
            this.maxThreads = maxThreads > 0 ? maxThreads : DEFAULT_MAX_THREADS;
            this.connectTimeoutMs = connectTimeoutMs > 0 ? connectTimeoutMs : DEFAULT_CONNECT_TIMEOUT_MS;
            this.readTimeoutMs = readTimeoutMs > 0 ? readTimeoutMs : DEFAULT_READ_TIMEOUT_MS;
            this.minBlockSpeedBps = minBlockSpeedBps >= 0 ? minBlockSpeedBps : DEFAULT_MIN_BLOCK_SPEED_BPS;
            this.stallGraceMs = stallGraceMs > 0 ? stallGraceMs : DEFAULT_STALL_GRACE_MS;
            this.allowLoopback = allowLoopback;
            this.userAgent = userAgent != null && !userAgent.isEmpty() ? userAgent : "fallout2-ce-mobile";
            this.threadFactory = threadFactory != null ? threadFactory : new DefaultThreadFactory();
        }

        static Config production(String userAgent, ThreadFactory threadFactory) {
            return new Config(DEFAULT_BLOCK_SIZE, DEFAULT_MAX_THREADS,
                DEFAULT_CONNECT_TIMEOUT_MS, DEFAULT_READ_TIMEOUT_MS,
                DEFAULT_MIN_BLOCK_SPEED_BPS, DEFAULT_STALL_GRACE_MS,
                false, userAgent, threadFactory);
        }
    }

    private static final class DefaultThreadFactory implements ThreadFactory {
        private final AtomicInteger counter = new AtomicInteger(1);

        @Override
        public Thread newThread(Runnable r) {
            Thread t = new Thread(r, "ota-dl-" + counter.getAndIncrement());
            t.setDaemon(true);
            return t;
        }
    }

    private final Config config;
    private final AtomicBoolean pauseRequested = new AtomicBoolean(false);
    private final AtomicBoolean cancelRequested = new AtomicBoolean(false);
    private final Set<HttpURLConnection> activeConnections =
        Collections.newSetFromMap(new ConcurrentHashMap<HttpURLConnection, Boolean>());
    private volatile long lastDownloadedBytes;
    private volatile long lastSpeedBytesPerSec;
    private volatile int lastRouteKind = ROUTE_NONE;

    UpdateDownloader(Config config) {
        this.config = config;
    }

    void requestPause() {
        pauseRequested.set(true);
        abortConnections();
    }

    void requestCancel() {
        cancelRequested.set(true);
        abortConnections();
    }

    boolean isPauseRequested() {
        return pauseRequested.get();
    }

    boolean isCancelRequested() {
        return cancelRequested.get();
    }

    long lastDownloadedBytes() {
        return lastDownloadedBytes;
    }

    long lastSpeedBytesPerSec() {
        return lastSpeedBytesPerSec;
    }

    int lastRouteKind() {
        return lastRouteKind;
    }

    private void abortConnections() {
        for (HttpURLConnection conn : activeConnections) {
            try {
                conn.disconnect();
            } catch (RuntimeException ignored) {
                // Best effort disconnect to wake blocked socket reads.
            }
        }
    }

    static File partFile(File dir, String tag) {
        return new File(dir, tag + ".apk.part");
    }

    static File stateFile(File dir, String tag) {
        return new File(dir, tag + ".apk.state");
    }

    static void deletePartialFiles(File dir, String tag) {
        if (dir == null || tag == null || tag.isEmpty()) return;
        safeDelete(partFile(dir, tag));
        safeDelete(stateFile(dir, tag));
        safeDelete(new File(dir, tag + ".apk.state.tmp"));
    }

    private static void safeDelete(File file) {
        if (file != null && file.exists()) {
            //noinspection ResultOfMethodCallIgnored
            file.delete();
        }
    }

    static ResumeInfo inspectExisting(File dir, String tag, String canonicalUrl,
                                      long expectedSize, String expectedDigest, int blockSize) {
        if (dir == null || tag == null || expectedSize <= 0 || expectedSize > UpdateRelease.MAX_APK_SIZE) {
            return null;
        }
        int effectiveBlock = blockSize > 0 ? blockSize : DEFAULT_BLOCK_SIZE;
        File part = partFile(dir, tag);
        File state = stateFile(dir, tag);
        if (!part.isFile() || !state.isFile()) {
            return null;
        }
        Properties props = loadState(state);
        if (props == null) {
            return null;
        }
        if (!tag.equals(props.getProperty("tag"))
            || !canonicalUrl.equals(props.getProperty("url"))
            || !String.valueOf(expectedSize).equals(props.getProperty("size"))
            || !expectedDigest.equalsIgnoreCase(props.getProperty("digest", ""))
            || !String.valueOf(effectiveBlock).equals(props.getProperty("blockSize"))) {
            return null;
        }
        if (part.length() != expectedSize) {
            return null;
        }
        int totalBlocks = (int) ((expectedSize + effectiveBlock - 1L) / effectiveBlock);
        boolean[] done = decodeBitmap(props.getProperty("completedBits", ""), totalBlocks);
        if (done == null) {
            return null;
        }
        long bytes = 0;
        int count = 0;
        for (int i = 0; i < totalBlocks; i++) {
            if (done[i]) {
                count++;
                bytes += blockLength(i, effectiveBlock, expectedSize);
            }
        }
        if (count == 0) {
            return null;
        }
        return new ResumeInfo(part, state, bytes, expectedSize, count, totalBlocks);
    }

    Outcome download(File dir, String tag, String canonicalUrl, long expectedSize, String expectedDigest,
                     List<String> candidateUrls, ProgressListener listener) throws IOException {
        if (dir == null || (!dir.isDirectory() && !dir.mkdirs())) {
            throw new IOException("Cannot create update directory");
        }
        if (expectedSize <= 0 || expectedSize > UpdateRelease.MAX_APK_SIZE) {
            throw new InvalidApkDigestException("size");
        }
        if (!UpdateRelease.validDigest(expectedDigest)) {
            throw new InvalidApkDigestException("digest");
        }
        List<String> initialCandidates = new ArrayList<String>();
        if (candidateUrls != null) {
            for (String url : candidateUrls) {
                if (UpdateRelease.trustedTransportUrl(url, config.allowLoopback) && !initialCandidates.contains(url)) {
                    initialCandidates.add(url);
                }
            }
        }
        if (initialCandidates.isEmpty()) {
            throw new IOException("No trusted download route");
        }

        File part = partFile(dir, tag);
        File state = stateFile(dir, tag);
        Set<String> globalTainted = Collections.newSetFromMap(new ConcurrentHashMap<String, Boolean>());

        // Up to 2 full attempts: if an untrusted mirror silently served corrupted
        // bytes that broke SHA-256, taint the mirrors used in attempt 0 and retry
        // cleanly using the remaining routes / direct GitHub.
        for (int digestAttempt = 0; digestAttempt < 2; digestAttempt++) {
            if (cancelRequested.get()) {
                deletePartialFiles(dir, tag);
                return Outcome.CANCELLED;
            }
            if (pauseRequested.get()) {
                return Outcome.PAUSED;
            }

            List<String> attemptCandidates = new ArrayList<String>();
            for (String url : initialCandidates) {
                if (!globalTainted.contains(url)) {
                    attemptCandidates.add(url);
                }
            }
            if (attemptCandidates.isEmpty()) {
                throw new InvalidApkDigestException("digest");
            }

            Set<String> usedInAttempt = Collections.newSetFromMap(new ConcurrentHashMap<String, Boolean>());
            Outcome outcome = runAttempt(dir, part, state, tag, canonicalUrl, expectedSize, expectedDigest,
                attemptCandidates, usedInAttempt, listener);
            if (outcome != Outcome.COMPLETED) {
                if (outcome == Outcome.CANCELLED) {
                    deletePartialFiles(dir, tag);
                }
                return outcome;
            }

            if (part.length() != expectedSize) {
                deletePartialFiles(dir, tag);
                throw new InvalidApkDigestException("size " + part.length() + " of " + expectedSize);
            }
            if (UpdateRelease.matchesDigest(part, expectedDigest)) {
                safeDelete(state);
                safeDelete(new File(dir, tag + ".apk.state.tmp"));
                return Outcome.COMPLETED;
            }

            // SHA-256 mismatch! Delete corrupt partial data immediately.
            deletePartialFiles(dir, tag);
            boolean hadMirror = false;
            for (String used : usedInAttempt) {
                if (!isDirectRoute(used, canonicalUrl)) {
                    globalTainted.add(used);
                    hadMirror = true;
                }
            }
            if (!hadMirror || digestAttempt >= 1) {
                throw new InvalidApkDigestException("digest");
            }
            lastDownloadedBytes = 0;
            lastSpeedBytesPerSec = 0;
        }
        throw new InvalidApkDigestException("digest");
    }

    private Outcome runAttempt(File dir, File part, File state, String tag, String canonicalUrl,
                               long expectedSize, String expectedDigest,
                               List<String> candidates, Set<String> usedRoutes,
                               ProgressListener listener) throws IOException {
        final int blockSize = config.blockSize;
        final int totalBlocks = (int) ((expectedSize + blockSize - 1L) / blockSize);
        boolean[] completed = new boolean[totalBlocks];
        long initialBytes = 0;

        // Restore matching crash-safe state if available.
        Properties saved = state.isFile() ? loadState(state) : null;
        boolean stateMatches = saved != null
            && part.isFile()
            && part.length() == expectedSize
            && tag.equals(saved.getProperty("tag"))
            && canonicalUrl.equals(saved.getProperty("url"))
            && String.valueOf(expectedSize).equals(saved.getProperty("size"))
            && expectedDigest.equalsIgnoreCase(saved.getProperty("digest", ""))
            && String.valueOf(blockSize).equals(saved.getProperty("blockSize"));

        if (stateMatches) {
            boolean[] loadedBits = decodeBitmap(saved.getProperty("completedBits", ""), totalBlocks);
            if (loadedBits != null) {
                completed = loadedBits;
                for (int i = 0; i < totalBlocks; i++) {
                    if (completed[i]) {
                        initialBytes += blockLength(i, blockSize, expectedSize);
                    }
                }
            } else {
                stateMatches = false;
            }
        }

        if (!stateMatches) {
            if (part.exists() && !part.delete()) {
                throw new IOException("Cannot reset partial APK");
            }
            safeDelete(state);
            Arrays.fill(completed, false);
            initialBytes = 0;
        }

        final AtomicLong downloadedBytes = new AtomicLong(initialBytes);
        final AtomicLong windowBytes = new AtomicLong(0);
        final AtomicLong windowStartNs = new AtomicLong(System.nanoTime());
        final AtomicLong lastEmitMs = new AtomicLong(0);
        lastDownloadedBytes = initialBytes;

        final boolean[] completedShared = completed;
        final Object stateLock = new Object();

        try (RandomAccessFile raf = new RandomAccessFile(part, "rw")) {
            if (raf.length() != expectedSize) {
                raf.setLength(expectedSize);
            }
            final FileChannel channel = raf.getChannel();

            // Persist initial metadata before spawning workers so even an immediate
            // kill leaves a valid resumable record.
            saveStateAtomic(state, tag, canonicalUrl, expectedSize, expectedDigest, blockSize, completedShared);

            final List<String> routeList = new ArrayList<String>(candidates);
            final Set<String> taintedRoutes = Collections.newSetFromMap(new ConcurrentHashMap<String, Boolean>());
            final Set<String> noRangeRoutes = Collections.newSetFromMap(new ConcurrentHashMap<String, Boolean>());
            final List<Integer> pendingBlocks = new ArrayList<Integer>();
            for (int i = 0; i < totalBlocks; i++) {
                if (!completedShared[i]) {
                    pendingBlocks.add(Integer.valueOf(i));
                }
            }
            emitProgress(downloadedBytes.get(), expectedSize, windowBytes, windowStartNs, lastEmitMs,
                lastRouteKind, listener, true);

            if (pendingBlocks.isEmpty()) {
                channel.force(true);
                return Outcome.COMPLETED;
            }

            // Pick a fast healthy route ordering via quick first-block / Range probe
            // without wasting bandwidth. If we discover Range isn't supported anywhere
            // we fall back cleanly to a full 200 OK single-stream download.
            final AtomicReference<Throwable> fatalError = new AtomicReference<Throwable>();
            final AtomicBoolean needFullStreamFallback = new AtomicBoolean(false);
            final AtomicInteger nextRouteIdx = new AtomicInteger(0);
            final AtomicInteger remaining = new AtomicInteger(pendingBlocks.size());
            final int workerCount = Math.min(config.maxThreads, Math.min(pendingBlocks.size(), Math.max(1, routeList.size())));
            final int[] blockAttempts = new int[totalBlocks];
            final int maxBlockAttempts = Math.max(4, routeList.size() * 2);

            Runnable workerTask = new Runnable() {
                @Override
                public void run() {
                    byte[] buffer = new byte[64 * 1024];
                    while (!pauseRequested.get() && !cancelRequested.get() && fatalError.get() == null && !needFullStreamFallback.get()) {
                        int blockIndex = -1;
                        synchronized (stateLock) {
                            if (!pendingBlocks.isEmpty()) {
                                blockIndex = pendingBlocks.remove(0).intValue();
                            }
                        }
                        if (blockIndex < 0) {
                            return;
                        }

                        long start = (long) blockIndex * blockSize;
                        int len = blockLength(blockIndex, blockSize, expectedSize);
                        long end = start + len - 1L;
                        boolean done = false;
                        long blockWritten = 0;
                        int routeStart = nextRouteIdx.getAndIncrement();

                        for (int r = 0; r < routeList.size() && !pauseRequested.get() && !cancelRequested.get() && fatalError.get() == null; r++) {
                            String route = routeList.get((routeStart + r) % routeList.size());
                            if (taintedRoutes.contains(route) || noRangeRoutes.contains(route)) {
                                continue;
                            }
                            int routeKind = isDirectRoute(route, canonicalUrl) ? ROUTE_DIRECT : ROUTE_MIRROR;
                            lastRouteKind = routeKind;
                            usedRoutes.add(route);

                            blockWritten = 0;
                            HttpURLConnection conn = null;
                            try {
                                conn = openConnection(route, start, end);
                                int status = conn.getResponseCode();
                                String contentType = conn.getContentType();
                                if (UpdateRelease.isHtmlContentType(contentType)) {
                                    taintedRoutes.add(route);
                                    continue;
                                }
                                if (status == 416) {
                                    // Range not satisfiable; mark route and retry elsewhere or reset later.
                                    noRangeRoutes.add(route);
                                    continue;
                                }
                                if (status == 200) {
                                    // Server ignored Range! Never write a full stream into block > 0.
                                    noRangeRoutes.add(route);
                                    if (start == 0) {
                                        // Could serve full stream via 200 OK fallback if no Range mirror works.
                                    }
                                    continue;
                                }
                                if (status != 206) {
                                    if (status == 403 || status == 404 || status == 429 || status >= 500) {
                                        taintedRoutes.add(route);
                                    }
                                    continue;
                                }

                                long[] cr = UpdateRelease.parseContentRange(conn.getHeaderField("Content-Range"));
                                if (cr == null || cr[0] != start || cr[1] != end || cr[2] != expectedSize) {
                                    taintedRoutes.add(route);
                                    continue;
                                }

                                long blockStartNs = System.nanoTime();
                                try (InputStream in = conn.getInputStream()) {
                                    while (blockWritten < len && !pauseRequested.get() && !cancelRequested.get()) {
                                        int toRead = (int) Math.min(buffer.length, len - blockWritten);
                                        int read = in.read(buffer, 0, toRead);
                                        if (read == -1) {
                                            break;
                                        }
                                        if (read == 0) {
                                            continue;
                                        }
                                        if (blockIndex == 0 && blockWritten == 0 && len >= 4) {
                                            if (read < 4) {
                                                int filled = read;
                                                while (filled < 4) {
                                                    int more = in.read(buffer, filled, 4 - filled);
                                                    if (more == -1) break;
                                                    filled += more;
                                                }
                                                read = filled;
                                            }
                                            if (!UpdateRelease.hasZipMagic(buffer, read)) {
                                                taintedRoutes.add(route);
                                                throw new IOException("Invalid APK magic header");
                                            }
                                        }
                                        ByteBuffer bb = ByteBuffer.wrap(buffer, 0, read);
                                        long pos = start + blockWritten;
                                        while (bb.hasRemaining()) {
                                            pos += channel.write(bb, pos);
                                        }
                                        blockWritten += read;
                                        long totalNow = downloadedBytes.addAndGet(read);
                                        windowBytes.addAndGet(read);
                                        lastDownloadedBytes = totalNow;
                                        emitProgress(totalNow, expectedSize, windowBytes, windowStartNs, lastEmitMs,
                                            routeKind, listener, false);

                                        if (config.minBlockSpeedBps > 0 && blockWritten < len) {
                                            long elapsedMs = (System.nanoTime() - blockStartNs) / 1_000_000L;
                                            if (elapsedMs >= config.stallGraceMs) {
                                                long bps = (blockWritten * 1000L) / Math.max(elapsedMs, 1L);
                                                if (bps < config.minBlockSpeedBps) {
                                                    taintedRoutes.add(route);
                                                    throw new IOException("Slow mirror stalled");
                                                }
                                            }
                                        }
                                    }
                                }
                                if (cancelRequested.get()) {
                                    long totalNow = downloadedBytes.addAndGet(-blockWritten);
                                    lastDownloadedBytes = Math.max(0L, totalNow);
                                    return;
                                }
                                if (blockWritten == len) {
                                    done = true;
                                    break;
                                }
                                if (pauseRequested.get()) {
                                    // Subtract partial block bytes so persisted completedBits stays exact.
                                    long totalNow = downloadedBytes.addAndGet(-blockWritten);
                                    lastDownloadedBytes = Math.max(0L, totalNow);
                                    return;
                                }
                                // Short read: roll back bytes counted for this incomplete block and retry.
                                long totalNow = downloadedBytes.addAndGet(-blockWritten);
                                lastDownloadedBytes = Math.max(0L, totalNow);
                                blockWritten = 0;
                            } catch (IOException e) {
                                if (blockWritten > 0) {
                                    long totalNow = downloadedBytes.addAndGet(-blockWritten);
                                    lastDownloadedBytes = Math.max(0L, totalNow);
                                    blockWritten = 0;
                                }
                                if (pauseRequested.get() || cancelRequested.get()) {
                                    return;
                                }
                                // Try the next mirror route transparently.
                            } finally {
                                disconnectQuietly(conn);
                            }
                        }

                        if (done) {
                            synchronized (stateLock) {
                                completedShared[blockIndex] = true;
                                try {
                                    saveStateAtomic(state, tag, canonicalUrl, expectedSize, expectedDigest, blockSize, completedShared);
                                } catch (IOException e) {
                                    fatalError.compareAndSet(null, e);
                                    return;
                                }
                            }
                            remaining.decrementAndGet();
                            emitProgress(downloadedBytes.get(), expectedSize, windowBytes, windowStartNs, lastEmitMs,
                                lastRouteKind, listener, true);
                        } else if (!pauseRequested.get() && !cancelRequested.get()) {
                            boolean retryable;
                            boolean allNoRange;
                            synchronized (stateLock) {
                                blockAttempts[blockIndex]++;
                                allNoRange = taintedRoutes.size() + noRangeRoutes.size() >= routeList.size()
                                    && !noRangeRoutes.isEmpty();
                                if (allNoRange) {
                                    needFullStreamFallback.set(true);
                                    return;
                                }
                                retryable = blockAttempts[blockIndex] < maxBlockAttempts
                                    && taintedRoutes.size() < routeList.size();
                                if (retryable) {
                                    pendingBlocks.add(Integer.valueOf(blockIndex));
                                }
                            }
                            if (!retryable) {
                                fatalError.compareAndSet(null, new IOException("All download routes failed for block " + blockIndex));
                                return;
                            }
                            try {
                                Thread.sleep(150L);
                            } catch (InterruptedException ie) {
                                Thread.currentThread().interrupt();
                                return;
                            }
                        }
                    }
                }
            };

            List<Thread> threads = new ArrayList<Thread>(workerCount);
            for (int i = 0; i < workerCount; i++) {
                Thread t = config.threadFactory.newThread(workerTask);
                threads.add(t);
                t.start();
            }
            for (Thread t : threads) {
                try {
                    t.join();
                } catch (InterruptedException ie) {
                    Thread.currentThread().interrupt();
                    pauseRequested.set(true);
                    abortConnections();
                }
            }

            if (cancelRequested.get()) {
                return Outcome.CANCELLED;
            }
            if (pauseRequested.get()) {
                channel.force(true);
                saveStateAtomic(state, tag, canonicalUrl, expectedSize, expectedDigest, blockSize, completedShared);
                return remaining.get() == 0 ? Outcome.COMPLETED : Outcome.PAUSED;
            }

            if (needFullStreamFallback.get()) {
                // Fall back to a clean sequential 200 OK full stream on routes that
                // ignored Range (or any untainted route).
                Outcome fallback = downloadFullStream200(channel, state, tag, canonicalUrl, expectedSize,
                    expectedDigest, blockSize, routeList, taintedRoutes, usedRoutes, listener);
                if (fallback == Outcome.COMPLETED) {
                    channel.force(true);
                }
                return fallback;
            }

            Throwable err = fatalError.get();
            if (err != null) {
                channel.force(true);
                saveStateAtomic(state, tag, canonicalUrl, expectedSize, expectedDigest, blockSize, completedShared);
                if (err instanceof IOException) throw (IOException) err;
                throw new IOException("Download failed", err);
            }

            if (remaining.get() != 0) {
                channel.force(true);
                saveStateAtomic(state, tag, canonicalUrl, expectedSize, expectedDigest, blockSize, completedShared);
                throw new IOException("Incomplete download");
            }

            channel.force(true);
            return Outcome.COMPLETED;
        }
    }

    private Outcome downloadFullStream200(FileChannel channel, File state, String tag, String canonicalUrl,
                                          long expectedSize, String expectedDigest, int blockSize,
                                          List<String> routeList, Set<String> taintedRoutes,
                                          Set<String> usedRoutes, ProgressListener listener) throws IOException {
        byte[] buffer = new byte[64 * 1024];
        IOException lastError = null;
        for (String route : routeList) {
            if (taintedRoutes.contains(route)) continue;
            if (cancelRequested.get()) return Outcome.CANCELLED;
            if (pauseRequested.get()) return Outcome.PAUSED;

            int routeKind = isDirectRoute(route, canonicalUrl) ? ROUTE_DIRECT : ROUTE_MIRROR;
            lastRouteKind = routeKind;
            usedRoutes.add(route);

            HttpURLConnection conn = null;
            try {
                conn = openConnection(route, -1, -1);
                int status = conn.getResponseCode();
                if (UpdateRelease.isHtmlContentType(conn.getContentType())) {
                    taintedRoutes.add(route);
                    continue;
                }
                if (status != 200) {
                    continue;
                }
                long contentLen = conn.getContentLengthLong();
                if (contentLen > 0 && contentLen != expectedSize) {
                    taintedRoutes.add(route);
                    continue;
                }

                long written = 0;
                AtomicLong windowBytes = new AtomicLong(0);
                AtomicLong windowStartNs = new AtomicLong(System.nanoTime());
                AtomicLong lastEmitMs = new AtomicLong(0);
                channel.truncate(0);

                try (InputStream in = conn.getInputStream()) {
                    while (!pauseRequested.get() && !cancelRequested.get()) {
                        int read = in.read(buffer);
                        if (read == -1) break;
                        if (read == 0) continue;
                        if (written == 0 && expectedSize >= 4) {
                            if (read < 4) {
                                int filled = read;
                                while (filled < 4) {
                                    int more = in.read(buffer, filled, 4 - filled);
                                    if (more == -1) break;
                                    filled += more;
                                }
                                read = filled;
                            }
                            if (!UpdateRelease.hasZipMagic(buffer, read)) {
                                taintedRoutes.add(route);
                                throw new IOException("Invalid APK magic header");
                            }
                        }
                        if (written + read > expectedSize) {
                            taintedRoutes.add(route);
                            throw new IOException("Wrong APK size");
                        }
                        ByteBuffer bb = ByteBuffer.wrap(buffer, 0, read);
                        long pos = written;
                        while (bb.hasRemaining()) {
                            pos += channel.write(bb, pos);
                        }
                        written += read;
                        windowBytes.addAndGet(read);
                        lastDownloadedBytes = written;
                        emitProgress(written, expectedSize, windowBytes, windowStartNs, lastEmitMs,
                            routeKind, listener, false);
                    }
                }
                if (cancelRequested.get()) return Outcome.CANCELLED;
                if (pauseRequested.get()) {
                    // Full 200 stream cannot resume mid-file reliably; mark 0 completed blocks.
                    int totalBlocks = (int) ((expectedSize + blockSize - 1L) / blockSize);
                    saveStateAtomic(state, tag, canonicalUrl, expectedSize, expectedDigest, blockSize, new boolean[totalBlocks]);
                    lastDownloadedBytes = 0;
                    return Outcome.PAUSED;
                }
                if (written == expectedSize) {
                    emitProgress(written, expectedSize, windowBytes, windowStartNs, lastEmitMs,
                        routeKind, listener, true);
                    return Outcome.COMPLETED;
                }
                lastError = new IOException("Truncated 200 stream: " + written + " of " + expectedSize);
            } catch (IOException e) {
                lastError = e;
            } finally {
                disconnectQuietly(conn);
            }
        }
        throw lastError != null ? lastError : new IOException("All fallback routes failed");
    }

    private HttpURLConnection openConnection(String address, long rangeStart, long rangeEnd) throws IOException {
        String current = address;
        for (int redirects = 0; redirects <= MAX_REDIRECTS; redirects++) {
            if (!UpdateRelease.trustedTransportUrl(current, config.allowLoopback)) {
                throw new IOException("Untrusted transport URL");
            }
            URL url = new URL(current);
            HttpURLConnection conn = (HttpURLConnection) url.openConnection();
            activeConnections.add(conn);
            try {
                conn.setConnectTimeout(config.connectTimeoutMs);
                conn.setReadTimeout(config.readTimeoutMs);
                conn.setInstanceFollowRedirects(false);
                conn.setRequestProperty("User-Agent", config.userAgent);
                conn.setRequestProperty("Accept", "*/*");
                conn.setRequestProperty("Accept-Encoding", "identity");
                if (rangeStart >= 0) {
                    String range = rangeEnd >= rangeStart
                        ? "bytes=" + rangeStart + "-" + rangeEnd
                        : "bytes=" + rangeStart + "-";
                    conn.setRequestProperty("Range", range);
                }
                int status = conn.getResponseCode();
                if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                    String location = conn.getHeaderField("Location");
                    disconnectQuietly(conn);
                    if (location == null || location.isEmpty()) {
                        throw new IOException("Redirect missing Location");
                    }
                    current = new URL(url, location).toExternalForm();
                    continue;
                }
                return conn;
            } catch (IOException e) {
                disconnectQuietly(conn);
                throw e;
            }
        }
        throw new IOException("Too many redirects");
    }

    private void disconnectQuietly(HttpURLConnection conn) {
        if (conn == null) return;
        activeConnections.remove(conn);
        try {
            conn.disconnect();
        } catch (RuntimeException ignored) {
        }
    }

    private void emitProgress(long done, long total, AtomicLong windowBytes, AtomicLong windowStartNs,
                              AtomicLong lastEmitMs, int routeKind, ProgressListener listener, boolean force) {
        long nowMs = System.nanoTime() / 1_000_000L;
        long prevMs = lastEmitMs.get();
        if (!force && nowMs - prevMs < 80L) {
            return;
        }
        if (!force && !lastEmitMs.compareAndSet(prevMs, nowMs)) {
            return;
        }
        if (force) {
            lastEmitMs.set(nowMs);
        }
        long nowNs = System.nanoTime();
        long startNs = windowStartNs.get();
        long elapsedNs = nowNs - startNs;
        long speed = lastSpeedBytesPerSec;
        if (elapsedNs >= 300_000_000L) {
            long bytes = windowBytes.getAndSet(0);
            windowStartNs.set(nowNs);
            speed = (long) (bytes * 1_000_000_000.0 / Math.max(elapsedNs, 1L));
            lastSpeedBytesPerSec = speed;
        }
        if (listener != null) {
            listener.onProgress(done, total, speed, routeKind);
        }
    }

    private static boolean isDirectRoute(String route, String canonicalUrl) {
        if (route == null || canonicalUrl == null) return false;
        if (route.equals(canonicalUrl)) return true;
        return UpdateRelease.isDirectGitHubUrl(route);
    }

    private static int blockLength(int blockIndex, int blockSize, long totalSize) {
        long start = (long) blockIndex * blockSize;
        long remaining = totalSize - start;
        return (int) Math.min(blockSize, remaining);
    }

    private static void saveStateAtomic(File stateFile, String tag, String url, long size, String digest,
                                        int blockSize, boolean[] completed) throws IOException {
        Properties props = new Properties();
        props.setProperty("tag", tag);
        props.setProperty("url", url);
        props.setProperty("size", String.valueOf(size));
        props.setProperty("digest", digest.toLowerCase(Locale.ROOT));
        props.setProperty("blockSize", String.valueOf(blockSize));
        props.setProperty("totalBlocks", String.valueOf(completed.length));
        props.setProperty("completedBits", encodeBitmap(completed));

        File tmp = new File(stateFile.getParentFile(), stateFile.getName() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            props.store(out, "fallout2-handheld ota resume state");
            out.getFD().sync();
        }
        if (stateFile.exists() && !stateFile.delete()) {
            // On some filesystems renameTo overwrites; continue trying.
        }
        if (!tmp.renameTo(stateFile)) {
            // Retry via direct write on Windows if rename collides transiently.
            try (FileOutputStream out = new FileOutputStream(stateFile)) {
                props.store(out, "fallout2-handheld ota resume state");
                out.getFD().sync();
            }
            safeDelete(tmp);
        }
    }

    private static Properties loadState(File stateFile) {
        try (FileInputStream in = new FileInputStream(stateFile)) {
            Properties props = new Properties();
            props.load(in);
            return props;
        } catch (IOException e) {
            return null;
        }
    }

    static String encodeBitmap(boolean[] bits) {
        int bytesLen = (bits.length + 7) / 8;
        byte[] bytes = new byte[bytesLen];
        for (int i = 0; i < bits.length; i++) {
            if (bits[i]) {
                bytes[i / 8] |= (byte) (1 << (i % 8));
            }
        }
        char[] hex = new char[bytes.length * 2];
        final char[] digits = "0123456789abcdef".toCharArray();
        for (int i = 0; i < bytes.length; i++) {
            int v = bytes[i] & 0xFF;
            hex[i * 2] = digits[v >>> 4];
            hex[i * 2 + 1] = digits[v & 0x0F];
        }
        return new String(hex);
    }

    static boolean[] decodeBitmap(String hex, int totalBlocks) {
        if (hex == null || totalBlocks <= 0) return null;
        int expectedBytes = (totalBlocks + 7) / 8;
        if (hex.length() != expectedBytes * 2) return null;
        byte[] bytes = new byte[expectedBytes];
        for (int i = 0; i < expectedBytes; i++) {
            int hi = Character.digit(hex.charAt(i * 2), 16);
            int lo = Character.digit(hex.charAt(i * 2 + 1), 16);
            if (hi < 0 || lo < 0) return null;
            bytes[i] = (byte) ((hi << 4) | lo);
        }
        boolean[] bits = new boolean[totalBlocks];
        for (int i = 0; i < totalBlocks; i++) {
            bits[i] = (bytes[i / 8] & (1 << (i % 8))) != 0;
        }
        return bits;
    }

    static String readSmallText(InputStream in, int maxBytes) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int read;
        while ((read = in.read(buf)) != -1) {
            if (out.size() + read > maxBytes) {
                throw new IOException("Response too large");
            }
            out.write(buf, 0, read);
        }
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }
}
