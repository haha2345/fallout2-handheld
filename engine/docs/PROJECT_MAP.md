# 项目文件地图（`engine/`）

## 单仓库与本地目录边界

当前项目为单仓库 `haha2345/fallout2-handheld`，`engine/` 是引擎源码子目录：

| 路径 | 类型 | 规则 |
|---|---|---|
| `../tools/`、`../releases/handheld_overlay/`、`../docs/`、`../.github/` | 仓库根级工具、覆盖层、文档与 CI | 可以按任务修改并提交 |
| `src/`、`os/`、`files/`、`tests/`、`docs/` 等 | `engine/` 引擎源码 | 可以按任务修改并提交 |
| `.android-signing/` | 本地签名材料 | 已忽略，禁止提交或输出内容 |
| `out/`、`dist/`、`../audit_work/`、`../game_packages/`、`../releases/*.{apk,apk.sha256,dat,7z,zip,rar}` | 本地构建/审计产物与游戏包 | 已忽略；禁止提交 |
| `fallout2ce-dualscreen-chs/` | 外部独立 Git 仓库（若存在） | 已忽略；只在用户明确要求时切换进去修改 |

不要把双屏仓库的文件复制进单仓库，也不要把 `dist/` 或本地游戏包当作源码提交。

## 顶层文件（相对 `engine/`）

| 路径 | 职责 |
|---|---|
| `../VERSION` 与 `VERSION` | 统一语义版本号（严格 `MAJOR.MINOR.PATCH`，当前 `1.2.1`） |
| `../.github/workflows/ci.yml` | 仓库根 CI（C++ 21 项单测、序列化、Web Python、Android JVM 与工具检查） |
| `../.github/workflows/android-release.yml` | Android Release 构建、签名验签、证书指纹固定与 GitHub Release 发布 |
| `../.github/PULL_REQUEST_TEMPLATE.md` | 单仓库 PR 模板 |
| `AGENTS.md` | Agent 的工程约束、命令入口和当前发布规则 |
| `README.md` | 引擎说明（整仓完整指南见 `../README.md`） |
| `CONTRIBUTING.md` | 通用构建、格式化和 DAT/FRM 工具说明 |
| `CMakeLists.txt` | 桌面、Web、Android 与 21 项 `ce_unit_tests` 的 C++ 构建定义 |
| `CMakePresets.json` | 各平台 CMake preset |
| `files/` | 随程序打包的 `ce.dat` 资源（含 MiSans 字体与 19 章攻略），不属于玩家游戏原文件 |

## C++ 引擎

`src/` 是 Android 掌机与触控版的主要实现：

| 模块 | 代表文件 | 说明 |
|---|---|---|
| 启动和主循环 | `main.cc`, `game.cc` | 初始化、语言、字号和游戏循环 |
| 手柄与触控输入 | `gamepad_input.{h,cc}`, `touch.cc`, `touch_controls.cc`, `input.cc` | `SDL_GameController` + KeyCode 双通道手柄、震动、改键与触控手势 |
| 触控 HUD 与工业风皮肤 | `touch_hud.{h,cc}`, `hud_layout.{h,cc}`, `mui_skin.{h,cc}`, `mui_radial.{h,cc}`, `mui_focus.{h,cc}` | 5.5" 掌机 HUD、双轮盘、1998 废土拟物皮肤与焦点导航 |
| 移动 UI | `mui_*.cc` | 对话、交易、三栏背包、角色、Pip-Boy（四态任务日志与攻略阅读器）、地图、存读档、单级全宽控制中心等 |
| 战斗与探索增强 | `combat_tactics.{h,cc}`, `combat_tactics_logic.{h,cc}`, `quest_tracker.{h,cc}`, `exploration_ux.{h,cc}`, `exploration_ux_policy.{h,cc}`, `autosave_ring.{h,cc}` | 走近攻击预演、`B` 键纯移动撤销、自动战斗、实时任务日志与置顶追踪、保底锁定/废品/装备预设与 5 槽自动滚存 |
| 无线传档与离线诊断 | `lan_save_transfer.{h,cc}`, `error_report.{h,cc}` | 局域网二维码 HTTP 传档与异步信号安全崩溃黑盒日志 |
| CJK | `game_charset.cc`, `cjk_charset.cc` | GBK、Big5、UTF-8 解码、DBCS 边界安全与 Kinsoku 换行 |
| CJK 字体 | `chs_font_manager.cc`, `cjk_font_pack.cc` | 外部字体包、内置 `MiSans-Medium.ttf` / `MiSansLatin-*.ttf` 回退与分页动态图集 |
| 游戏语言 | `game_language.cc` | `TEXT` 目录别名与配置语言归一化 |
| 导入 | `import_archive.cc`, `import_archive_jni.cc` | ZIP/7z/RAR/TAR 扫描、流式解压防护与安装计划 |
| 存档 | `save_*.cc`, `loadsave.cc` | 存档目录、兼容性、事务和 UI 数据 |
| sfall | `sfall_*.cc` | CE 内置的 sfall 兼容实现 |

## Android

`os/android/app/src/main/java/com/alexbatalov/fallout2ce/` 是 launcher：

| 文件 | 职责 |
|---|---|
| `MainActivity.java` | 启动原生游戏，传递游戏目录和启动参数 |
| `GamesActivity.java`, `Games.java` | 游戏列表和当前游戏选择 |
| `ImportActivity.java`, `GameImport.java`, `NativeArchive.java` | 游戏/Mod/存档导入 |
| `GameLanguage.java` | 读取 `fallout2.cfg`、识别中文别名和 `TEXT` 目录 |
| `AppLanguage.java`, `UiFont.java` | 将游戏语言与内置 `MiSans` 字体应用到原生 Android 页面 |
| `UpdateManager.java`, `UpdateRelease.java` | `haha2345/fallout2-handheld` GitHub Release 更新、摘要和签名校验 |
| `GameSaves.java`, `SaveComposition.java` | 存档导入/导出与预览 |
| `CrashLog.java`, `LogFileProvider.java` | Java 崩溃/卡死捕获与只读诊断日志分享 |

Android 构建资产：

- `files/ce.dat/` 在构建时打包为 APK 内部 `ce.dat`。
- `src/main/res/values*/` 提供 launcher 字符串与界面资源。
- `src/main/java/org/libsdl/app/` 是固定 SDL 版本的 Java 绑定。
- `app/build.gradle` 定义 `debug`、`release`、`phone` 三种构建类型、严格 `MAJOR.MINOR.PATCH` 版本与签名规则。

## Web

`os/web/` 是独立的 WASM/Asyncify 客户端：

- `build.py`：构建并打包 `out/web/dist/`。
- `serve.py`：本机开发服务器，支持可选游戏目录和 LAN 测试。
- `package.py`：验证资源、哈希、大小和禁止文件。
- `storage*.md`, `save-storage.md`：浏览器存储与存档格式。
- `test_*.mjs`, `test_*.py`：浏览器、服务和打包测试。

详细说明见 [../os/web/README.md](../os/web/README.md)。

## 资源与工具

- `extras/chs/font.ini`：可选外部中文字体配置示例。
- `tools/ce_import_tool.cc`：命令行导入检查工具。
- `tools/dat_tool.cc`：创建、列出和解包 DAT。
- `tools/ce_frm2png.cc`：FRM 与 PNG 转换。
- `sfall_testing/`：脚本兼容性测试资源。
- `third_party/`：固定版本的第三方依赖和许可证来源。

## 测试

| 路径 | 验证内容 |
|---|---|
| `CMake target: ce_unit_tests`（21 项） | `save_catalog_test`、`sound_tempo_test`、`file_tree_test`、`platform_compat_test`、`dfile_test`、`mui_screen_plan_test`、`autosave_ring_test`、`gamepad_math_test`、`combat_tactics_logic_test`、`crash_archive_policy_test`、`exploration_ux_policy_test`、`sfall_global_vars_test`、`message_dbcs_test`、`quest_tracker_test`、`lan_save_transfer_test`、`p0_regressions_test` 及以下 5 项 CJK/语言测试 |
| `tests/quest_tracker_test.cc` | 任务日志基线静默、GVAR 跃迁通知、最多 3 条置顶排序与 `handheld_meta.ini` 序列化 |
| `tests/cjk_charset_test.cc` | GBK/Big5/UTF-8 编解码和越界安全 |
| `tests/cjk_font_coverage_test.cc` | 简繁 `ce.msg` 与内置攻略在 `MiSans-Medium.ttf` 中 100% 零缺字 |
| `tests/chinese_ui_localization_test.cc` | 默认“是/否”按钮使用游戏中文翻译 |
| `tests/cjk_font_pack_test.cc` | 外部 `font.ini` 失败后回退内置 `MiSans` 字体 |
| `tests/game_language_test.cc` | C++ 语言别名、下划线 locale 和双中文目录选择 |
| `tests/script_serialization_test.py` | sfall 脚本序列化与读取回归 |
| `tests/android/GameLanguageTestMain.java` | Android 配置读取、目录和别名 |
| `tests/android/UpdateReleaseCompatibilityTestMain.java` | 严格 `vMAJOR.MINOR.PATCH` 标签和版本比较 |
| `os/web/test_*.mjs`, `os/web/test_*.py` | Web 存储、服务、音频混音、帧率、触控中断与打包 |

## 生成物

以下路径不应作为源码提交：

```text
out/
build/
os/android/app/build/
os/android/app/.cxx/
dist/
.android-signing/
../audit_work/
../game_packages/
../releases/*.apk
../releases/*.apk.sha256
../releases/*.dat
```

`dist/` 与本地 `../releases/*.apk` 只是本地构建副本。正式交付以 `haha2345/fallout2-handheld` GitHub Release 和 `.sha256` 附件为准。
