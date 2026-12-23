package com.alexbatalov.fallout2ce;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;

public final class UpdateReleaseCompatibilityTestMain {
    private UpdateReleaseCompatibilityTestMain() {
    }

    public static void main(String[] args) {
        if (UpdateRelease.versionCode("v1.3.0-mobile.12-chs.1") != 1030012) {
            throw new AssertionError("CHS release suffix must not hide the update");
        }
        if (UpdateRelease.versionCode("v1.3.0-mobile.13-chs.2") != 1030013) {
            throw new AssertionError("next CHS release version");
        }
        if (UpdateRelease.versionCode("v1.0.0") != 10100000) {
            throw new AssertionError("handheld v1.0.0 versionCode must be 10100000");
        }
        if (UpdateRelease.versionCode("v1.1.0") != 10101000) {
            throw new AssertionError("handheld v1.1.0 versionCode must be 10101000");
        }
        if (UpdateRelease.versionCode("v1.1.1") != 10101001) {
            throw new AssertionError("handheld v1.1.1 versionCode must be 10101001");
        }
        if (UpdateRelease.versionCode("v1.1.1") <= UpdateRelease.versionCode("v1.1.0")) {
            throw new AssertionError("patch bump v1.1.1 must strictly exceed v1.1.0");
        }
        if (UpdateRelease.versionCode("v1.1.0-handheld.1") != -1) {
            throw new AssertionError("suffixed tag v1.1.0-handheld.1 must be rejected");
        }
        if (!UpdateRelease.tagMatchesVersionName("v1.1.0", "1.1.0")) {
            throw new AssertionError("v1.1.0 tag must match 1.1.0 APK versionName");
        }
        if (!UpdateRelease.tagMatchesVersionName("v1.1.1", "1.1.1")) {
            throw new AssertionError("v1.1.1 tag must match 1.1.1 APK versionName");
        }
        if (UpdateRelease.tagMatchesVersionName("v1.1.1", "1.1.0")) {
            throw new AssertionError("mismatched handheld APK version must be rejected");
        }
        if (UpdateRelease.tagMatchesVersionName("v1.1.0-handheld.1", "1.1.0")) {
            throw new AssertionError("suffixed tag v1.1.0-handheld.1 must not match 1.1.0");
        }
        if (!"haha2345/fallout2-handheld".equals(UpdateRelease.RELEASE_REPOSITORY)) {
            throw new AssertionError("updates must use this fork's releases");
        }
        if (!UpdateRelease.tagMatchesVersionName("v1.3.0-mobile.13-chs.2", "1.3.0-mobile.13")) {
            throw new AssertionError("release suffix must not reject a matching APK");
        }
        if (UpdateRelease.tagMatchesVersionName("v1.3.0-mobile.13-chs.2", "1.3.0-mobile.12")) {
            throw new AssertionError("different APK version must be rejected");
        }

        // Domestic mirror routing, sidecar parsing, Content-Range, cert pin & standalone UpdateDownloader check.
        String hex = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        String sidecar = hex + "  Fallout2-Handheld-HF162D-v1.3.2-arm64.apk\n";
        if (!("sha256:" + hex).equals(UpdateRelease.parseSha256Sidecar(sidecar, "Fallout2-Handheld-HF162D-v1.3.2-arm64.apk"))) {
            throw new AssertionError("sha256 sidecar must parse cleanly");
        }
        if (UpdateRelease.parseSha256Sidecar(sidecar, "other.apk") != null) {
            throw new AssertionError("sha256 sidecar must reject mismatched filename");
        }
        long[] range = UpdateRelease.parseContentRange("bytes 0-1023/4096");
        if (range == null || range[0] != 0 || range[1] != 1023 || range[2] != 4096) {
            throw new AssertionError("Content-Range must parse cleanly");
        }
        if (UpdateRelease.parseContentRange("bytes 100-50/200") != null) {
            throw new AssertionError("inverted Content-Range must be rejected");
        }
        String apkUrl = "https://github.com/haha2345/fallout2-handheld/releases/download/v1.3.2/Fallout2-Handheld-HF162D-v1.3.2-arm64.apk";
        List<String> urls = UpdateRelease.candidateDownloadUrls(apkUrl, Collections.singletonList("https://gh-proxy.com/"));
        if (urls.size() < 2 || !urls.contains(apkUrl)) {
            throw new AssertionError("candidateDownloadUrls must include mirrors and direct GitHub");
        }
        if (!"v1.3.2".equals(UpdateRelease.extractTagFromRedirectLocation("https://github.com/haha2345/fallout2-handheld/releases/tag/v1.3.2"))) {
            throw new AssertionError("redirect tag extraction failed");
        }
        if (!"Fallout2-Handheld-HF162D-v1.3.2-arm64.apk".equals(UpdateRelease.expectedHandheldAssetName("v1.3.2", new String[] { "arm64-v8a" }))) {
            throw new AssertionError("expected handheld asset name mismatch");
        }
        if (!UpdateRelease.validMirrorPrefix("https://gh-proxy.com/") || UpdateRelease.validMirrorPrefix("https://127.0.0.1/")) {
            throw new AssertionError("mirror prefix SSRF validation failed");
        }
        if (UpdateRelease.matchesPinnedReleaseSigner(UpdateRelease.RELEASE_PACKAGE, new byte[][] { { 1, 2, 3 } })) {
            throw new AssertionError("wrong signer must be rejected by release cert pin");
        }
        String notes = UpdateRelease.extractChangelogNotes("## v1.3.1\n- old\n\n## v1.3.2\n- new item\n\n## v1.3.0\n- older", "v1.3.2");
        if (!notes.contains("new item") || notes.contains("old")) {
            throw new AssertionError("changelog section extraction failed");
        }
        boolean[] bits = new boolean[] { true, false, true, true, false, false, false, true, true };
        if (!Arrays.equals(bits, UpdateDownloader.decodeBitmap(UpdateDownloader.encodeBitmap(bits), bits.length))) {
            throw new AssertionError("bitmap round-trip failed");
        }
        System.out.println("UpdateReleaseCompatibilityTestMain: ok");
    }
}
