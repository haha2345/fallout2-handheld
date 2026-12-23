package com.alexbatalov.fallout2ce;

import java.nio.charset.StandardCharsets;
import java.util.List;

// Standalone pure-JDK compatibility test executed in GitHub Actions CI without Android SDK.
public final class FeedbackClientCompatibilityTestMain {
    private static void check(boolean cond, String msg) {
        if (!cond) {
            throw new AssertionError(msg);
        }
    }

    public static void main(String[] args) throws Exception {
        check("woden3702@gmail.com".equals(FeedbackClient.CONTACT_EMAIL), "recipient must be woden3702@gmail.com");

        String json = FeedbackClient.buildPayloadJson(
                "script_mod", "Test", "Note中文", "v1.3.2", "Summary", "Undefined opcode 0x8202", 123L);
        check(json.contains("0x8202"), "hex opcode preserved");
        check(!json.contains("\"recipient\""), "client must not send recipient");

        byte[] gz = FeedbackClient.gzipBytes(json.getBytes(StandardCharsets.UTF_8));
        String roundTrip = FeedbackClient.gunzipToString(gz, FeedbackClient.MAX_JSON_BYTES);
        check(json.equals(roundTrip), "gzip round-trip mismatch");

        List<String> eps = FeedbackClient.parseEndpointsManifestJson(
                "{\"version\":1,\"endpoints\":[\"http://bad.example/v1\",\"https://ok.workers.dev/v1/feedback\"]}", false);
        check(eps.size() == 1 && "https://ok.workers.dev/v1/feedback".equals(eps.get(0)), "manifest filter failed");

        FeedbackClient.SubmitResult ok = FeedbackClient.parseSubmitResponse(200, "{\"ok\":true,\"ticket\":\"F2-CI-1\"}");
        check(ok.ok && "F2-CI-1".equals(ok.ticket), "ticket parse failed");

        FeedbackClient.SubmitResult perm = FeedbackClient.parseSubmitResponse(413, "{\"ok\":false,\"error\":\"payload_too_large\"}");
        check(!perm.ok && perm.permanentRejection, "413 must be permanent rejection");

        System.out.println("FeedbackClientCompatibilityTestMain: PASS");
    }
}
