package com.alexbatalov.fallout2ce;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.URI;
import java.net.URISyntaxException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.zip.GZIPInputStream;
import java.util.zip.GZIPOutputStream;

// Pure JDK 8 client for one-click feedback submission, endpoint manifest parsing,
// and atomic offline outbox persistence. Zero android.* or org.json.* imports so
// it runs identically in Android, Gradle JVM tests, and standalone javac CI checks.
final class FeedbackClient {
    static final String CONTACT_EMAIL = "woden3702@gmail.com";
    static final String APP_HEADER_NAME = "X-F2-App";
    static final String APP_HEADER_VALUE = "fallout2-handheld";
    static final int MAX_JSON_BYTES = 240 * 1024;
    static final int MAX_OUTBOX_FILES = 5;
    static final int CONNECT_TIMEOUT_MS = 5000;
    static final int READ_TIMEOUT_MS = 10000;
    static final int MAX_RESPONSE_BYTES = 16 * 1024;
    private static final int MAX_MANIFEST_BYTES = 32 * 1024;
    private static final String OUTBOX_PREFIX = "fb_";
    private static final String OUTBOX_SUFFIX = ".json.gz";
    private static final AtomicInteger OUTBOX_SEQ = new AtomicInteger(0);

    static final String[] DEFAULT_FEEDBACK_ENDPOINTS = {
        "https://fallout2-handheld-feedback.pages.dev/v1/feedback",
        "https://fallout2-handheld-feedback.bracelet-atelier.workers.dev/v1/feedback",
    };

    static final String[] JSDELIVR_ENDPOINT_MANIFEST_URLS = {
        "https://cdn.jsdelivr.net/gh/haha2345/fallout2-handheld@main/releases/feedback_endpoints.json",
        "https://testingcf.jsdelivr.net/gh/haha2345/fallout2-handheld@main/releases/feedback_endpoints.json",
        "https://fastly.jsdelivr.net/gh/haha2345/fallout2-handheld@main/releases/feedback_endpoints.json",
        "https://gcore.jsdelivr.net/gh/haha2345/fallout2-handheld@main/releases/feedback_endpoints.json",
    };

    static final class SubmitResult {
        final boolean ok;
        final int httpCode;
        final String ticket;
        final String error;
        final boolean permanentRejection;

        SubmitResult(boolean ok, int httpCode, String ticket, String error, boolean permanentRejection) {
            this.ok = ok;
            this.httpCode = httpCode;
            this.ticket = ticket != null ? ticket : "";
            this.error = error != null ? error : "";
            this.permanentRejection = permanentRejection;
        }
    }

    static final class OutboxFlushResult {
        final int sent;
        final int dropped;
        final int remaining;
        final String lastTicket;

        OutboxFlushResult(int sent, int dropped, int remaining, String lastTicket) {
            this.sent = sent;
            this.dropped = dropped;
            this.remaining = remaining;
            this.lastTicket = lastTicket != null ? lastTicket : "";
        }
    }

    private FeedbackClient() {
    }

    // Builds UTF-8 JSON payload strictly without any recipient field (recipient
    // woden3702@gmail.com is hard-pinned server-side). If total bytes exceed
    // MAX_JSON_BYTES, trims fullDiagnosticLog from its oldest head so the newest
    // errors/events and crash tail are always preserved.
    static String buildPayloadJson(
            String category,
            String summary,
            String userNote,
            String buildLine,
            String summaryReport,
            String fullDiagnosticLog,
            long clientEpochSec) {
        String safeCategory = truncateUtf8(cleanText(category, "general"), 32);
        String safeSummary = truncateUtf8(cleanText(summary, "Handheld feedback"), 160);
        String safeNote = truncateUtf8(cleanText(userNote, ""), 1000);
        String safeBuild = truncateUtf8(cleanText(buildLine, ""), 512);
        String safeReport = truncateUtf8(cleanText(summaryReport, ""), 16 * 1024);
        String safeFull = cleanText(fullDiagnosticLog, "");

        String json = composeJson(safeCategory, safeSummary, safeNote, safeBuild, safeReport, safeFull, clientEpochSec);
        byte[] encoded = json.getBytes(StandardCharsets.UTF_8);
        if (encoded.length <= MAX_JSON_BYTES) {
            return json;
        }

        // Keep newest tail of fullDiagnosticLog within remaining byte budget.
        String marker = "... [earlier log lines trimmed] ...\n";
        int overhead = composeJson(safeCategory, safeSummary, safeNote, safeBuild, safeReport, marker, clientEpochSec)
                .getBytes(StandardCharsets.UTF_8).length;
        int budget = Math.max(0, MAX_JSON_BYTES - overhead);
        if (budget <= 0) {
            return composeJson(safeCategory, safeSummary, safeNote, safeBuild, truncateUtf8(safeReport, 8 * 1024), "", clientEpochSec);
        }

        // Iteratively shrink tail until JSON-escaped UTF-8 fits strictly inside MAX_JSON_BYTES.
        int keepChars = Math.min(safeFull.length(), budget);
        while (keepChars > 0) {
            int start = safeFull.length() - keepChars;
            if (start > 0 && Character.isLowSurrogate(safeFull.charAt(start))) {
                start++;
            }
            String candidateFull = marker + safeFull.substring(Math.min(start, safeFull.length()));
            String candidateJson = composeJson(safeCategory, safeSummary, safeNote, safeBuild, safeReport, candidateFull, clientEpochSec);
            if (candidateJson.getBytes(StandardCharsets.UTF_8).length <= MAX_JSON_BYTES) {
                return candidateJson;
            }
            int excess = candidateJson.getBytes(StandardCharsets.UTF_8).length - MAX_JSON_BYTES;
            int step = Math.max(excess, Math.max(64, keepChars / 8));
            keepChars = Math.max(0, keepChars - step);
        }
        return composeJson(safeCategory, safeSummary, safeNote, safeBuild, safeReport, "", clientEpochSec);
    }

    private static String composeJson(
            String category,
            String summary,
            String note,
            String build,
            String report,
            String fullLog,
            long clientEpochSec) {
        StringBuilder sb = new StringBuilder(1024 + report.length() + Math.min(fullLog.length(), 65536));
        sb.append("{\"category\":");
        appendJsonString(sb, category);
        sb.append(",\"summary\":");
        appendJsonString(sb, summary);
        sb.append(",\"note\":");
        appendJsonString(sb, note);
        sb.append(",\"build\":");
        appendJsonString(sb, build);
        sb.append(",\"report\":");
        appendJsonString(sb, report);
        sb.append(",\"fullLog\":");
        appendJsonString(sb, fullLog);
        sb.append(",\"clientTime\":");
        sb.append(clientEpochSec);
        sb.append('}');
        return sb.toString();
    }

    private static String cleanText(String value, String fallback) {
        if (value == null) {
            return fallback;
        }
        return value.replace("\r\n", "\n").replace('\r', '\n').replace('\0', ' ');
    }

    private static String truncateUtf8(String value, int maxBytes) {
        if (value == null || maxBytes <= 0) {
            return "";
        }
        byte[] raw = value.getBytes(StandardCharsets.UTF_8);
        if (raw.length <= maxBytes) {
            return value;
        }
        int end = maxBytes;
        while (end > 0 && (raw[end] & 0xC0) == 0x80) {
            end--;
        }
        return new String(raw, 0, end, StandardCharsets.UTF_8);
    }

    static void appendJsonString(StringBuilder out, String value) {
        out.append('"');
        if (value != null) {
            for (int i = 0; i < value.length(); i++) {
                char c = value.charAt(i);
                switch (c) {
                    case '"':
                        out.append("\\\"");
                        break;
                    case '\\':
                        out.append("\\\\");
                        break;
                    case '\b':
                        out.append("\\b");
                        break;
                    case '\f':
                        out.append("\\f");
                        break;
                    case '\n':
                        out.append("\\n");
                        break;
                    case '\r':
                        out.append("\\r");
                        break;
                    case '\t':
                        out.append("\\t");
                        break;
                    default:
                        if (c < 0x20) {
                            out.append(String.format(Locale.US, "\\u%04x", (int) c));
                        } else {
                            out.append(c);
                        }
                        break;
                }
            }
        }
        out.append('"');
    }

    static byte[] gzipBytes(byte[] raw) throws IOException {
        ByteArrayOutputStream baos = new ByteArrayOutputStream(Math.max(64, raw.length / 2));
        try (GZIPOutputStream gz = new GZIPOutputStream(baos)) {
            gz.write(raw);
        }
        return baos.toByteArray();
    }

    static String gunzipToString(byte[] gzBytes, int maxBytes) throws IOException {
        try (GZIPInputStream gis = new GZIPInputStream(new ByteArrayInputStream(gzBytes));
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[4096];
            int total = 0;
            int read;
            while ((read = gis.read(buf)) != -1) {
                total += read;
                if (total > maxBytes) {
                    throw new IOException("gzip payload exceeded " + maxBytes + " bytes");
                }
                out.write(buf, 0, read);
            }
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    static boolean isAllowedEndpointUrl(String url, boolean allowLoopback) {
        if (url == null) {
            return false;
        }
        String trimmed = url.trim();
        if (trimmed.isEmpty() || trimmed.length() > 512) {
            return false;
        }
        URI uri;
        try {
            uri = new URI(trimmed);
        } catch (URISyntaxException e) {
            return false;
        }
        String scheme = uri.getScheme();
        String host = uri.getHost();
        if (scheme == null || host == null || host.isEmpty()) {
            return false;
        }
        String lowerScheme = scheme.toLowerCase(Locale.US);
        String lowerHost = host.toLowerCase(Locale.US);
        boolean isLoopback = "localhost".equals(lowerHost)
                || "127.0.0.1".equals(lowerHost)
                || "::1".equals(lowerHost)
                || "[::1]".equals(lowerHost);
        if (isLoopback) {
            return allowLoopback && ("http".equals(lowerScheme) || "https".equals(lowerScheme));
        }
        if (!"https".equals(lowerScheme)) {
            return false;
        }
        if (isPrivateIpv4Literal(lowerHost) || lowerHost.endsWith(".local")) {
            return false;
        }
        return true;
    }

    private static boolean isPrivateIpv4Literal(String host) {
        String[] parts = host.split("\\.");
        if (parts.length != 4) {
            return false;
        }
        int[] octets = new int[4];
        for (int i = 0; i < 4; i++) {
            try {
                octets[i] = Integer.parseInt(parts[i]);
            } catch (NumberFormatException e) {
                return false;
            }
            if (octets[i] < 0 || octets[i] > 255) {
                return false;
            }
        }
        try {
            InetAddress addr = InetAddress.getByAddress(new byte[] {
                (byte) octets[0], (byte) octets[1], (byte) octets[2], (byte) octets[3]
            });
            return addr.isLoopbackAddress() || addr.isSiteLocalAddress() || addr.isLinkLocalAddress() || addr.isAnyLocalAddress();
        } catch (IOException e) {
            return true;
        }
    }

    // Minimal pure-JDK JSON string-array extractor for "endpoints": [ "..." ].
    static List<String> parseEndpointsManifestJson(String json, boolean allowLoopback) {
        Set<String> result = new LinkedHashSet<>();
        if (json == null || json.isEmpty()) {
            return new ArrayList<>(result);
        }
        int keyIdx = json.indexOf("\"endpoints\"");
        if (keyIdx < 0) {
            return new ArrayList<>(result);
        }
        int arrStart = json.indexOf('[', keyIdx);
        if (arrStart < 0) {
            return new ArrayList<>(result);
        }
        int pos = arrStart + 1;
        while (pos < json.length()) {
            char ch = json.charAt(pos);
            if (ch == ']') {
                break;
            }
            if (ch == '"') {
                int[] nextPos = new int[1];
                String value = readJsonString(json, pos, nextPos);
                if (value == null) {
                    break;
                }
                if (isAllowedEndpointUrl(value, allowLoopback)) {
                    result.add(value.trim());
                }
                pos = nextPos[0];
            } else {
                pos++;
            }
        }
        return new ArrayList<>(result);
    }

    static String extractJsonStringField(String json, String fieldName) {
        if (json == null || fieldName == null || fieldName.isEmpty()) {
            return "";
        }
        String needle = "\"" + fieldName + "\"";
        int idx = 0;
        while (idx < json.length()) {
            int found = json.indexOf(needle, idx);
            if (found < 0) {
                return "";
            }
            int colon = skipWs(json, found + needle.length());
            if (colon < json.length() && json.charAt(colon) == ':') {
                int valStart = skipWs(json, colon + 1);
                if (valStart < json.length() && json.charAt(valStart) == '"') {
                    String parsed = readJsonString(json, valStart, new int[1]);
                    return parsed != null ? parsed : "";
                }
                return "";
            }
            idx = found + needle.length();
        }
        return "";
    }

    private static boolean extractJsonTrueField(String json, String fieldName) {
        if (json == null || fieldName == null) {
            return false;
        }
        String needle = "\"" + fieldName + "\"";
        int found = json.indexOf(needle);
        if (found < 0) {
            return false;
        }
        int colon = skipWs(json, found + needle.length());
        if (colon >= json.length() || json.charAt(colon) != ':') {
            return false;
        }
        int valStart = skipWs(json, colon + 1);
        return json.startsWith("true", valStart);
    }

    private static int skipWs(String s, int pos) {
        while (pos < s.length()) {
            char c = s.charAt(pos);
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                break;
            }
            pos++;
        }
        return pos;
    }

    private static String readJsonString(String s, int quoteStart, int[] outNextPos) {
        StringBuilder sb = new StringBuilder();
        int i = quoteStart + 1;
        while (i < s.length()) {
            char c = s.charAt(i++);
            if (c == '"') {
                outNextPos[0] = i;
                return sb.toString();
            }
            if (c == '\\') {
                if (i >= s.length()) {
                    return null;
                }
                char esc = s.charAt(i++);
                switch (esc) {
                    case '"': sb.append('"'); break;
                    case '\\': sb.append('\\'); break;
                    case '/': sb.append('/'); break;
                    case 'b': sb.append('\b'); break;
                    case 'f': sb.append('\f'); break;
                    case 'n': sb.append('\n'); break;
                    case 'r': sb.append('\r'); break;
                    case 't': sb.append('\t'); break;
                    case 'u':
                        if (i + 4 > s.length()) {
                            return null;
                        }
                        try {
                            sb.append((char) Integer.parseInt(s.substring(i, i + 4), 16));
                            i += 4;
                        } catch (NumberFormatException e) {
                            return null;
                        }
                        break;
                    default:
                        sb.append(esc);
                        break;
                }
            } else {
                sb.append(c);
            }
        }
        return null;
    }

    static SubmitResult parseSubmitResponse(int httpCode, String body) {
        boolean permanent = (httpCode == 400 || httpCode == 413);
        if (httpCode >= 200 && httpCode < 300) {
            boolean ok = extractJsonTrueField(body, "ok");
            String ticket = extractJsonStringField(body, "ticket");
            if (ok) {
                return new SubmitResult(true, httpCode, ticket, "", false);
            }
            String err = extractJsonStringField(body, "error");
            return new SubmitResult(false, httpCode, ticket, err.isEmpty() ? "invalid_response" : err, false);
        }
        String err = extractJsonStringField(body, "error");
        if (err.isEmpty()) {
            err = "http_" + httpCode;
        }
        return new SubmitResult(false, httpCode, "", err, permanent);
    }

    static List<String> fetchEndpointsManifest(boolean allowLoopback) {
        for (String manifestUrl : JSDELIVR_ENDPOINT_MANIFEST_URLS) {
            try {
                String body = httpGetText(manifestUrl, CONNECT_TIMEOUT_MS, 6000, MAX_MANIFEST_BYTES);
                List<String> parsed = parseEndpointsManifestJson(body, allowLoopback);
                if (!parsed.isEmpty()) {
                    return parsed;
                }
            } catch (IOException ignored) {
                // Try next CDN mirror.
            }
        }
        return new ArrayList<>();
    }

    static SubmitResult submitWithFailover(List<String> endpoints, byte[] gzipPayload, boolean allowLoopback) {
        if (endpoints == null || endpoints.isEmpty()) {
            return new SubmitResult(false, 0, "", "relay_unconfigured", false);
        }
        SubmitResult last = new SubmitResult(false, 0, "", "no_valid_endpoint", false);
        for (String endpoint : endpoints) {
            if (!isAllowedEndpointUrl(endpoint, allowLoopback)) {
                continue;
            }
            last = postGzip(endpoint.trim(), gzipPayload);
            if (last.ok || last.permanentRejection) {
                return last;
            }
        }
        return last;
    }

    private static SubmitResult postGzip(String endpoint, byte[] gzipPayload) {
        HttpURLConnection conn = null;
        try {
            URL url = new URL(endpoint);
            conn = (HttpURLConnection) url.openConnection();
            conn.setInstanceFollowRedirects(false);
            conn.setConnectTimeout(CONNECT_TIMEOUT_MS);
            conn.setReadTimeout(READ_TIMEOUT_MS);
            conn.setRequestMethod("POST");
            conn.setDoOutput(true);
            conn.setFixedLengthStreamingMode(gzipPayload.length);
            conn.setRequestProperty("Content-Type", "application/json; charset=utf-8");
            conn.setRequestProperty("Content-Encoding", "gzip");
            conn.setRequestProperty(APP_HEADER_NAME, APP_HEADER_VALUE);
            conn.setRequestProperty("Accept", "application/json");
            try (OutputStream out = conn.getOutputStream()) {
                out.write(gzipPayload);
                out.flush();
            }
            int code = conn.getResponseCode();
            InputStream in = code >= 200 && code < 400 ? conn.getInputStream() : conn.getErrorStream();
            String body = in != null ? readBoundedText(in, MAX_RESPONSE_BYTES) : "";
            return parseSubmitResponse(code, body);
        } catch (IOException e) {
            return new SubmitResult(false, 0, "", "network_error", false);
        } finally {
            if (conn != null) {
                conn.disconnect();
            }
        }
    }

    private static String httpGetText(String targetUrl, int connectMs, int readMs, int maxBytes) throws IOException {
        HttpURLConnection conn = null;
        try {
            conn = (HttpURLConnection) new URL(targetUrl).openConnection();
            conn.setInstanceFollowRedirects(true);
            conn.setConnectTimeout(connectMs);
            conn.setReadTimeout(readMs);
            conn.setRequestMethod("GET");
            conn.setRequestProperty("Accept", "application/json");
            int code = conn.getResponseCode();
            if (code < 200 || code >= 300) {
                throw new IOException("HTTP " + code);
            }
            try (InputStream in = conn.getInputStream()) {
                return readBoundedText(in, maxBytes);
            }
        } finally {
            if (conn != null) {
                conn.disconnect();
            }
        }
    }

    private static String readBoundedText(InputStream in, int maxBytes) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[2048];
        int total = 0;
        int read;
        while ((read = in.read(buf, 0, Math.min(buf.length, maxBytes - total))) != -1) {
            if (read == 0) {
                continue;
            }
            out.write(buf, 0, read);
            total += read;
            if (total >= maxBytes) {
                break;
            }
        }
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }

    static File enqueueOutbox(File outboxDir, byte[] gzipPayload, long nowMs) throws IOException {
        if (outboxDir == null || gzipPayload == null || gzipPayload.length == 0) {
            return null;
        }
        if (!outboxDir.isDirectory() && !outboxDir.mkdirs()) {
            throw new IOException("cannot create outbox dir: " + outboxDir);
        }
        int seq = OUTBOX_SEQ.incrementAndGet() & 0xFFFF;
        String baseName = OUTBOX_PREFIX + nowMs + "_" + seq + OUTBOX_SUFFIX;
        File target = new File(outboxDir, baseName);
        File tmp = new File(outboxDir, baseName + ".tmp");
        try {
            try (FileOutputStream out = new FileOutputStream(tmp)) {
                out.write(gzipPayload);
                out.getFD().sync();
            }
            if (!tmp.renameTo(target)) {
                throw new IOException("cannot rename outbox file: " + target);
            }
        } catch (IOException e) {
            //noinspection ResultOfMethodCallIgnored
            tmp.delete();
            throw e;
        }
        pruneOutbox(outboxDir, MAX_OUTBOX_FILES);
        return target;
    }

    static int countOutboxFiles(File outboxDir) {
        return listOutboxFiles(outboxDir).length;
    }

    static File[] listOutboxFiles(File outboxDir) {
        if (outboxDir == null || !outboxDir.isDirectory()) {
            return new File[0];
        }
        File[] files = outboxDir.listFiles((dir, name) -> name.startsWith(OUTBOX_PREFIX) && name.endsWith(OUTBOX_SUFFIX));
        if (files == null || files.length == 0) {
            return new File[0];
        }
        Arrays.sort(files, Comparator.comparing(File::getName));
        return files;
    }

    private static void pruneOutbox(File outboxDir, int maxKeep) {
        File[] files = listOutboxFiles(outboxDir);
        if (files.length <= maxKeep) {
            return;
        }
        int toRemove = files.length - maxKeep;
        for (int i = 0; i < toRemove; i++) {
            //noinspection ResultOfMethodCallIgnored
            files[i].delete();
        }
    }

    static OutboxFlushResult flushOutbox(File outboxDir, List<String> endpoints, boolean allowLoopback) {
        File[] files = listOutboxFiles(outboxDir);
        if (files.length == 0 || endpoints == null || endpoints.isEmpty()) {
            return new OutboxFlushResult(0, 0, files.length, "");
        }
        int sent = 0;
        int dropped = 0;
        int remaining = files.length;
        String lastTicket = "";
        for (File file : files) {
            byte[] payload;
            try {
                payload = readFileBytes(file, MAX_JSON_BYTES);
            } catch (IOException e) {
                // Corrupt or unreadable file: remove so it does not block the queue.
                if (file.delete()) {
                    dropped++;
                    remaining--;
                }
                continue;
            }
            SubmitResult res = submitWithFailover(endpoints, payload, allowLoopback);
            if (res.ok) {
                sent++;
                lastTicket = res.ticket;
                if (file.delete()) {
                    remaining--;
                }
            } else if (res.permanentRejection) {
                if (file.delete()) {
                    dropped++;
                    remaining--;
                }
            } else {
                // Transient error (offline / 429 / 5xx): keep queue intact for next launch.
                break;
            }
        }
        return new OutboxFlushResult(sent, dropped, remaining, lastTicket);
    }

    private static byte[] readFileBytes(File file, int maxBytes) throws IOException {
        if (file.length() <= 0 || file.length() > maxBytes) {
            throw new IOException("invalid outbox size: " + file.length());
        }
        try (FileInputStream in = new FileInputStream(file);
             ByteArrayOutputStream out = new ByteArrayOutputStream((int) file.length())) {
            byte[] buf = new byte[4096];
            int total = 0;
            int read;
            while ((read = in.read(buf)) != -1) {
                total += read;
                if (total > maxBytes) {
                    throw new IOException("outbox file too large");
                }
                out.write(buf, 0, read);
            }
            return out.toByteArray();
        }
    }
}
