# 项目状态

更新时间：2026-12-02

## 当前发布

| 项目 | 状态 |
|---|---|
| Release | [`v1.3.0-mobile.13-chs.2`](https://github.com/cloudxox/fallout2-ce-mobile-chs/releases/tag/v1.3.0-mobile.13-chs.2) |
| Android variant | `release`, arm64-v8a |
| versionName | `1.3.0-mobile.13` |
| APK SHA-256 | `61d3a04fb28c62fa6884d4ddd057d7f1144381efc6da2a3b6445d996c5991cb3` |
| 证书 SHA-256 | `0A:14:0D:6B:39:0F:FF:5A:31:A0:3D:AF:D8:F5:A3:81:AB:83:A1:EA:C0:E9:AF:33:32:76:29:85:88:37:CC:43` |

发布运行：
[46902202260](https://github.com/cloudxox/fallout2-ce-mobile-chs/actions/runs/46902202260)

## 已验证

- C++ CJK 编码、字体覆盖、字体包回退和游戏语言测试通过。
- JVM 语言/更新兼容测试在 CI 通过。
- Android `testDebugUnitTest` 在 CI 通过。
- arm64 `assembleRelease` 在 CI 通过。
- `apksigner verify` 通过，签名方案为 APK Signature Scheme v2。
- APK 证书指纹与发布 workflow 的固定指纹一致。
- Release 已发布，APK 与 `.sha256` 附件均存在。
- 提供的简体归档识别为 `chs`，`data/Text/CHS`。
- 提供的繁体归档识别为 `cht`，`master.dat` 内包含 `TEXT\CHT`。
- 导入计划：简体 16,542 个文件，繁体 69 个文件。

## 尚待真实设备确认

CI 和本地测试不能证明以下项目：

- 简体中文在实际手机上是否完全无问号、无乱码。
- 繁体中文导入后是否不再闪退。
- 所有原生 Activity 是否都随游戏语言显示简体或繁体。
- 新签名 APK 在用户手机上是否可直接安装并覆盖后续同签名版本。
- 音频、触控帧率、设备字形和厂商 ROM 特例。

在用户完成手机测试前，本状态页不会把这些问题标记为“已解决”。

## 真机失败时所需证据

见 [android-cjk-diagnosis.md](android-cjk-diagnosis.md)，最少包括：

1. 失败发生在导入、首次启动、菜单还是读档。
2. 失败步骤的截图或短视频。
3. 设备型号、Android 版本和 CPU ABI。
4. 安装目录顶层与 `TEXT`/`Text` 结构。
5. `fallout2.cfg` 中 `[system] language` 的准确值。
6. 干净复现后的 `adb logcat -d -v threadtime`。

## 本地维护边界

- `dist/` 是可清理的本地 APK 副本；正式交付以 GitHub Release 为准。
- `fallout2ce-dualscreen-chs/` 是独立仓库，不在本仓库提交。
- `.android-signing/` 是 Git 忽略的签名材料，必须离线备份。
- 本机没有 Docker 时不能运行 `fix_formatting.sh --check`；该事实不应被隐藏。
