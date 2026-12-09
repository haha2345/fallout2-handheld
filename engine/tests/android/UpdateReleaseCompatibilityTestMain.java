package com.alexbatalov.fallout2ce;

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
        if (UpdateRelease.versionCode("v1.0.1") <= UpdateRelease.versionCode("v1.0.0")) {
            throw new AssertionError("patch bump must increment versionCode");
        }
        if (!UpdateRelease.tagMatchesVersionName("v1.0.0", "1.0.0")) {
            throw new AssertionError("v1.0.0 tag must match 1.0.0 APK versionName");
        }
        if (UpdateRelease.tagMatchesVersionName("v1.0.1", "1.0.0")) {
            throw new AssertionError("mismatched handheld APK version must be rejected");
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
        System.out.println("UpdateReleaseCompatibilityTestMain: ok");
    }
}
