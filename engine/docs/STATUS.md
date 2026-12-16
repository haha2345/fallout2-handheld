# 项目状态

更新时间：2026-12-15

完整构建、集成测试与真机验收记录见根目录权威报告 [BUILD_AND_TEST_REPORT.md](../../docs/BUILD_AND_TEST_REPORT.md)。

## 当前发布

| 项目 | 状态 |
|---|---|
| 仓库 | [`haha2345/fallout2-handheld`](https://github.com/haha2345/fallout2-handheld)（统一单仓库，`engine/` 为引擎子目录） |
| 当前版本 | `v1.3.0`（`versionName=1.3.0`, `versionCode=10103000`；版本与 Tag 遵循 `vMAJOR.MINOR.PATCH`） |
| Release 产物 | `Fallout2-Handheld-HF162D-v1.3.0-arm64.apk` + `.sha256`（[GitHub Releases](https://github.com/haha2345/fallout2-handheld/releases)） |
| Android variant | `release`, `arm64-v8a` |
| 证书 SHA-256 | `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`（`CN=Fallout 2 Handheld`） |
| CI / 发布工作流 | 仓库根目录 `.github/workflows/ci.yml` 与 `.github/workflows/android-release.yml` |

## 已验证

- CMake 全量 `22` 项 C++ 单元测试（`ce_unit_tests`，在 `v1.2.1` 21 项基础上新增 `cheat_controller_test`，并扩展 `mui_screen_plan_test`、`quest_tracker_test` 与 `message_dbcs_test`）在 Linux ASan/UBSan 下 `22/22` 全部通过。
- `tests/script_serialization_test.py` 序列化回归测试（2,328 save/parse + 608 reader 用例）全部通过。
- `os/web` Python 单元测试（21 项：18 passed, 3 skipped，覆盖音频混音、帧率限制、开发服务器与触控中断）全部通过。
- JVM 兼容测试（`GameLanguageTestMain`、`UpdateReleaseCompatibilityTestMain`）与 Android Gradle `testDebugUnitTest`（94 passed, 1 skipped in `RealGamesTest`, 0 failed）全部通过。
- **Android 15（`emulator-5554`, `x86_64`, `zh-Hans-CN`）真机模拟全链路实测**：完整导入官方 `3.05 GB` Zip64 整合包（`8,971` 条目、解压 `3.4 GB`、导入完成删包提示、`B` 键直接进游戏），并在 `1080×2400 @ 420dpi`、`1440×960 @ 400dpi`、`960×720 @ 320dpi` 与 `640×480 @ 240dpi` 下实测 Pip-Boy CRT 三主题、缩放预设、控制中心金手指、存档覆盖二次确认及 4:3/3:2 紧凑双栏与 HUD 防重叠，`logcat` 零崩溃/ANR。
- WSLg `ASan+UBSan` HF 1.6.2D 实景自动化回归覆盖 6 套 `v1.3.0` 新增剧本（`handheld_v130_16x9`、`handheld_v130_4x3_inv`、`handheld_v130_3x2_barter`、`handheld_v130_functional_e2e`、`handheld_v130_4x3_e2e`、`handheld_v130_cfg_mig`）及既有剧本均 `exit=0` 且 0 ASan/UBSan 报错；`v1.3.0` 6 屏截图归档于 `docs/screenshots/v1.3.0/`。
- 离线验收 `python -B tools/verify_release.py --require-sha256` 14 项全 `[PASS]`：APK Signature Scheme v2（`min-sdk 24`）与证书 SHA-256 指纹一致、ARM64 ELF64 `.so`（`v1.3.0` / `10103000`）校验通过、43/43 `assets/ce.dat` 完整、内置 `MiSans-Medium.ttf`/`MiSansLatin-*.ttf`（0 NotoSans 残留）、三语 797 条对齐 `ce.msg` 与 19 章攻略零缺字、`zz_hf162d_handheld_fix.dat` 74 条目与 7 个 GBK `.ini` 覆盖层全部通过。
- **历史真机基线（`v1.2.0` / `v1.1.1`）**：`v1.2.0` 曾于 Retroid Pocket 6（`Android 13` / `1920×1080`）完成实机全功能复验；`v1.1.1` 曾于 Android 15 平板完成全链路实测（`v1.3.0` 暂待 ARM64 实体掌机真机上手复测）。

## 尚待真实设备继续验证

- **RP4 Pro** 双通道手柄退回主菜单防穿透保护的真机长期手感与硬件回弹复验（本地虚拟手柄仿真已通过）。
- **骁龙 8 Elite** 旗舰与 **拯救者 Y700** 等 3K 高分高刷平板的 `opengles2` + 3K `SHARP` FBO 限幅 + `SDL_GetPerformanceCounter()` 分段限帧实机帧率与温控表现（本地软件渲染 `2560×1600` 仿真已通过）。
- 繁体中文（`cht`）压缩包在真实设备上的端到端导入与跨城多端传档长流程体验回归。

## 真机失败时所需证据

见 [android-cjk-diagnosis.md](android-cjk-diagnosis.md)，最少包括：

1. 失败发生在导入、首次启动、菜单还是读档。
2. 失败步骤的截图或短视频。
3. 设备型号、Android 版本和 CPU ABI。
4. 通过 **设定 → 关于 → 分享诊断日志** 导出的 `diagnostic_*.log`（或 `/sdcard/Android/media/io.github.imbaner.fallout2ce/logs/` 下日志）。
5. 安装目录顶层与 `TEXT`/`Text` 结构、`fallout2.cfg` 中 `[system] language` 准确值。
6. 若连接电脑，干净复现后的 `adb logcat -d -v threadtime`。

## 本地维护边界

- `dist/`、`out/`、`../audit_work/`、`../game_packages/` 与本地 `../releases/*.{apk,apk.sha256,dat}` 为本地可清理产物，严禁提交；正式交付以 GitHub Release 为准。
- `fallout2ce-dualscreen-chs/`（如本地存在）是独立仓库，不在本仓库提交。
- `engine/.android-signing/` 是 Git 忽略的签名材料，必须离线备份且严禁读取打印或提交。
- 本机没有 Docker 时不能运行 `fix_formatting.sh --check`；该事实不应被隐藏。
