# 项目文件地图

## 仓库与本地目录边界

当前工作目录是一个 Git 仓库，同时包含两个明确保留的本地边界：

| 路径 | 类型 | 规则 |
|---|---|---|
| `src/`、`os/`、`tests/`、`docs/` 等 | 当前仓库源码 | 可以按任务修改并提交 |
| `.android-signing/` | 本地签名材料 | 已忽略，禁止提交或输出内容 |
| `dist/` | 可重新生成的 APK/校验文件 | 已忽略；发布核验后可以清理，禁止提交 |
| `fallout2ce-dualscreen-chs/` | 独立 Git 仓库 | 已从根仓库忽略；只在用户明确要求时切换进去修改 |

不要把双屏仓库的文件复制进单屏仓库，也不要把 `dist/` 当作源码输入。

## 顶层文件

| 路径 | 职责 |
|---|---|
| `AGENTS.md` | Codex/Agent 的工程约束、命令入口和当前发布规则 |
| `README.md` | 面向玩家与开发者的产品说明 |
| `CONTRIBUTING.md` | 通用构建、格式化和 DAT/FRM 工具说明 |
| `CMakeLists.txt` | 桌面、Web 和 Android 共用的 C++ 构建定义 |
| `CMakePresets.json` | 各平台 CMake preset |
| `.github/workflows/` | CI、Web、iOS、Android 和 Release 自动化 |
| `files/` | 随程序打包的资源，不属于玩家游戏原文件 |

## C++ 引擎

`src/` 是单屏触控版的主要实现：

| 模块 | 代表文件 | 说明 |
|---|---|---|
| 启动和主循环 | `main.cc`, `game.cc` | 初始化、语言、字号和游戏循环 |
| 触控输入 | `touch.cc`, `touch_controls.cc`, `input.cc` | 手势识别、触控原生命令和手势过期处理 |
| 触控 HUD | `touch_hud.cc`, `hud_layout.cc` | 边缘 HUD、AP、战斗和消息区 |
| 移动 UI | `mui_*.cc` | 对话框、库存、角色、Pip-Boy、地图、存档等 |
| CJK | `game_charset.cc`, `cjk_charset.cc` | GBK、Big5、UTF-8 解码和换行 |
| CJK 字体 | `chs_font_manager.cc`, `cjk_font_pack.cc` | 外部字体包、内置 Noto 回退和字形绘制 |
| 游戏语言 | `game_language.cc` | `TEXT` 目录别名与配置语言归一化 |
| 导入 | `import_archive.cc`, `import_archive_jni.cc` | ZIP/7z/RAR/TAR 扫描和安装计划 |
| 存档 | `save_*.cc` | 存档目录、兼容性、事务和 UI 数据 |
| sfall | `sfall_*.cc` | CE 内置的 sfall 兼容实现 |

## Android

`os/android/app/src/main/java/com/alexbatalov/fallout2ce/` 是 launcher：

| 文件 | 职责 |
|---|---|
| `MainActivity.java` | 启动原生游戏，传递游戏目录和启动参数 |
| `GamesActivity.java`, `Games.java` | 游戏列表和当前游戏选择 |
| `ImportActivity.java`, `GameImport.java`, `NativeArchive.java` | 游戏/Mod/存档导入 |
| `GameLanguage.java` | 读取 `fallout2.cfg`、识别中文别名和 `TEXT` 目录 |
| `AppLanguage.java`, `UiFont.java` | 将游戏语言应用到原生 Android 页面 |
| `UpdateManager.java`, `UpdateRelease.java` | GitHub Release 更新、摘要和签名校验 |
| `GameSaves.java`, `SaveComposition.java` | 存档导入/导出 |

Android 构建资产：

- `files/ce.dat/` 在构建时打包为 APK 内部 `ce.dat`。
- `src/main/res/values*/` 提供 launcher 字符串与界面资源。
- `src/main/java/org/libsdl/app/` 是固定 SDL 版本的 Java 绑定。
- `app/build.gradle` 定义 `debug`、`release`、`phone` 三种构建类型和签名规则。

## Web

`os/web/` 是独立的 WASM/Asyncify 客户端：

- `build.py`：构建并打包 `out/web/dist/`。
- `serve.py`：本机开发服务器，支持可选游戏目录和 LAN 测试。
- `package.py`：验证资源、哈希、大小和禁止文件。
- `storage*.md`, `save-storage.md`：浏览器存储与存档格式。
- `test_*.mjs`, `test_*.py`：浏览器、服务和打包测试。

详细说明见 [../os/web/README.md](../os/web/README.md)。

## 资源与工具

- `extras/chs/font.ini`：可选外部中文字体配置。
- `tools/ce_import_tool.cc`：命令行导入检查工具。
- `tools/dat_tool.cc`：创建、列出和解包 DAT。
- `tools/ce_frm2png.cc`：FRM 与 PNG 转换。
- `sfall_testing/`：脚本兼容性测试资源。
- `third_party/`：固定版本的第三方依赖和许可证来源。

## 测试

| 路径 | 验证内容 |
|---|---|
| `tests/cjk_charset_test.cc` | GBK/Big5 编解码和越界安全 |
| `tests/cjk_font_coverage_test.cc` | 中文 UI 文本在对应 Noto 字体中有字形 |
| `tests/chinese_ui_localization_test.cc` | 默认“是/否”按钮使用游戏中文翻译 |
| `tests/cjk_font_pack_test.cc` | 外部 font.ini 失败后回退内置字体 |
| `tests/game_language_test.cc` | C++ 语言别名和目录选择 |
| `tests/android/GameLanguageTestMain.java` | Android 配置读取、目录和别名 |
| `tests/android/UpdateReleaseCompatibilityTestMain.java` | `-chs.N` 标签和版本比较 |
| `os/web/test_*.mjs`, `os/web/test_*.py` | Web 存储、服务、打包和运行时 |

## 生成物

以下路径不应作为源码提交：

```text
out/
build/
os/android/app/build/
os/android/app/.cxx/
dist/
.android-signing/
```

`dist/` 只是本地便利副本。正式交付以 GitHub Release 和 `.sha256` 附件为准，
因此已经发布并核验的 `dist/` 内容可以清理。
