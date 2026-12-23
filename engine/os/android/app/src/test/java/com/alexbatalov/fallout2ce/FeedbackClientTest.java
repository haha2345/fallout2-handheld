package com.alexbatalov.fallout2ce;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.atomic.AtomicInteger;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

public class FeedbackClientTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private static final class LoopbackFeedbackServer implements AutoCloseable {
        final ServerSocket socket;
        final Thread thread;
        final List<String> receivedBodies = new CopyOnWriteArrayList<>();
        final List<String> receivedHeaders = new CopyOnWriteArrayList<>();
        final AtomicInteger statusCode = new AtomicInteger(200);
        final AtomicInteger hitCount = new AtomicInteger(0);
        volatile String responseJson = "{\"ok\":true,\"ticket\":\"F2-261222-TEST01\"}";
        volatile boolean running = true;

        LoopbackFeedbackServer() throws IOException {
            socket = new ServerSocket(0, 16, InetAddress.getByName("127.0.0.1"));
            thread = new Thread(this::acceptLoop, "feedback-test-http");
            thread.setDaemon(true);
            thread.start();
        }

        String url() {
            return "http://127.0.0.1:" + socket.getLocalPort() + "/v1/feedback";
        }

        private void acceptLoop() {
            while (running) {
                try (Socket client = socket.accept()) {
                    handleClient(client);
                } catch (IOException ignored) {
                    if (!running) {
                        return;
                    }
                }
            }
        }

        private void handleClient(Socket client) throws IOException {
            client.setSoTimeout(3000);
            InputStream in = client.getInputStream();
            ByteArrayOutputStream headerBuf = new ByteArrayOutputStream();
            int state = 0;
            int b;
            while ((b = in.read()) != -1) {
                headerBuf.write(b);
                if (state == 0 && b == '\r') state = 1;
                else if (state == 1 && b == '\n') state = 2;
                else if (state == 2 && b == '\r') state = 3;
                else if (state == 3 && b == '\n') break;
                else state = (b == '\r') ? 1 : 0;
            }
            String headers = new String(headerBuf.toByteArray(), StandardCharsets.ISO_8859_1);
            receivedHeaders.add(headers);
            int contentLength = 0;
            boolean isGzip = false;
            for (String line : headers.split("\r\n")) {
                String lower = line.toLowerCase(Locale.US);
                if (lower.startsWith("content-length:")) {
                    contentLength = Integer.parseInt(line.substring(15).trim());
                } else if (lower.startsWith("content-encoding:") && lower.contains("gzip")) {
                    isGzip = true;
                }
            }
            byte[] body = new byte[contentLength];
            int total = 0;
            while (total < contentLength) {
                int r = in.read(body, total, contentLength - total);
                if (r < 0) break;
                total += r;
            }
            String decoded = isGzip
                    ? FeedbackClient.gunzipToString(body, 512 * 1024)
                    : new String(body, 0, total, StandardCharsets.UTF_8);
            receivedBodies.add(decoded);
            hitCount.incrementAndGet();

            byte[] respBytes = responseJson.getBytes(StandardCharsets.UTF_8);
            int code = statusCode.get();
            String respHeaders = "HTTP/1.1 " + code + " Test\r\n"
                    + "Content-Type: application/json\r\n"
                    + "Content-Length: " + respBytes.length + "\r\n"
                    + "Connection: close\r\n\r\n";
            OutputStream out = client.getOutputStream();
            out.write(respHeaders.getBytes(StandardCharsets.ISO_8859_1));
            out.write(respBytes);
            out.flush();
        }

        @Override
        public void close() throws IOException {
            running = false;
            socket.close();
        }
    }

    @Test
    public void payloadOmitsRecipientAndPreservesHexOpcodeAndCjk() {
        String json = FeedbackClient.buildPayloadJson(
                "script_mod",
                "脚本报错测试",
                "点击对话闪退",
                "v1.3.2 android",
                "Code: manual",
                "gl_k_goris_derobing.int: Undefined opcode 0x8202",
                1766400000L);
        assertTrue(json.contains("0x8202"));
        assertTrue(json.contains("脚本报错测试"));
        assertTrue(json.contains("点击对话闪退"));
        assertFalse(json.contains("\"to\""));
        assertFalse(json.contains("\"recipient\""));
        assertEquals("woden3702@gmail.com", FeedbackClient.CONTACT_EMAIL);
    }

    @Test
    public void payloadTrimsOldestHeadWhenExceedingLimit() {
        StringBuilder huge = new StringBuilder();
        for (int i = 0; i < 6000; i++) {
            huge.append("OLD_LINE_").append(i).append("_0123456789abcdefghijklmnopqrstuvwxyz\n");
        }
        huge.append("FINAL_CRASH_SENTINEL_0xdeadbeef\n");
        String json = FeedbackClient.buildPayloadJson("crash", "oom", "", "b", "r", huge.toString(), 1L);
        assertTrue(json.getBytes(StandardCharsets.UTF_8).length <= FeedbackClient.MAX_JSON_BYTES);
        assertTrue(json.contains("FINAL_CRASH_SENTINEL_0xdeadbeef"));
        assertTrue(json.contains("earlier log lines trimmed"));
    }

    @Test
    public void ssrfEndpointValidation() {
        assertTrue(FeedbackClient.isAllowedEndpointUrl("https://relay.example.com/v1/feedback", false));
        assertFalse(FeedbackClient.isAllowedEndpointUrl("http://relay.example.com/v1/feedback", false));
        assertFalse(FeedbackClient.isAllowedEndpointUrl("https://192.168.1.10/v1/feedback", false));
        assertFalse(FeedbackClient.isAllowedEndpointUrl("https://10.0.0.1/v1/feedback", false));
        assertFalse(FeedbackClient.isAllowedEndpointUrl("http://127.0.0.1:8080/v1/feedback", false));
        assertTrue(FeedbackClient.isAllowedEndpointUrl("http://127.0.0.1:8080/v1/feedback", true));
    }

    @Test
    public void manifestParserFiltersInvalidUrls() {
        String manifest = "{\"version\":1,\"endpoints\":["
                + "\"http://insecure.example.com/v1/feedback\","
                + "\"https://good1.workers.dev/v1/feedback\","
                + "\"https://127.0.0.1/v1/feedback\","
                + "\"https://good1.workers.dev/v1/feedback\","
                + "\"https://good2.workers.dev/v1/feedback\"]}";
        List<String> parsed = FeedbackClient.parseEndpointsManifestJson(manifest, false);
        assertEquals(Arrays.asList(
                "https://good1.workers.dev/v1/feedback",
                "https://good2.workers.dev/v1/feedback"), parsed);
    }

    @Test
    public void submitGzipPostsHeaderAndFailsOverFrom502() throws Exception {
        try (LoopbackFeedbackServer bad = new LoopbackFeedbackServer();
             LoopbackFeedbackServer good = new LoopbackFeedbackServer()) {
            bad.statusCode.set(502);
            bad.responseJson = "{\"ok\":false,\"error\":\"upstream_down\"}";
            good.responseJson = "{\"ok\":true,\"ticket\":\"F2-261222-AABBCC\"}";

            String json = FeedbackClient.buildPayloadJson(
                    "crash", "闪退测试", "备注", "build", "summary", "Undefined opcode 0x8202", 42L);
            byte[] gz = FeedbackClient.gzipBytes(json.getBytes(StandardCharsets.UTF_8));

            FeedbackClient.SubmitResult res = FeedbackClient.submitWithFailover(
                    Arrays.asList(bad.url(), good.url()), gz, true);
            assertTrue(res.ok);
            assertEquals("F2-261222-AABBCC", res.ticket);
            assertEquals(1, bad.hitCount.get());
            assertEquals(1, good.hitCount.get());
            assertTrue(good.receivedHeaders.get(0).toLowerCase(Locale.US).contains("x-f2-app: fallout2-handheld"));
            assertTrue(good.receivedHeaders.get(0).toLowerCase(Locale.US).contains("content-encoding: gzip"));
            assertTrue(good.receivedBodies.get(0).contains("0x8202"));
            assertTrue(good.receivedBodies.get(0).contains("闪退测试"));
        }
    }

    @Test
    public void outboxPrunesToMaxAndFlushesAndDropsPoisonPill() throws Exception {
        File outbox = tmp.newFolder("outbox");
        byte[] sample = FeedbackClient.gzipBytes("{\"category\":\"mod\",\"fullLog\":\"0x8202\"}".getBytes(StandardCharsets.UTF_8));
        for (int i = 0; i < 7; i++) {
            assertNotNull(FeedbackClient.enqueueOutbox(outbox, sample, 1000L + i));
        }
        assertEquals(FeedbackClient.MAX_OUTBOX_FILES, FeedbackClient.countOutboxFiles(outbox));

        try (LoopbackFeedbackServer server = new LoopbackFeedbackServer()) {
            server.statusCode.set(200);
            server.responseJson = "{\"ok\":true,\"ticket\":\"F2-FLUSH-1\"}";
            FeedbackClient.OutboxFlushResult flushed = FeedbackClient.flushOutbox(
                    outbox, Collections.singletonList(server.url()), true);
            assertEquals(5, flushed.sent);
            assertEquals(0, flushed.remaining);
            assertEquals(0, FeedbackClient.countOutboxFiles(outbox));

            // Permanent rejection (400) should drop poison pill instead of looping forever.
            FeedbackClient.enqueueOutbox(outbox, sample, 2000L);
            server.statusCode.set(400);
            server.responseJson = "{\"ok\":false,\"error\":\"invalid_json\"}";
            FeedbackClient.OutboxFlushResult dropped = FeedbackClient.flushOutbox(
                    outbox, Collections.singletonList(server.url()), true);
            assertEquals(0, dropped.sent);
            assertEquals(1, dropped.dropped);
            assertEquals(0, dropped.remaining);
        }
    }
}
