# Android 发布流程

## 发布物

正式 Release 发布至 [`haha2345/fallout2-handheld`](https://github.com/haha2345/fallout2-handheld/releases)，包含：

```text
Fallout2-Handheld-HF162D-v<MAJOR.MINOR.PATCH>-arm64.apk
Fallout2-Handheld-HF162D-v<MAJOR.MINOR.PATCH>-arm64.apk.sha256
```

（例：`Fallout2-Handheld-HF162D-v1.1.0-arm64.apk` 及其 LF 换行 `.sha256` 校验文件。）

APK 使用持久化的 `CN=Fallout 2 Handheld` release key 签名，同时支持游戏配置中的 `chs`、`cht` 与 `english`。

## 版本和标签

版本与 Git 标签采用严格语义化版本（**每次发版统一递增 `PATCH`**，不使用 `-mobile.N-chs.N` 或 `-handheld.N` 后缀）：

```text
vMAJOR.MINOR.PATCH
```

例：

```text
v1.1.0
v1.1.1
```

- 仓库根目录 `VERSION` 与 `engine/VERSION` 必须完全一致，并与发布标签去掉前缀 `v` 后的版本相同。
- `engine/os/android/app/build.gradle` 仅接受严格 `MAJOR.MINOR.PATCH`，并按 `10000000 + MAJOR * 100000 + MINOR * 1000 + PATCH` 计算唯一递增的 `versionCode`（`1.1.0` → `10101000`），与 `UpdateRelease.java` 严格对齐。

## 签名 Secret

仓库 Actions Secrets（配置于 `haha2345/fallout2-handheld`）：

```text
ANDROID_RELEASE_KEYSTORE_FILE_BASE64
ANDROID_RELEASE_KEYSTORE_PROPERTIES_FILE_BASE64
```

Properties 格式：

```properties
storeFile=release.keystore
storePassword=...
keyAlias=...
keyPassword=...
```

本地密钥文件保存在 `engine/.android-signing/`（已被 Git 忽略）。密钥和密码必须另做加密离线备份；GitHub Secrets 一旦丢失，无法从 GitHub 取回原值。严禁在日志、文档或工单中输出密钥或密码内容。

当前正式发布证书 SHA-256 指纹（`CN=Fallout 2 Handheld`）：

```text
0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e
```

根目录 `.github/workflows/android-release.yml` 与本地 `tools/verify_release.py` 均强制固定校验该证书指纹，拒绝任何其他证书签名的 APK。

## 标准发布（GitHub Actions）

1. 确认 `main` 上已同步更新根 `VERSION` 与 `engine/VERSION`，且根目录 `.github/workflows/android-release.yml` 与 `.github/workflows/ci.yml` 通过。
2. 创建并推送严格 `vMAJOR.MINOR.PATCH` 标签：

   ```sh
   git tag -a v1.1.1 -m "Fallout 2 Handheld v1.1.1"
   git push origin refs/tags/v1.1.1
   ```

3. 等待仓库根目录 `.github/workflows/android-release.yml` 运行成功。
4. 核验 GitHub Release 不是 draft，且 `.apk` 与 `.apk.sha256` 两个附件均存在。

## 本地构建与离线验收

若本机已安装 JDK 17、Android SDK、NDK `27.3.13750724` 并配置好 `engine/.android-signing/`，可在仓库根目录执行：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_apk.ps1 -Variant Release -Abi arm64-v8a
python -B tools\verify_release.py --require-sha256
```

## workflow 修复后的补发

如果标签已经存在，但发布 workflow 本身在标签之后修复：

1. 把修复推到 `main`。
2. 打开 Actions → `Android APK Release`（`.github/workflows/android-release.yml`）→ `Run workflow`。
3. 分支选 `main`，输入已经存在的目标标签。
4. workflow 使用 `main` 上的发布脚本，并 checkout 标签中的源码。

不要只点旧运行的“Re-run”：旧运行会继续使用旧 workflow 定义。

## 必须通过的检查

发布流程必须完成：

- 校验标签与根 `VERSION`、`engine/VERSION` 一致。
- `engine/os/android` 下执行 `assembleRelease`（传入真实 release keystore properties，绝不静默回退 debug 签名）。
- `apksigner verify --min-sdk-version 24 --verbose --print-certs`。
- 证书 SHA-256 指纹严格等于 `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`。
- 生成 LF 换行的 `.apk.sha256` 校验文件（本地同时通过 `python -B tools/verify_release.py --require-sha256` 校验 `ce.msg`、MiSans 字库、攻略与 `zz_hf162d_handheld_fix.dat`）。
- 创建或更新 `haha2345/fallout2-handheld` GitHub Release 并上传两个附件。

## 发布后核验

至少核对：

```sh
curl -fsSL \
  https://api.github.com/repos/haha2345/fallout2-handheld/releases/tags/<tag> \
  | jq '{tag_name,draft,prerelease,assets:[.assets[]|{name,size,digest}]}'
```

APK 的 GitHub `digest` 必须与 `.sha256` 文件中的值一致。

## 安装和覆盖升级

- 旧测试 APK 若由临时 debug key 或其他签名密钥重签，必须先卸载一次。
- 卸载会清除该应用内部导入的游戏和存档；有需要先导出（可通过内置局域网二维码传档或系统导出备份）。
- 首次安装正式证书签名的 APK 后，后续使用同一证书且递增 `PATCH` 的 Release 可正常覆盖升级与 OTA 更新。

常见错误：

- `INSTALL_FAILED_UPDATE_INCOMPATIBLE`：设备上的旧包使用不同证书。
- `INSTALL_PARSE_FAILED_NO_CERTIFICATES`：APK 实际未正确签名。

> 注：本目录 `docs/release-notes/v1.3.0-mobile.13-chs.2.md` 为上游 `fallout2-ce-mobile-chs` 合并前的历史发布记录归档，不代表当前单仓库发布规范。
