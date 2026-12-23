# 免费反馈转发端部署指南（3 分钟零成本直达 `woden3702@gmail.com`）

本目录提供 **100% 免费（$0/月）** 的 Cloudflare Worker 服务端转发器，配合客户端 `FeedbackManager` 实现玩家在游戏内 **一键直发诊断日志到 `woden3702@gmail.com`**，国内无需自建服务器、无需购买域名、无需信用卡。

## 安全保障
- 收件邮箱在服务端 **硬编码锁定** 为 `woden3702@gmail.com`，完全忽略请求体中的收件人字段，无法被滥用为垃圾邮件中继。
- 单 IP 限流（每 10 分钟最多 5 条）。
- 支持 GZIP 解压，严格限制解压后体积 `<= 256 KB`（超限返回 `413`）。
- 校验 `X-F2-App: fallout2-handheld` 请求头（可选 `APP_SHARED_KEY` 二次校验）。

## 一、部署 Worker（免费）
```powershell
cd tools/feedback_relay_worker
.\deploy_feedback_worker.ps1
```
部署后会得到类似 `https://fallout2-handheld-feedback.<你的子域>.workers.dev` 的地址。
访问 `https://.../health` 返回 `{"ok":true,"recipient":"woden3702@gmail.com"}` 即部署成功。

## 二、任选一种 100% 免费发信后端（三选一）

### 方案 1（推荐 · 零域名零第三方注册）：Google Apps Script → Gmail
1. 用 `woden3702@gmail.com` 打开 https://script.google.com/ 新建项目。
2. 粘贴同目录的 `google_apps_script_fallback.gs`。
3. 点「部署」→「新建部署」→ 类型选「Web 应用」→ 执行身份「我」→ 谁可以访问「任何人」。
4. 复制生成的 `https://script.google.com/macros/s/.../exec` URL，执行：
   ```powershell
   npx wrangler secret put GAS_WEBHOOK_URL
   ```

### 方案 2（零域名 · 免费 3,000 封/月）：Resend Free Tier
1. 免费注册 https://resend.com/（无需信用卡，默认可用 `onboarding@resend.dev` 发往自己邮箱）。
2. 创建 API Key 后执行：
   ```powershell
   npx wrangler secret put RESEND_API_KEY
   ```

### 方案 3（Cloudflare 原生 Email Routing）：
1. 在 Cloudflare 控制台启用 Email Routing 并验证 `woden3702@gmail.com`。
2. 取消 `wrangler.toml` 中 `[[send_email]]` 的注释并重新部署。

## 三、热更新到所有已安装 APK（无需重新打包）
当前已上线双路免费转发端点（国内玩家默认直连 Cloudflare Pages 镜像，无需代理；Workers 作为备用）：
- 主端点（国内无代理直连）：`https://fallout2-handheld-feedback.pages.dev/v1/feedback`
- 备用端点：`https://fallout2-handheld-feedback.bracelet-atelier.workers.dev/v1/feedback`

如需更换或新增地址，写入仓库根目录的 `releases/feedback_endpoints.json`：
```json
{
  "version": 1,
  "recipient": "woden3702@gmail.com",
  "endpoints": [
    "https://fallout2-handheld-feedback.pages.dev/v1/feedback",
    "https://fallout2-handheld-feedback.bracelet-atelier.workers.dev/v1/feedback"
  ]
}
```
提交并推送到 `main` 后，国内所有已安装的 APK 会通过多路 jsDelivr CDN 自动拉取到最新转发地址，离线队列里暂存的玩家报告也会在下次联网启动时自动补发。
