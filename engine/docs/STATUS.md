# 项目状态

更新时间：2026-12-10

完整构建、集成测试与真机验收记录见根目录权威报告 [BUILD_AND_TEST_REPORT.md](../../docs/BUILD_AND_TEST_REPORT.md)。

## 当前发布

| 项目 | 状态 |
|---|---|
| 仓库 | [`haha2345/fallout2-handheld`](https://github.com/haha2345/fallout2-handheld)（统一单仓库，`engine/` 为引擎子目录） |
| 当前版本 | `v1.2.0`（`versionName=1.2.0`, `versionCode=10102000`；版本与 Tag 遵循 `vMAJOR.MINOR.PATCH`） |
| Release 产物 | `Fallout2-Handheld-HF162D-v1.2.0-arm64.apk` + `.sha256`（[GitHub Releases](https://github.com/haha2345/fallout2-handheld/releases)） |
| Android variant | `release`, `arm64-v8a` |
| 证书 SHA-256 | `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`（`CN=Fallout 2 Handheld`） |
| CI / 发布工作流 | 仓库根目录 `.github/workflows/ci.yml` 与 `.github/workflows/android-release.yml` |

## 已验证

- CMake 全量 `20` 项 C++ 单元测试（`ce_unit_tests`，新增 `quest_tracker_test` 与 `quest_tracker.{h,cc}`，含 `message_dbcs_test`、`lan_save_transfer_test` 与 5 项 CJK/语言测试）在 Linux ASan/UBSan 下 `20/20` 全部通过。
- `tests/script_serialization_test.py` 序列化回归测试（2,328 save/parse + 608 reader 用例）全部通过。
- `os/web` Python 单元测试（21 项：18 passed, 3 skipped，覆盖音频混音、帧率限制、开发服务器与触控中断）全部通过。
- JVM 兼容测试（`GameLanguageTestMain`、`UpdateReleaseCompatibilityTestMain`）与 Android Gradle `testDebugUnitTest`（94 passed, 1 skipped in `RealGamesTest`, 0 failed）全部通过。
- WSLg `ASan+UBSan` HF 1.6.2D 实景自动化回归 6 组闭环剧本（`handheld_skill_gamepad`、`handheld_quest_lifecycle`、`handheld_inv_barter_ergo`、`handheld_combat_undo_b`、`handheld_combat`、`handheld_controls`）全部 `exit=0` 且 0 ASan/UBSan 报错，并同步修复 `src/object.cc`（`objectsInit` / `_obj_offset_table_init`）大缓冲六角晶格渲染与触控命中初始化缺陷。
- 离线验收 `python -B tools/verify_release.py --require-sha256` 14 项全 `[PASS]`：APK Signature Scheme v2（`min-sdk 24`）与证书 SHA-256 指纹一致、ARM64 ELF64 `.so`（`v1.2.0` / `10102000`）校验通过、43/43 `assets/ce.dat` 完整、内置 `MiSans-Medium.ttf`/`MiSansLatin-*.ttf`（0 NotoSans 残留）、三语 733 条对齐 `ce.msg` 与 19 章攻略零缺字、`zz_hf162d_handheld_fix.dat` 74 条目与 7 个 GBK `.ini` 覆盖层全部通过。
- **Retroid Pocket 6（`Android 13` / `1920×1080`）`v1.2.0` 实体掌机真机复验完成**：确认内部存储 `ce.dat` 与 `MiSans-Medium.ttf` 正常挂载、`SLOT996` 读档无误；验证单级全宽控制中心与三档 HUD 预设、8 扇区单页 `LB` 系统轮盘（修复第 7 扇区标签截断为简洁本地化 `设定`）、手柄医疗/技能瞄准覆盖态与底部提示条、Pip-Boy 四态任务日志与置顶追踪（修复 `mui_pipboy.cc` `drawQuestCardsList` 星标触控热区被卡片吞没问题后，触控与十字键均确认可正常切换追踪）、背包三槽预设与底部常驻 `[锁定/废品/轮盘]` 栏、交易台双层宽按钮与手柄实时检视条；6 屏截图归档于 `docs/screenshots/v1.2.0/`，`logcat` 全程 0 崩溃、0 JNI 异常、0 `avc: denied`。
- Android 15 平板（`v1.1.1` 基线）全链路实测完成：HF 1.6.2D + 28 Mods 导入启动、MiSans 中文渲染、战斗辅助、局域网二维码传档及离线崩溃/诊断日志分享均已验证通过。

## 尚待真实设备继续验证

- 繁体中文（`cht`）压缩包在真实设备上的端到端导入与长流程回归。
- 跨城市多任务置顶追踪在局域网扫码传档后的多端长流程体验回归。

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
