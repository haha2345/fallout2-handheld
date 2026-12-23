package com.alexbatalov.fallout2ce;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Random;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

public class UpdateDownloaderTest {
    private static final int BLOCK_SIZE = 16 * 1024;
    private static final int PAYLOAD_SIZE = BLOCK_SIZE * 6 + 1234; // 7 blocks (last partial)
    private static final String TAG = "v1.4.0";

    private interface Handler {
        void handle(Map<String, String> headers, OutputStream out) throws IOException;
    }

    @Rule
    public TemporaryFolder temp = new TemporaryFolder();

    private byte[] payload;
    private String digest;
    private File dir;
    private ServerSocket server;
    private ExecutorService executor;
    private final Map<String, Handler> routes = new ConcurrentHashMap<String, Handler>();
    private int port;
    private volatile boolean running;

    @Before
    public void setUp() throws Exception {
        payload = new byte[PAYLOAD_SIZE];
        new Random(42L).nextBytes(payload);
        // Valid ZIP/APK local file header magic PK\x03\x04
        payload[0] = 0x50;
        payload[1] = 0x4B;
        payload[2] = 0x03;
        payload[3] = 0x04;
        digest = "sha256:" + UpdateRelease.sha256Hex(payload);
        dir = temp.newFolder("ota");

        server = new ServerSocket(0, 32, InetAddress.getByName("127.0.0.1"));
        port = server.getLocalPort();
        executor = Executors.newCachedThreadPool();
        running = true;
        executor.execute(new Runnable() {
            @Override
            public void run() {
                while (running) {
                    try {
                        final Socket socket = server.accept();
                        executor.execute(new Runnable() {
                            @Override
                            public void run() {
                                serveSocket(socket);
                            }
                        });
                    } catch (IOException e) {
                        if (!running) break;
                    }
                }
            }
        });
    }

    @After
    public void tearDown() {
        running = false;
        if (server != null) {
            try { server.close(); } catch (IOException ignored) { }
        }
        if (executor != null) {
            executor.shutdownNow();
        }
    }

    private void serveSocket(Socket socket) {
        try (Socket s = socket;
             BufferedReader reader = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.US_ASCII));
             OutputStream out = s.getOutputStream()) {
            String requestLine = reader.readLine();
            if (requestLine == null || requestLine.isEmpty()) return;
            String[] parts = requestLine.split(" ");
            String path = parts.length >= 2 ? parts[1] : "/";
            Map<String, String> headers = new HashMap<String, String>();
            String line;
            while ((line = reader.readLine()) != null && !line.isEmpty()) {
                int colon = line.indexOf(':');
                if (colon > 0) {
                    headers.put(line.substring(0, colon).trim().toLowerCase(Locale.ROOT),
                        line.substring(colon + 1).trim());
                }
            }
            Handler handler = routes.get(path);
            if (handler == null) {
                sendEmpty(out, 404, "Not Found");
            } else {
                handler.handle(headers, out);
            }
            out.flush();
        } catch (IOException ignored) {
        }
    }

    private static void sendEmpty(OutputStream out, int status, String reason) throws IOException {
        String resp = "HTTP/1.1 " + status + " " + reason + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        out.write(resp.getBytes(StandardCharsets.US_ASCII));
    }

    private static void sendResponse(OutputStream out, int status, String reason, String contentType,
                                     String contentRange, byte[] data, int offset, int len, int delayMs) throws IOException {
        StringBuilder sb = new StringBuilder();
        sb.append("HTTP/1.1 ").append(status).append(' ').append(reason).append("\r\n");
        if (contentType != null) sb.append("Content-Type: ").append(contentType).append("\r\n");
        if (contentRange != null) sb.append("Content-Range: ").append(contentRange).append("\r\n");
        sb.append("Content-Length: ").append(len).append("\r\n");
        sb.append("Connection: close\r\n\r\n");
        out.write(sb.toString().getBytes(StandardCharsets.US_ASCII));
        int pos = offset;
        int end = offset + len;
        while (pos < end) {
            int chunk = Math.min(4096, end - pos);
            out.write(data, pos, chunk);
            out.flush();
            pos += chunk;
            if (delayMs > 0) {
                try {
                    Thread.sleep(delayMs);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    break;
                }
            }
        }
    }

    private String url(String path) {
        return "http://127.0.0.1:" + port + path;
    }

    private UpdateDownloader newDownloader(int maxThreads) {
        return new UpdateDownloader(new UpdateDownloader.Config(
            BLOCK_SIZE, maxThreads, 2000, 3000, 0, 5000, true, "test-agent/1.0", null));
    }

    private void serveRange(String path, final byte[] data, final int failBlockIndex,
                            final AtomicInteger hits, final int delayMs) {
        routes.put(path, new Handler() {
            @Override
            public void handle(Map<String, String> headers, OutputStream out) throws IOException {
                if (hits != null) hits.incrementAndGet();
                String range = headers.get("range");
                if (range == null || !range.startsWith("bytes=")) {
                    sendResponse(out, 200, "OK", "application/vnd.android.package-archive",
                        null, data, 0, data.length, delayMs);
                    return;
                }
                String spec = range.substring(6);
                String[] parts = spec.split("-", -1);
                int start = Integer.parseInt(parts[0]);
                int end = parts[1].isEmpty() ? data.length - 1 : Math.min(Integer.parseInt(parts[1]), data.length - 1);
                if (start < 0 || start >= data.length || end < start) {
                    sendEmpty(out, 416, "Range Not Satisfiable");
                    return;
                }
                int blockIdx = start / BLOCK_SIZE;
                if (failBlockIndex >= 0 && blockIdx == failBlockIndex) {
                    sendEmpty(out, 502, "Bad Gateway");
                    return;
                }
                int len = end - start + 1;
                sendResponse(out, 206, "Partial Content", "application/vnd.android.package-archive",
                    "bytes " + start + "-" + end + "/" + data.length, data, start, len, delayMs);
            }
        });
    }

    @Test
    public void deadAndHtmlHijackedMirrorsFailoverCleanlyToHealthyMirror() throws Exception {
        routes.put("/dead", new Handler() {
            @Override
            public void handle(Map<String, String> headers, OutputStream out) throws IOException {
                sendEmpty(out, 502, "Bad Gateway");
            }
        });
        routes.put("/html", new Handler() {
            @Override
            public void handle(Map<String, String> headers, OutputStream out) throws IOException {
                byte[] html = "<!DOCTYPE html><html>blocked</html>".getBytes(StandardCharsets.UTF_8);
                sendResponse(out, 200, "OK", "text/html; charset=utf-8", null, html, 0, html.length, 0);
            }
        });
        AtomicInteger goodHits = new AtomicInteger();
        serveRange("/good", payload, -1, goodHits, 0);

        List<String> candidates = Arrays.asList(url("/dead"), url("/html"), url("/good"));
        UpdateDownloader dl = newDownloader(3);
        UpdateDownloader.Outcome outcome = dl.download(dir, TAG, url("/good"), PAYLOAD_SIZE, digest, candidates, null);

        assertEquals(UpdateDownloader.Outcome.COMPLETED, outcome);
        assertTrue(goodHits.get() >= 7);
        File part = UpdateDownloader.partFile(dir, TAG);
        assertArrayEquals(payload, Files.readAllBytes(part.toPath()));
        assertFalse(UpdateDownloader.stateFile(dir, TAG).exists());
    }

    @Test
    public void midStreamPartialFailureSwitchesRouteViaRangeWithoutLosingBytes() throws Exception {
        AtomicInteger hitsA = new AtomicInteger();
        AtomicInteger hitsB = new AtomicInteger();
        serveRange("/mirrorA", payload, 3, hitsA, 0);
        serveRange("/mirrorB", payload, -1, hitsB, 0);

        UpdateDownloader dl = newDownloader(2);
        UpdateDownloader.Outcome outcome = dl.download(
            dir, TAG, url("/mirrorB"), PAYLOAD_SIZE, digest,
            Arrays.asList(url("/mirrorA"), url("/mirrorB")), null);

        assertEquals(UpdateDownloader.Outcome.COMPLETED, outcome);
        assertTrue(hitsA.get() > 0);
        assertTrue(hitsB.get() > 0);
        assertArrayEquals(payload, Files.readAllBytes(UpdateDownloader.partFile(dir, TAG).toPath()));
    }

    @Test
    public void pausePreservesStateAndFreshInstanceResumesOnlyRemainingBlocks() throws Exception {
        AtomicInteger firstHits = new AtomicInteger();
        serveRange("/slow", payload, -1, firstHits, 25);

        final UpdateDownloader dl1 = newDownloader(1);
        UpdateDownloader.Outcome out1 = dl1.download(
            dir, TAG, url("/slow"), PAYLOAD_SIZE, digest,
            Collections.singletonList(url("/slow")),
            (done, total, speed, route) -> {
                if (done >= BLOCK_SIZE * 2L) {
                    dl1.requestPause();
                }
            });

        assertEquals(UpdateDownloader.Outcome.PAUSED, out1);
        UpdateDownloader.ResumeInfo info = UpdateDownloader.inspectExisting(
            dir, TAG, url("/slow"), PAYLOAD_SIZE, digest, BLOCK_SIZE);
        assertNotNull("Paused download must keep resumable state", info);
        assertTrue("Must have persisted at least 2 blocks", info.completedBlocks >= 2);
        assertTrue("Must not be finished yet", info.completedBlocks < info.totalBlocks);

        int remainingBlocks = info.totalBlocks - info.completedBlocks;
        AtomicInteger resumeHits = new AtomicInteger();
        serveRange("/fast", payload, -1, resumeHits, 0);

        UpdateDownloader dl2 = newDownloader(2);
        UpdateDownloader.Outcome out2 = dl2.download(
            dir, TAG, url("/slow"), PAYLOAD_SIZE, digest,
            Collections.singletonList(url("/fast")), null);

        assertEquals(UpdateDownloader.Outcome.COMPLETED, out2);
        assertEquals("Resume must only fetch remaining blocks", remainingBlocks, resumeHits.get());
        assertArrayEquals(payload, Files.readAllBytes(UpdateDownloader.partFile(dir, TAG).toPath()));
        assertNull(UpdateDownloader.inspectExisting(dir, TAG, url("/slow"), PAYLOAD_SIZE, digest, BLOCK_SIZE));
    }

    @Test
    public void nonRange200ServerFallsBackCleanlyWithoutCorruption() throws Exception {
        routes.put("/norange", new Handler() {
            @Override
            public void handle(Map<String, String> headers, OutputStream out) throws IOException {
                sendResponse(out, 200, "OK", "application/vnd.android.package-archive",
                    null, payload, 0, payload.length, 0);
            }
        });

        UpdateDownloader dl = newDownloader(2);
        UpdateDownloader.Outcome outcome = dl.download(
            dir, TAG, url("/norange"), PAYLOAD_SIZE, digest,
            Collections.singletonList(url("/norange")), null);

        assertEquals(UpdateDownloader.Outcome.COMPLETED, outcome);
        assertArrayEquals(payload, Files.readAllBytes(UpdateDownloader.partFile(dir, TAG).toPath()));
    }

    @Test
    public void http416OnBadMirrorFailsOverToHealthyMirror() throws Exception {
        routes.put("/r416", new Handler() {
            @Override
            public void handle(Map<String, String> headers, OutputStream out) throws IOException {
                sendEmpty(out, 416, "Range Not Satisfiable");
            }
        });
        serveRange("/ok", payload, -1, null, 0);

        UpdateDownloader dl = newDownloader(2);
        UpdateDownloader.Outcome outcome = dl.download(
            dir, TAG, url("/ok"), PAYLOAD_SIZE, digest,
            Arrays.asList(url("/r416"), url("/ok")), null);

        assertEquals(UpdateDownloader.Outcome.COMPLETED, outcome);
        assertArrayEquals(payload, Files.readAllBytes(UpdateDownloader.partFile(dir, TAG).toPath()));
    }

    @Test
    public void tamperedMirrorIsTaintedAndRetriedFromCleanDirectRoute() throws Exception {
        byte[] corrupted = payload.clone();
        corrupted[BLOCK_SIZE * 2 + 17] ^= (byte) 0xFF;

        AtomicInteger badHits = new AtomicInteger();
        AtomicInteger goodHits = new AtomicInteger();
        serveRange("/tampered", corrupted, -1, badHits, 0);
        serveRange("/direct", payload, -1, goodHits, 0);

        UpdateDownloader dl = newDownloader(1);
        UpdateDownloader.Outcome outcome = dl.download(
            dir, TAG, url("/direct"), PAYLOAD_SIZE, digest,
            Arrays.asList(url("/tampered"), url("/direct")), null);

        assertEquals(UpdateDownloader.Outcome.COMPLETED, outcome);
        assertTrue(badHits.get() > 0);
        assertTrue(goodHits.get() >= 7);
        assertArrayEquals(payload, Files.readAllBytes(UpdateDownloader.partFile(dir, TAG).toPath()));
    }

    @Test
    public void allMirrorsTamperedDeletesPartAndThrowsInvalidDigest() throws Exception {
        byte[] corrupted = payload.clone();
        corrupted[100] ^= (byte) 0x55;
        serveRange("/evil", corrupted, -1, null, 0);

        UpdateDownloader dl = newDownloader(2);
        try {
            dl.download(dir, TAG, url("/evil-canonical"), PAYLOAD_SIZE, digest,
                Collections.singletonList(url("/evil")), null);
            fail("Expected InvalidApkDigestException");
        } catch (UpdateDownloader.InvalidApkDigestException expected) {
            assertFalse("Corrupted .part must be removed", UpdateDownloader.partFile(dir, TAG).exists());
            assertFalse("Corrupted .state must be removed", UpdateDownloader.stateFile(dir, TAG).exists());
        }
    }

    @Test
    public void cancelRemovesPartialFilesAndState() throws Exception {
        serveRange("/slowcancel", payload, -1, null, 25);
        final UpdateDownloader dl = newDownloader(1);
        UpdateDownloader.Outcome outcome = dl.download(
            dir, TAG, url("/slowcancel"), PAYLOAD_SIZE, digest,
            Collections.singletonList(url("/slowcancel")),
            (done, total, speed, route) -> {
                if (done >= BLOCK_SIZE) {
                    dl.requestCancel();
                }
            });

        assertEquals(UpdateDownloader.Outcome.CANCELLED, outcome);
        assertFalse(UpdateDownloader.partFile(dir, TAG).exists());
        assertFalse(UpdateDownloader.stateFile(dir, TAG).exists());
    }
}
