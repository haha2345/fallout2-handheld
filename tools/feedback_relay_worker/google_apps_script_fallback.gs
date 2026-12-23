/**
 * Fallout 2 Handheld - Zero-Cost Google Apps Script Gmail Bridge (Fallback)
 *
 * Hard-pinned recipient: woden3702@gmail.com (ignores any client recipient).
 * Setup:
 *   1. Open https://script.google.com/ with woden3702@gmail.com
 *   2. New Project -> paste this file
 *   3. Optionally set Script Property APP_SHARED_KEY to match your Worker
 *   4. Deploy -> New deployment -> Web app -> Execute as: Me -> Who has access: Anyone
 *   5. Copy the Web App URL and run:
 *      wrangler secret put GAS_WEBHOOK_URL
 */

const TARGET_EMAIL = "woden3702@gmail.com";

function doPost(e) {
  try {
    const raw = (e && e.postData && e.postData.contents) ? e.postData.contents : "{}";
    const data = JSON.parse(raw);

    const expectedKey = PropertiesService.getScriptProperties().getProperty("APP_SHARED_KEY");
    if (expectedKey && data.secret !== expectedKey) {
      return jsonOut({ ok: false, error: "invalid_key" });
    }

    const subject = String(data.subject || "[F2-Handheld] Feedback").slice(0, 180);
    const body = String(data.body || "(empty)").slice(0, 50000);
    const fileName = String(data.attachmentName || "diagnostic.log")
      .replace(/[^a-zA-Z0-9._-]/g, "_")
      .slice(0, 64);
    const attachmentContent = String(data.attachmentContent || "").slice(0, 220000);

    const options = {};
    if (attachmentContent.length > 0) {
      options.attachments = [Utilities.newBlob(attachmentContent, "text/plain", fileName)];
    }

    MailApp.sendEmail(TARGET_EMAIL, subject, body, options);
    return jsonOut({ ok: true });
  } catch (err) {
    return jsonOut({ ok: false, error: "send_failed" });
  }
}

function jsonOut(obj) {
  return ContentService
    .createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.JSON);
}
