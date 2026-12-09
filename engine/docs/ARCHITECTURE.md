# 架构说明

## 总体结构

程序由四层组成：

1. **C++ 游戏引擎**：战役、战斗、脚本、地图、存档和原版资源读取。
2. **触控与移动 UI**：把手势转换为游戏命令，并用 `mui_*` 界面替代传统窗口。
3. **平台外壳**：Android launcher、Web launcher、桌面和 iOS 入口。
4. **发行层**：将 `ce.dat`、原生库和平台资源打包为 APK/WASM/桌面程序。

玩家游戏数据从不打包进 Release。程序只携带自己的 `ce.dat` 和许可证资源。

## Android 启动链

```text
Android launcher
  -> Games 选择游戏目录
  -> GameLanguage 读取 fallout2.cfg 与 TEXT 目录
  -> AppLanguage 设置 launcher locale
  -> MainActivity 启动 native activity
  -> libfallout2-ce.so
  -> gameLanguageInit / chsFontsInit / gameCharsetInit
  -> 游戏主循环
```

关键约束：

- Java 的 `GameLanguage` 与 C++ 的 `game_language.cc` 必须对别名保持同样理解。
- 配置语言存在时优先保留实际存在的 `TEXT` 目录拼写。
- 配置文件缺失时不强制英文，保留设备语言供 launcher 使用。
- `ImportActivity`、`GamesActivity`、`MainActivity` 都通过
  `attachBaseContext(AppLanguage.wrap(...))` 应用游戏语言。

## 游戏导入

`GameImport`/`NativeArchive` 扫描目录或压缩包，识别游戏根目录、语言和 Mod，
再通过 `import_archive` 复制文件。导入逻辑必须避免：

- 把压缩包中的父目录层级误算为游戏根目录；
- 覆盖玩家存档；
- 将不存在的语言目录写入配置；
- 在扫描阶段抛出的异常直接导致 Activity 闪退。

已测试的样例：

- 简体包：`[system] language=chs`，`data/Text/CHS`。
- 繁体包：`[system] language=cht`，`master.dat` 内为 `TEXT\CHT`。

这些只证明导入计划和文件识别，不证明手机运行没有原生崩溃。

## CJK 文本链

```text
fallout2.cfg / TEXT 目录
  -> gameLanguage
  -> GBK、Big5/CP950 或 UTF-8
  -> gameCharsetDecode
  -> CJK 字体包
  -> 移动 UI / 对话 / 消息 / 存档名称
```

- 简体中文通常使用 GBK。
- 繁体中文通常使用 Big5/CP950。
- 外部 `font.ini` 可以声明 UTF-8，但配置或字体无效时必须回退到内置
  `MiSans-Medium.ttf`。
- 两字节字符不能被按单字节拆行；断行必须保留完整字符。

主要文件：

- `src/cjk_charset.cc`, `src/cjk_charset.h`
- `src/chs_font_manager.cc`, `src/chs_font_manager.h`
- `src/cjk_font_pack.cc`, `src/cjk_font_pack.h`
- `src/game_language.cc`, `src/game_charset.cc`

## 手柄与触控 UI

`gamepad_input` 融合 `SDL_GameController` 与 Android KeyCode 双通道输入并自动与触控热切换；`touch_controls` 接收原始手势，地图操作直接进入 `player_commands`，不再经过“触控伪造鼠标再点击”的旧路径。移动 UI 由 `mui_*` 与 `mui_focus` 管理，固定 HUD 由 `touch_hud.cc` 管理。详细演进见 [touch-architecture.md](touch-architecture.md)。

## 更新链

Android 更新只允许来自单仓库 `haha2345/fallout2-handheld`：

```text
GitHub Releases (haha2345/fallout2-handheld)
  -> UpdateRelease 解析严格 vMAJOR.MINOR.PATCH 标签
  -> 校验仓库、标签、资产名 (Fallout2-Handheld-HF162D-v<ver>-arm64.apk)、大小和 SHA-256
  -> 下载 APK
  -> 校验摘要、包名、版本和签名证书
  -> 交给 Android PackageInstaller
```

签名证书变化会阻止自动安装，这是预期安全行为。正式版本必须持续使用同一个专用 release key（`CN=Fallout 2 Handheld`，证书 SHA-256 `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`）。

## 平台构建

- `CMakeLists.txt`：桌面、Android native、iOS、Web 与 19 项 `ce_unit_tests` 共用。
- `os/android/app/build.gradle`：Gradle variant、ABI、签名和 `ce.dat` 资产（本地可通过仓库根目录 `tools/build_apk.ps1` 构建，CI 通过根目录 `.github/workflows/android-release.yml` 发布）。
- `os/web/build.py`：Emscripten 4.0.4、WASM32/Asyncify 和静态包。

## 非目标

- 不把原版 Fallout 2 数据加入仓库或 APK。
- 不保证所有 Mod 自定义窗口都与触控 UI 兼容。
- 不以 CI 成功替代真实手机的中文显示、导入、音频和安装验证。
