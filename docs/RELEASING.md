# Android 发布流程

## 发布物

正式 Release 包含：

```text
Fallout2-Mobile-chs-cht-arm64.apk
Fallout2-Mobile-chs-cht-arm64.apk.sha256
```

APK 使用当前单屏专用 release key 签名。文件名中的 `cht` 是历史资产名，
APK 同时支持游戏配置中的 `chs` 和 `cht`。

## 版本和标签

版本格式：

```text
vX.Y.Z-mobile.N-chs.N
```

例：

```text
v1.3.0-mobile.13-chs.2
```

- `mobile.N` 对应 `os/android/app/build.gradle` 的 `mobileBuild`。
- `-chs.N` 只区分中文发布修订，不改变 Android versionCode。
- 发布说明必须存在：`docs/release-notes/<tag>.md`。

## 签名 Secret

仓库 Actions Secrets：

```text
ANDROID_RELEASE_KEYSTORE_FILE_BASE64
ANDROID_RELEASE_KEYSTORE_PROPERTIES_FILE_BASE64
```

Properties 格式：

```properties
storeFile=release.keystore
storePassword=...
keyAlias=fallout2ce-mobile
keyPassword=...
```

密钥文件保存在本机 `.android-signing/`，该目录被 Git 忽略。密钥和密码必须
另做加密离线备份；GitHub Secrets 一旦丢失，无法从 GitHub 取回原值。

当前证书 SHA-256：

```text
0A:14:0D:6B:39:0F:FF:5A:31:A0:3D:AF:D8:F5:A3:81:AB:83:A1:EA:C0:E9:AF:33:32:76:29:85:88:37:CC:43
```

发布 workflow 会拒绝其他证书身份的 APK。

## 标准发布

1. 确认 `main` 上包含要发布的源码和 `.github/workflows/android-release.yml`。
2. 确认 `docs/release-notes/<tag>.md` 存在。
3. 创建并推送与版本规则匹配的标签：

   ```sh
   git tag -a vX.Y.Z-mobile.N-chs.N -m "F2 Touch vX.Y.Z-mobile.N-chs.N"
   git push git@github.com:cloudxox/fallout2-ce-mobile-chs.git \
     refs/tags/vX.Y.Z-mobile.N-chs.N
   ```

4. 等待 GitHub Actions 的 `Android APK Release` 成功。
5. 核验 Release 不是 draft，且 APK 与 `.sha256` 都存在。

## workflow 修复后的补发

如果标签已经存在，但发布 workflow 本身在标签之后修复：

1. 把修复推到 `main`。
2. 打开 Actions → `Android APK Release` → `Run workflow`。
3. 分支选 `main`，输入已经存在的目标标签。
4. workflow 使用 `main` 上的发布脚本，并 checkout 标签中的源码。

不要只点旧运行的“Re-run”：旧运行会继续使用旧 workflow 定义。

## 必须通过的检查

发布 workflow 必须完成：

- CJK 回归测试。
- Java/JVM 兼容测试。
- Android `testDebugUnitTest`。
- `assembleRelease -PnativeBuildType=Release -PabiFilters=arm64-v8a`。
- `apksigner verify --min-sdk-version 24 --verbose --print-certs`。
- 证书指纹等于 `0a140d6b390fff5a31a03dafd8f5a381ab83a1eac0e9af33327629858837cc43`。
- 生成 APK 的 SHA-256 文件。
- 创建或更新 GitHub Release 并上传两个附件。

## 发布后核验

至少核对：

```sh
curl -fsSL \
  https://api.github.com/repos/cloudxox/fallout2-ce-mobile-chs/releases/tags/<tag> \
  | jq '{tag_name,draft,prerelease,assets:[.assets[]|{name,size,digest}]}'
```

APK 的 GitHub `digest` 必须与 `.sha256` 文件中的值一致。

## 安装和覆盖升级

- 旧测试 APK 若被 MT 管理器或临时 debug key 重签，必须先卸载一次。
- 卸载会清除该应用内部导入的游戏和存档；有需要先导出。
- 首次安装当前正式 APK 后，后续使用同一证书的 Release 可正常覆盖升级。

常见错误：

- `INSTALL_FAILED_UPDATE_INCOMPATIBLE`：设备上的旧包使用不同证书。
- `INSTALL_PARSE_FAILED_NO_CERTIFICATES`：APK 实际未正确签名。

设备安装结果属于最终实机验证，不能仅凭 `apksigner verify` 宣称中文问题已解决。
