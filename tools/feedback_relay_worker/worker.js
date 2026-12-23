// Fallout 2 Handheld - Zero-Cost Feedback Relay Worker (Cloudflare Workers Free)
//
// Hard-pinned recipient: ONLY delivers to woden3702@gmail.com.
// Any `to` / `recipient` field sent by a client is completely ignored so this
// worker can never be abused as an open spam relay.
//
// Supported 100%-free delivery backends (auto-selected by configured env):
//   1. env.GAS_WEBHOOK_URL  - Google Apps Script Web App -> Gmail MailApp (0 cost, no custom domain)
//   2. env.RESEND_API_KEY   - Resend Free Tier (3,000 emails/mo free, onboarding@resend.dev, no domain)
//   3. env.SEND_EMAIL       - Cloudflare Email Routing native send_email binding (0 cost, verified Gmail)

const RECIPIENT_EMAIL = "woden3702@gmail.com";
const APP_HEADER_VALUE = "fallout2-handheld";
const MAX_BODY_BYTES = 256 * 1024;
const RATE_LIMIT_WINDOW_MS = 10 * 60 * 1000;
const RATE_LIMIT_MAX = 5;

const CORS_HEADERS = {
  "Access-Control-Allow-Origin": "*",
  "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
  "Access-Control-Allow-Headers": "Content-Type, Content-Encoding, X-F2-App, X-F2-Key",
  "Access-Control-Max-Age": "86400",
};

// Best-effort isolate-level sliding window limiter.
const ipBuckets = new Map();

function jsonResponse(status, payload) {
  return new Response(JSON.stringify(payload), {
    status,
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": "no-store",
      ...CORS_HEADERS,
    },
  });
}

function checkRateLimit(ip, nowMs) {
  const key = ip || "unknown";
  if (ipBuckets.size > 2000) {
    for (const [k, stamps] of ipBuckets.entries()) {
      const fresh = stamps.filter((t) => nowMs - t < RATE_LIMIT_WINDOW_MS);
      if (fresh.length === 0) ipBuckets.delete(k);
      else ipBuckets.set(k, fresh);
    }
  }
  const existing = ipBuckets.get(key) || [];
  const fresh = existing.filter((t) => nowMs - t < RATE_LIMIT_WINDOW_MS);
  if (fresh.length >= RATE_LIMIT_MAX) {
    ipBuckets.set(key, fresh);
    return false;
  }
  fresh.push(nowMs);
  ipBuckets.set(key, fresh);
  return true;
}

function generateTicketId(now) {
  const yy = String(now.getUTCFullYear()).slice(-2);
  const mm = String(now.getUTCMonth() + 1).padStart(2, "0");
  const dd = String(now.getUTCDate()).padStart(2, "0");
  const bytes = new Uint8Array(3);
  crypto.getRandomValues(bytes);
  const hex = Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("").toUpperCase();
  return `F2-${yy}${mm}${dd}-${hex}`;
}

function safeLine(value, maxLen) {
  if (typeof value !== "string") return "";
  return value.replace(/[\r\n\u0000-\u001f]+/g, " ").trim().slice(0, maxLen);
}

function safeBlock(value, maxLen) {
  if (typeof value !== "string") return "";
  return value.replace(/\r\n/g, "\n").replace(/\u0000/g, "").slice(0, maxLen);
}

function utf8ToBase64(text) {
  const bytes = new TextEncoder().encode(text);
  let binary = "";
  const chunk = 0x8000;
  for (let i = 0; i < bytes.length; i += chunk) {
    const slice = bytes.subarray(i, i + chunk);
    binary += String.fromCharCode.apply(null, slice);
  }
  return btoa(binary);
}

function wrapBase64(b64) {
  const lines = [];
  for (let i = 0; i < b64.length; i += 76) {
    lines.push(b64.slice(i, i + 76));
  }
  return lines.join("\r\n");
}

function encodeMimeHeaderUtf8(text) {
  if (/^[\x20-\x7e]*$/.test(text)) return text;
  return `=?UTF-8?B?${utf8ToBase64(text)}?=`;
}

async function readBoundedBytes(stream, maxBytes) {
  if (!stream) return new Uint8Array(0);
  const reader = stream.getReader();
  const chunks = [];
  let total = 0;
  while (true) {
    const { done, value } = await reader.read();
    if (done) break;
    if (!value || value.byteLength === 0) continue;
    total += value.byteLength;
    if (total > maxBytes) {
      await reader.cancel();
      const err = new Error("payload_too_large");
      err.code = "payload_too_large";
      throw err;
    }
    chunks.push(value);
  }
  const merged = new Uint8Array(total);
  let offset = 0;
  for (const chunk of chunks) {
    merged.set(chunk, offset);
    offset += chunk.byteLength;
  }
  return merged;
}

async function readRequestJson(request) {
  const encoding = (request.headers.get("Content-Encoding") || "").toLowerCase().trim();
  if (!request.body) {
    const err = new Error("empty_body");
    err.code = "bad_request";
    throw err;
  }

  let rawBytes;
  if (encoding === "gzip") {
    const compressed = await readBoundedBytes(request.body, MAX_BODY_BYTES);
    if (typeof DecompressionStream !== "function") {
      const err = new Error("gzip_unsupported");
      err.code = "bad_request";
      throw err;
    }
    const ds = new DecompressionStream("gzip");
    const writer = ds.writable.getWriter();
    const writePromise = writer.write(compressed).then(() => writer.close());
    try {
      rawBytes = await readBoundedBytes(ds.readable, MAX_BODY_BYTES);
      await writePromise;
    } catch (e) {
      if (e && e.code === "payload_too_large") throw e;
      const err = new Error("invalid_gzip");
      err.code = "bad_request";
      throw err;
    }
  } else if (encoding === "" || encoding === "identity") {
    rawBytes = await readBoundedBytes(request.body, MAX_BODY_BYTES);
  } else {
    const err = new Error("unsupported_encoding");
    err.code = "bad_request";
    throw err;
  }

  if (rawBytes.byteLength === 0) {
    const err = new Error("empty_body");
    err.code = "bad_request";
    throw err;
  }

  try {
    const text = new TextDecoder("utf-8", { fatal: true }).decode(rawBytes);
    const parsed = JSON.parse(text);
    if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) {
      throw new Error("not_object");
    }
    return parsed;
  } catch (_) {
    const err = new Error("invalid_json");
    err.code = "bad_request";
    throw err;
  }
}

function buildEmailMessage(ticket, payload) {
  const category = safeLine(payload.category || "general", 32) || "general";
  const summary = safeLine(payload.summary || "Handheld feedback", 100) || "Handheld feedback";
  const note = safeBlock(payload.note || "", 1000);
  const build = safeLine(payload.build || "", 320);
  const report = safeBlock(payload.report || "", 16 * 1024);
  const fullLog = safeBlock(payload.fullLog || "", 200 * 1024);
  const subject = `[F2-Handheld][${category}] ${summary} (#${ticket})`;
  const attachmentName = `diagnostic_${ticket}.log`;

  const bodyLines = [
    `Ticket: #${ticket}`,
    `Recipient: ${RECIPIENT_EMAIL}`,
    `Category: ${category}`,
  ];
  if (build) bodyLines.push(`Build: ${build}`);
  if (note) {
    bodyLines.push("", "=== Player Note ===", note);
  }
  if (report) {
    bodyLines.push("", "=== Summary Report ===", report);
  }
  bodyLines.push("", `Full diagnostic log attached as ${attachmentName}.`);
  const textBody = bodyLines.join("\n");

  const attachmentContent = fullLog || report || textBody;
  return { subject, textBody, attachmentName, attachmentContent };
}

async function deliverViaGas(env, email) {
  const gasUrl = String(env.GAS_WEBHOOK_URL || "").trim();
  const sharedKey = String(env.APP_SHARED_KEY || "").trim();
  const body = JSON.stringify({
    secret: sharedKey,
    subject: email.subject,
    body: email.textBody,
    attachmentName: email.attachmentName,
    attachmentContent: email.attachmentContent,
  });
  let resp = await fetch(gasUrl, {
    method: "POST",
    headers: { "Content-Type": "application/json; charset=utf-8" },
    body,
    redirect: "manual",
  });
  // Google Apps Script executes doPost() on the initial POST and returns a
  // 301/302/303 redirect to script.googleusercontent.com/macros/echo?... which
  // MUST be fetched with GET (re-sending POST triggers HTTP 411).
  if (resp.status === 301 || resp.status === 302 || resp.status === 303) {
    const location = resp.headers.get("Location");
    if (!location) {
      throw new Error(`gas_redirect_missing_location_${resp.status}`);
    }
    const echoUrl = new URL(location, gasUrl).toString();
    resp = await fetch(echoUrl, { method: "GET", redirect: "follow" });
  }
  if (!resp.ok) {
    throw new Error(`gas_http_${resp.status}`);
  }
  const text = await resp.text();
  if (text && text.includes('"ok":false')) {
    throw new Error("gas_rejected");
  }
  return "gas";
}

async function deliverViaResend(env, email) {
  const apiKey = String(env.RESEND_API_KEY || "").trim();
  const from = String(env.RESEND_FROM || "").trim() || "Fallout2 Feedback <onboarding@resend.dev>";
  const resp = await fetch("https://api.resend.com/emails", {
    method: "POST",
    headers: {
      Authorization: `Bearer ${apiKey}`,
      "Content-Type": "application/json",
    },
    body: JSON.stringify({
      from,
      to: [RECIPIENT_EMAIL],
      subject: email.subject,
      text: email.textBody,
      attachments: [
        {
          filename: email.attachmentName,
          content: utf8ToBase64(email.attachmentContent),
          content_type: "text/plain; charset=utf-8",
        },
      ],
    }),
  });
  if (!resp.ok) {
    throw new Error(`resend_http_${resp.status}`);
  }
  return "resend";
}

function buildRawMimeMessage(fromAddr, toAddr, email) {
  const boundary = `----F2Boundary_${Date.now().toString(16)}`;
  const bodyB64 = wrapBase64(utf8ToBase64(email.textBody));
  const attachB64 = wrapBase64(utf8ToBase64(email.attachmentContent));
  return [
    `From: ${fromAddr}`,
    `To: ${toAddr}`,
    `Subject: ${encodeMimeHeaderUtf8(email.subject)}`,
    `Date: ${new Date().toUTCString()}`,
    "MIME-Version: 1.0",
    `Content-Type: multipart/mixed; boundary="${boundary}"`,
    "",
    `--${boundary}`,
    'Content-Type: text/plain; charset="utf-8"',
    "Content-Transfer-Encoding: base64",
    "",
    bodyB64,
    "",
    `--${boundary}`,
    `Content-Type: text/plain; charset="utf-8"; name="${email.attachmentName}"`,
    "Content-Transfer-Encoding: base64",
    `Content-Disposition: attachment; filename="${email.attachmentName}"`,
    "",
    attachB64,
    "",
    `--${boundary}--`,
    "",
  ].join("\r\n");
}

async function deliverViaCloudflareEmail(env, email) {
  const fromAddr = env.CF_EMAIL_FROM || "feedback@fallout2-handheld.workers.dev";
  const raw = buildRawMimeMessage(fromAddr, RECIPIENT_EMAIL, email);
  if (typeof env.SEND_EMAIL.send === "function") {
    // Support both raw-string test mocks and Cloudflare EmailMessage constructor if available.
    const msg =
      typeof globalThis.EmailMessage === "function"
        ? new globalThis.EmailMessage(fromAddr, RECIPIENT_EMAIL, raw)
        : { from: fromAddr, to: RECIPIENT_EMAIL, raw };
    await env.SEND_EMAIL.send(msg);
    return "cf_email";
  }
  throw new Error("cf_email_invalid_binding");
}

export default {
  async fetch(request, env = {}) {
    const url = new URL(request.url);
    const method = request.method.toUpperCase();

    if (method === "OPTIONS") {
      return new Response(null, { status: 204, headers: CORS_HEADERS });
    }

    if (method === "GET" && (url.pathname === "/health" || url.pathname === "/")) {
      return jsonResponse(200, {
        ok: true,
        service: "fallout2-handheld-feedback",
        recipient: RECIPIENT_EMAIL,
      });
    }

    if (method !== "POST" || url.pathname !== "/v1/feedback") {
      return jsonResponse(404, { ok: false, error: "not_found" });
    }

    if (request.headers.get("X-F2-App") !== APP_HEADER_VALUE) {
      return jsonResponse(403, { ok: false, error: "forbidden_app" });
    }

    const sharedKey = String(env.APP_SHARED_KEY || "").trim();
    if (sharedKey && request.headers.get("X-F2-Key") !== sharedKey) {
      return jsonResponse(403, { ok: false, error: "invalid_key" });
    }

    const clientIp = request.headers.get("CF-Connecting-IP") || request.headers.get("X-Forwarded-For") || "unknown";
    if (!checkRateLimit(clientIp, Date.now())) {
      return jsonResponse(429, { ok: false, error: "rate_limited" });
    }

    let payload;
    try {
      payload = await readRequestJson(request);
    } catch (e) {
      if (e && e.code === "payload_too_large") {
        return jsonResponse(413, { ok: false, error: "payload_too_large" });
      }
      return jsonResponse(400, { ok: false, error: (e && e.message) || "bad_request" });
    }

    const ticket = generateTicketId(new Date());
    const email = buildEmailMessage(ticket, payload);

    try {
      if (String(env.GAS_WEBHOOK_URL || "").trim()) {
        const backend = await deliverViaGas(env, email);
        return jsonResponse(200, { ok: true, ticket, backend });
      }
      if (String(env.RESEND_API_KEY || "").trim()) {
        const backend = await deliverViaResend(env, email);
        return jsonResponse(200, { ok: true, ticket, backend });
      }
      if (env.SEND_EMAIL) {
        const backend = await deliverViaCloudflareEmail(env, email);
        return jsonResponse(200, { ok: true, ticket, backend });
      }
      return jsonResponse(503, { ok: false, error: "backend_unconfigured" });
    } catch (e) {
      return jsonResponse(502, { ok: false, error: "delivery_failed" });
    }
  },
};

export const _internal = {
  RECIPIENT_EMAIL,
  MAX_BODY_BYTES,
  RATE_LIMIT_MAX,
  buildEmailMessage,
  resetRateLimitsForTest() {
    ipBuckets.clear();
  },
};
