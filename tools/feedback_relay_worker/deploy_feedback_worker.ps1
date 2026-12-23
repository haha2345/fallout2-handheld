param(
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $scriptDir
try {
    Write-Host "==> Checking worker.js syntax..."
    node --check "worker.js"
    if ($LASTEXITCODE -ne 0) {
        throw "worker.js syntax check failed"
    }

    if ($DryRun) {
        Write-Host "==> DryRun complete. Ready to deploy with: npx wrangler deploy"
        exit 0
    }

    Write-Host "==> Deploying Cloudflare Worker (free tier)..."
    npx wrangler deploy
    if ($LASTEXITCODE -ne 0) {
        throw "wrangler deploy failed"
    }

    Write-Host ""
    Write-Host "Next step:"
    Write-Host "  1. Configure ONE free delivery secret (never commit secrets):"
    Write-Host "       npx wrangler secret put GAS_WEBHOOK_URL    # Google Apps Script -> Gmail"
    Write-Host "     OR:"
    Write-Host "       npx wrangler secret put RESEND_API_KEY     # Resend Free 3,000/mo"
    Write-Host "  2. Put your deployed https://<worker>.workers.dev/v1/feedback URL into:"
    Write-Host "       releases/feedback_endpoints.json"
    Write-Host "     and commit/push to main so all APKs pick it up via jsDelivr without rebuilding."
} finally {
    Pop-Location
}
