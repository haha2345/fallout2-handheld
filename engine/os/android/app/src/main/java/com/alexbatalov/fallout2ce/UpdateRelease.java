package com.alexbatalov.fallout2ce;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.InetAddress;
import java.net.URI;
import java.net.URISyntaxException;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

// The release policy, independent of Android and the network.
final class UpdateRelease {
    static final String RELEASE_PACKAGE = "io.github.imbaner.fallout2ce";
    static final String RELEASE_REPOSITORY = "haha2345/fallout2-handheld";
    // Must match EXPECTED_CERT_SHA256 in .github/workflows/android-release.yml.
    static final String RELEASE_CERT_SHA256 = "0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e";
    static final long MAX_APK_SIZE = 128 * 1024 * 1024L;
    static final int MAX_METADATA_SIZE = 1024 * 1024;
    static final int MAX_NOTES_LENGTH = 32768;
    static final long HANDHELD_VERSION_BASE = 10_000_000L;

    static final List<String> DEFAULT_DOWNLOAD_PREFIXES = Collections.unmodifiableList(Arrays.asList(
        "https://gh-proxy.com/",
        "https://edgeone.gh-proxy.com/",
        "https://ghproxy.monkeyray.net/",
        "https://ghfile.geekertao.top/",
        "https://v6.gh-proxy.org/",
        ""
    ));

    static final List<String> DEFAULT_API_PREFIXES = Collections.unmodifiableList(Arrays.asList(
        "https://gh-proxy.com/",
        ""
    ));

    static final List<String> JSDELIVR_GH_ROOTS = Collections.unmodifiableList(Arrays.asList(
        "https://cdn.jsdelivr.net/gh/",
        "https://testingcf.jsdelivr.net/gh/",
        "https://fastly.jsdelivr.net/gh/",
        "https://gcore.jsdelivr.net/gh/"
    ));

    private static final Pattern HANDHELD_TAG = Pattern.compile(
        "v([0-9]+)\\.([0-9]+)\\.([0-9]+)");
    private static final Pattern LEGACY_MOBILE_TAG = Pattern.compile(
        "v([0-9]+)\\.([0-9]+)\\.([0-9]+)-mobile\\.([0-9]+)(?:-chs\\.[0-9]+)?");
    private static final Pattern CONTENT_RANGE_PATTERN = Pattern.compile(
        "^bytes\\s+([0-9]+)-([0-9]+)/([0-9]+)$");
    private static final Pattern SHA256_SIDECAR_LINE = Pattern.compile(
        "^([0-9a-fA-F]{64})(?:\\s+[ *]?(\\S+))?\\s*$");
    private static final Pattern TAG_IN_LOCATION = Pattern.compile(
        "/releases/tag/(v[0-9]+\\.[0-9]+\\.[0-9]+)(?:[/?#].*)?$");
    private static final Pattern SAFE_HOST = Pattern.compile(
        "^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?(?:\\.[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?)+$");
    private static final Pattern IPV4_LITERAL = Pattern.compile(
        "^([0-9]{1,3})\\.([0-9]{1,3})\\.([0-9]{1,3})\\.([0-9]{1,3})$");

    private UpdateRelease() {
    }

    // The same formula as app/build.gradle. Supports both handheld semantic
    // tags (v1.0.0 -> 10,100,000) and legacy mobile tags (v1.3.0-mobile.13 ->
    // 1,030,013). Unknown or overflowing tags aren't an update.
    static long versionCode(String tag) {
        if (tag == null || tag.length() > 64) return -1;
        Matcher legacy = LEGACY_MOBILE_TAG.matcher(tag);
        if (legacy.matches()) {
            try {
                long major = Long.parseLong(legacy.group(1));
                long minor = Long.parseLong(legacy.group(2));
                long patch = Long.parseLong(legacy.group(3));
                long mobile = Long.parseLong(legacy.group(4));
                long code = Math.addExact(Math.multiplyExact(major, 1000000), Math.multiplyExact(minor, 10000));
                code = Math.addExact(code, Math.multiplyExact(patch, 100));
                code = Math.addExact(code, mobile);
                return code > 0 && code <= Integer.MAX_VALUE ? code : -1;
            } catch (NumberFormatException | ArithmeticException e) {
                return -1;
            }
        }
        Matcher handheld = HANDHELD_TAG.matcher(tag);
        if (!handheld.matches()) {
            return -1;
        }
        try {
            long major = Long.parseLong(handheld.group(1));
            long minor = Long.parseLong(handheld.group(2));
            long patch = Long.parseLong(handheld.group(3));
            if ((major == 0 && minor == 0 && patch == 0) || minor >= 100 || patch >= 1000) {
                return -1;
            }
            long code = Math.addExact(HANDHELD_VERSION_BASE, Math.multiplyExact(major, 100_000L));
            code = Math.addExact(code, Math.multiplyExact(minor, 1_000L));
            code = Math.addExact(code, patch);
            return code > 0 && code <= Integer.MAX_VALUE ? code : -1;
        } catch (NumberFormatException | ArithmeticException e) {
            return -1;
        }
    }

    static boolean tagMatchesVersionName(String tag, String versionName) {
        if (versionName == null) return false;
        long tagVersion = versionCode(tag);
        long apkVersion = versionCode("v" + versionName);
        return tagVersion > 0 && tagVersion == apkVersion;
    }

    static String assetSuffix(String abi) {
        if ("arm64-v8a".equals(abi)) return "-arm64.apk";
        if ("armeabi-v7a".equals(abi)) return "-armv7.apk";
        if ("x86".equals(abi)) return "-x86.apk";
        if ("x86_64".equals(abi)) return "-x86_64.apk";
        return null;
    }

    static int assetIndex(String[] names, String[] abis) {
        for (String abi : abis) {
            String suffix = assetSuffix(abi);
            if (suffix == null) continue;
            for (int index = 0; index < names.length; index++) {
                if (names[index] != null && names[index].endsWith(suffix)) return index;
            }
        }
        return -1;
    }

    static String expectedHandheldAssetName(String tag, String[] abis) {
        if (tag == null || versionCode(tag) < 0 || abis == null) return null;
        String version = tag.startsWith("v") ? tag.substring(1) : tag;
        for (String abi : abis) {
            String suffix = assetSuffix(abi);
            if (suffix != null) {
                return "Fallout2-Handheld-HF162D-v" + version + suffix;
            }
        }
        return null;
    }

    static String repository(String packageName, String buildType, boolean debuggable, String override) {
        if (RELEASE_PACKAGE.equals(packageName)) return RELEASE_REPOSITORY;
        // A debug APK must never offer the public APK with another package
        // and signing key. Only an explicitly chosen test repository works.
        // `phone` uses optimized release code and DEBUG=false, but the test
        // package and debug signing key (app/build.gradle).
        boolean testBuild = debuggable || "phone".equals(buildType);
        if (testBuild && override != null && !RELEASE_REPOSITORY.equalsIgnoreCase(override)
            && override.matches("[A-Za-z0-9_-][A-Za-z0-9_.-]*/[A-Za-z0-9_-][A-Za-z0-9_.-]*")) {
            return override;
        }
        return null;
    }

    static boolean shouldCheck(long now, long last, boolean manual) {
        return manual || now < last || now - last >= 60 * 60 * 1000L;
    }

    static boolean trustedUrl(String url) {
        try {
            if (url == null || url.length() > 4096) return false;
            URI parsed = new URI(url);
            String host = parsed.getHost();
            if (host == null) return false;
            host = host.toLowerCase(Locale.ROOT);
            return "https".equals(parsed.getScheme()) && parsed.getRawUserInfo() == null && parsed.getRawFragment() == null
                && (parsed.getPort() == -1 || parsed.getPort() == 443)
                && ("api.github.com".equals(host) || "github.com".equals(host)
                    || "release-assets.githubusercontent.com".equals(host) || "objects.githubusercontent.com".equals(host));
        } catch (URISyntaxException e) { return false; }
    }

    static boolean validMirrorPrefix(String prefix) {
        if (prefix == null) return false;
        if (prefix.isEmpty()) return true;
        if (prefix.length() > 256 || !prefix.endsWith("/") || prefix.indexOf('\\') >= 0
            || prefix.indexOf('\r') >= 0 || prefix.indexOf('\n') >= 0 || prefix.indexOf(' ') >= 0) {
            return false;
        }
        try {
            URI parsed = new URI(prefix);
            if (!"https".equals(parsed.getScheme())) return false;
            if (parsed.getRawUserInfo() != null || parsed.getRawQuery() != null || parsed.getRawFragment() != null) {
                return false;
            }
            if (parsed.getPort() != -1 && parsed.getPort() != 443) return false;
            String host = parsed.getHost();
            if (host == null) return false;
            host = host.toLowerCase(Locale.ROOT);
            if (!SAFE_HOST.matcher(host).matches() || isDisallowedHost(host)) return false;
            String path = parsed.getRawPath();
            return "/".equals(path);
        } catch (URISyntaxException e) {
            return false;
        }
    }

    static boolean trustedTransportUrl(String url, boolean allowLoopback) {
        if (url == null || url.length() > 4096 || url.indexOf('\\') >= 0
            || url.indexOf('\r') >= 0 || url.indexOf('\n') >= 0 || url.indexOf(' ') >= 0) {
            return false;
        }
        try {
            URI parsed = new URI(url);
            String scheme = parsed.getScheme();
            String host = parsed.getHost();
            if (scheme == null || host == null) return false;
            if (parsed.getRawUserInfo() != null || parsed.getRawFragment() != null) return false;
            host = host.toLowerCase(Locale.ROOT);
            if (allowLoopback && ("127.0.0.1".equals(host) || "localhost".equals(host) || "::1".equals(host))) {
                return "http".equals(scheme) || "https".equals(scheme);
            }
            if (!"https".equals(scheme)) return false;
            if (parsed.getPort() != -1 && parsed.getPort() != 443) return false;
            if (!SAFE_HOST.matcher(host).matches()) return false;
            return !isDisallowedHost(host);
        } catch (URISyntaxException e) {
            return false;
        }
    }

    private static boolean isDisallowedHost(String host) {
        if ("localhost".equals(host) || host.endsWith(".localhost") || host.endsWith(".local")
            || host.endsWith(".internal") || host.endsWith(".home.arpa")
            || "::1".equals(host) || "[::1]".equals(host)) {
            return true;
        }
        Matcher m = IPV4_LITERAL.matcher(host);
        if (m.matches()) {
            try {
                int a = Integer.parseInt(m.group(1));
                int b = Integer.parseInt(m.group(2));
                int c = Integer.parseInt(m.group(3));
                int d = Integer.parseInt(m.group(4));
                if (a > 255 || b > 255 || c > 255 || d > 255) return true;
                if (a == 0 || a == 10 || a == 127) return true;
                if (a == 169 && b == 254) return true;
                if (a == 172 && b >= 16 && b <= 31) return true;
                if (a == 192 && b == 168) return true;
                if (a == 100 && b >= 64 && b <= 127) return true;
                if (a >= 224) return true;
                InetAddress addr = InetAddress.getByName(host);
                return addr.isLoopbackAddress() || addr.isSiteLocalAddress() || addr.isLinkLocalAddress()
                    || addr.isAnyLocalAddress() || addr.isMulticastAddress();
            } catch (Exception e) {
                return true;
            }
        }
        return false;
    }

    static List<String> candidateDownloadUrls(String canonicalAssetUrl, List<String> extraPrefixes) {
        if (canonicalAssetUrl == null || !trustedUrl(canonicalAssetUrl)) {
            return Collections.emptyList();
        }
        URI parsed = URI.create(canonicalAssetUrl);
        if (!"github.com".equalsIgnoreCase(parsed.getHost()) || parsed.getRawQuery() != null) {
            return Collections.emptyList();
        }
        Set<String> urls = new LinkedHashSet<String>();
        if (extraPrefixes != null) {
            for (String prefix : extraPrefixes) {
                if (validMirrorPrefix(prefix) && !prefix.isEmpty()) {
                    urls.add(prefix + canonicalAssetUrl);
                }
            }
        }
        for (String prefix : DEFAULT_DOWNLOAD_PREFIXES) {
            if (validMirrorPrefix(prefix)) {
                urls.add(prefix + canonicalAssetUrl);
            }
        }
        urls.add(canonicalAssetUrl);
        return new ArrayList<String>(urls);
    }

    static List<String> candidateApiUrls(String canonicalApiUrl, List<String> extraPrefixes) {
        if (canonicalApiUrl == null || !trustedUrl(canonicalApiUrl)) {
            return Collections.emptyList();
        }
        Set<String> urls = new LinkedHashSet<String>();
        if (extraPrefixes != null) {
            for (String prefix : extraPrefixes) {
                if (validMirrorPrefix(prefix) && !prefix.isEmpty()) {
                    urls.add(prefix + canonicalApiUrl);
                }
            }
        }
        for (String prefix : DEFAULT_API_PREFIXES) {
            if (validMirrorPrefix(prefix)) {
                urls.add(prefix + canonicalApiUrl);
            }
        }
        urls.add(canonicalApiUrl);
        return new ArrayList<String>(urls);
    }

    static boolean isDirectGitHubUrl(String url) {
        return trustedUrl(url);
    }

    static boolean validAsset(String url, String repository, String tag, long size, String digest) {
        if (versionCode(tag) < 0 || size <= 0 || size > MAX_APK_SIZE || !validDigest(digest) || !trustedUrl(url)) return false;
        URI parsed = URI.create(url);
        String prefix = "/" + repository + "/releases/download/" + tag + "/";
        String path = parsed.getRawPath();
        // Only an asset of this repository and release may start a download.
        // CDN URLs are accepted only as HTTPS redirects of that request.
        return "github.com".equalsIgnoreCase(parsed.getHost()) && parsed.getRawQuery() == null
            && path != null && path.startsWith(prefix) && path.substring(prefix.length()).matches("[A-Za-z0-9_.-]+\\.apk");
    }

    static boolean validDigest(String digest) {
        return digest != null && digest.matches("sha256:[0-9a-fA-F]{64}");
    }

    static String parseSha256Sidecar(String content, String expectedFileName) {
        if (content == null) return null;
        String[] lines = content.split("\\r?\\n");
        for (String raw : lines) {
            String line = raw.trim();
            if (line.isEmpty() || line.startsWith("#")) continue;
            Matcher m = SHA256_SIDECAR_LINE.matcher(line);
            if (!m.matches()) continue;
            String hex = m.group(1).toLowerCase(Locale.ROOT);
            String file = m.group(2);
            if (file == null || file.isEmpty()) {
                return "sha256:" + hex;
            }
            if (expectedFileName == null || expectedFileName.equals(file)) {
                return "sha256:" + hex;
            }
        }
        return null;
    }

    static long[] parseContentRange(String contentRange) {
        if (contentRange == null) return null;
        Matcher m = CONTENT_RANGE_PATTERN.matcher(contentRange.trim());
        if (!m.matches()) return null;
        try {
            long start = Long.parseLong(m.group(1));
            long end = Long.parseLong(m.group(2));
            long total = Long.parseLong(m.group(3));
            if (start < 0 || end < start || total <= 0 || end >= total) return null;
            return new long[] { start, end, total };
        } catch (NumberFormatException e) {
            return null;
        }
    }

    static boolean hasZipMagic(byte[] header, int len) {
        return header != null && len >= 4
            && (header[0] & 0xFF) == 0x50
            && (header[1] & 0xFF) == 0x4B
            && (header[2] & 0xFF) == 0x03
            && (header[3] & 0xFF) == 0x04;
    }

    static boolean isHtmlContentType(String contentType) {
        if (contentType == null) return false;
        String lower = contentType.toLowerCase(Locale.ROOT);
        return lower.contains("text/html") || lower.contains("application/xhtml");
    }

    static String extractTagFromRedirectLocation(String location) {
        if (location == null || location.isEmpty()) return null;
        Matcher m = TAG_IN_LOCATION.matcher(location.trim());
        if (!m.find()) return null;
        String tag = m.group(1);
        return versionCode(tag) > 0 ? tag : null;
    }

    static String extractChangelogNotes(String markdown, String tag) {
        if (markdown == null || tag == null || versionCode(tag) < 0) return "";
        String[] lines = markdown.split("\\r?\\n");
        String targetPrefix = "## " + tag;
        String targetAlt = "## [" + tag;
        StringBuilder out = new StringBuilder();
        boolean found = false;
        for (String line : lines) {
            if (!found) {
                if (line.startsWith(targetPrefix) || line.startsWith(targetAlt)) {
                    String nextChar = line.length() > targetPrefix.length()
                        ? String.valueOf(line.charAt(targetPrefix.length())) : "";
                    if (line.startsWith(targetAlt) || nextChar.isEmpty() || nextChar.equals(" ")
                        || nextChar.equals("(") || nextChar.equals("-")) {
                        found = true;
                        out.append(line).append('\n');
                    }
                }
            } else {
                if (line.startsWith("## ")) break;
                out.append(line).append('\n');
                if (out.length() >= MAX_NOTES_LENGTH) {
                    return out.substring(0, MAX_NOTES_LENGTH) + "\n…";
                }
            }
        }
        return out.toString().trim();
    }

    static String sha256Hex(byte[] bytes) {
        if (bytes == null) return null;
        MessageDigest hash;
        try {
            hash = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
        byte[] digest = hash.digest(bytes);
        char[] hex = new char[digest.length * 2];
        final char[] digits = "0123456789abcdef".toCharArray();
        for (int i = 0; i < digest.length; i++) {
            int v = digest[i] & 0xFF;
            hex[i * 2] = digits[v >>> 4];
            hex[i * 2 + 1] = digits[v & 0x0F];
        }
        return new String(hex);
    }

    static boolean matchesDigest(File file, String expected) throws IOException {
        if (!validDigest(expected)) return false;
        MessageDigest hash;
        try { hash = MessageDigest.getInstance("SHA-256"); }
        catch (NoSuchAlgorithmException e) { throw new IllegalStateException(e); }
        try (InputStream in = new FileInputStream(file)) {
            byte[] buffer = new byte[65536];
            int count;
            while ((count = in.read(buffer)) != -1) hash.update(buffer, 0, count);
        }
        byte[] bytes = new byte[32];
        for (int index = 0; index < bytes.length; index++) {
            bytes[index] = (byte) Integer.parseInt(expected.substring(7 + index * 2, 9 + index * 2), 16);
        }
        return MessageDigest.isEqual(bytes, hash.digest());
    }

    static boolean sameSigners(byte[][] installed, byte[][] downloaded) {
        if (installed == null || downloaded == null || installed.length == 0 || installed.length != downloaded.length) return false;
        boolean[] used = new boolean[downloaded.length];
        for (byte[] signer : installed) {
            if (signer == null || signer.length == 0) return false;
            boolean found = false;
            for (int index = 0; index < downloaded.length; index++) {
                if (!used[index] && Arrays.equals(signer, downloaded[index])) {
                    used[index] = true;
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        return true;
    }

    static boolean matchesPinnedReleaseSigner(String packageName, byte[][] candidateSigners) {
        if (!RELEASE_PACKAGE.equals(packageName)) {
            return true;
        }
        if (candidateSigners == null || candidateSigners.length == 0 || candidateSigners[0] == null || candidateSigners[0].length == 0) {
            return false;
        }
        String fingerprint = sha256Hex(candidateSigners[0]);
        return RELEASE_CERT_SHA256.equalsIgnoreCase(fingerprint);
    }
}
