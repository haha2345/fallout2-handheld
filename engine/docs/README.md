# 引擎项目文档（`engine/docs/`）

本目录是单仓库 [`haha2345/fallout2-handheld`](https://github.com/haha2345/fallout2-handheld)（Fallout 2 Handheld）下 `engine/` 引擎子目录的工程文档入口。完整用户安装、HF 1.6.2D 修复包与截图说明见根目录 [README.md](../../README.md)；可重新生成的本地 `dist/`、`out/`、`../audit_work/` 及外部独立仓库 `fallout2ce-dualscreen-chs/` 不属于本仓库源码发布链。

## 先读什么

| 目标 | 文档 |
|---|---|
| 查看整仓特性、安装与源码构建指引 | [../../README.md](../../README.md) |
| 了解目录、文件职责和仓库边界 | [PROJECT_MAP.md](PROJECT_MAP.md) |
| 理解启动、导入、CJK、字体、手柄和更新链路 | [ARCHITECTURE.md](ARCHITECTURE.md) |
| 搭建开发环境、运行 19 项单测和构建 | [DEVELOPMENT.md](DEVELOPMENT.md) |
| 发布 Android APK、签名与指纹校验 | [RELEASING.md](RELEASING.md) |
| 查看当前 `v1.1.0` 状态、已验证项和待测项 | [STATUS.md](STATUS.md) |
| 排查中文乱码、繁体导入闪退或安装失败 | [android-cjk-diagnosis.md](android-cjk-diagnosis.md) |

Agent 必须遵守引擎约定 [AGENTS.md](../AGENTS.md)。

## 产品范围

这是一个基于 Fallout 2: Community Engine 与移动端触控分支深度定制的掌机版本，提供：

- Android 掌机与平板端（包名 `io.github.imbaner.fallout2ce`），原生双通道手柄 + 触控无缝热切换。
- 英文、简体中文 GBK 和繁体中文 Big5/CP950 游戏文本，内置 `MiSans-Medium.ttf` / `MiSansLatin-*.ttf` 分页动态图集。
- Android launcher、游戏导入、存档、局域网二维码无线传档、离线崩溃与诊断日志、以及 GitHub Release 更新。
- Web/WASM、iOS、macOS、Windows/Linux 构建源，但当前主要发布目标是 Android `arm64-v8a`。

应用本身不包含 Fallout 2 游戏数据。玩家必须导入自己的游戏目录或压缩包。

## 目录速览

```text
../.github/workflows/  仓库根目录 CI（ci.yml）与 Android 发布（android-release.yml）
../.github/PULL_REQUEST_TEMPLATE.md  PR 模板
../tools/              本地构建（build_apk.ps1）、部署（deploy_to_handheld.ps1）、审计与离线验收（verify_release.py）
../releases/           受跟踪的 mods_order_handheld.txt 与 handheld_overlay/（.apk/.dat 已忽略）
src/                   C++ 引擎、掌机/触控 UI、手柄输入、CJK、导入、存档、无线传档与离线诊断
files/                 会打包成 ce.dat 的引擎资源（含 MiSans 字体与 19 章攻略 handheld_guide.txt）
os/android/            Android launcher 与 Gradle 构建
os/web/                Web/WASM 客户端与测试
os/{ios,macos,windows}/ 平台元数据和打包文件
tests/                 C++（19 项 CMake ce_unit_tests）与 Java/JVM 回归测试
docs/                  引擎工程文档
extras/chs/            可选外部 CJK 字体配置示例
.android-signing/      本地忽略的签名材料（严禁提交或打印）
```

## 常用命令

CMake 全量 19 项 C++ 单元测试（在 `engine/` 目录下执行）：

```sh
cmake -S . -B out/build/linux-asan -G Ninja -DFALLOUT_DIAGNOSTICS=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build out/build/linux-asan --target ce_unit_tests -j
ctest --test-dir out/build/linux-asan --output-on-failure
```

完整 CJK 测试、Java/Web 测试和 Android 构建命令见 [DEVELOPMENT.md](DEVELOPMENT.md)。

## 专题文档

- [android-cjk-diagnosis.md](android-cjk-diagnosis.md)：中文设备诊断和最小证据。
- [android-touch-notes.md](android-touch-notes.md)：Android 触控实机笔记。
- [touch-architecture.md](touch-architecture.md)：从鼠标到触控原生命令的架构演进。
- [sfall-fixes-audit.md](sfall-fixes-audit.md)：sfall 兼容性审计。
- [sfall-fixes-carried.md](sfall-fixes-carried.md)：本分支携带的 sfall 修复。
- [release-notes/](release-notes/)：上游历史发布说明归档。
- [../os/web/README.md](../os/web/README.md)：Web 构建、运行、存储和浏览器测试。

## 文档维护规则

- 构建命令只在一个主文档中维护，其他文档链接到该位置。
- 设备相关结论必须注明是否经过真实设备验证。
- 不得在文档中写入密码、keystore 内容、Token 或解码后的 Secret。
- 这是公开仓库；不得加入本机绝对路径、用户名、原始游戏压缩包、私人存档、
  未脱敏截图或日志。
- 个人 AI 配置、会话记录、模型偏好和本机 MCP 配置不进入仓库。只有经过审查、
  描述项目开发流程的 `engine/AGENTS.md` 可以提交。
- 更新目录结构后同步修改 `PROJECT_MAP.md`。
- 发布后同步更新 `STATUS.md` 和根目录 `docs/BUILD_AND_TEST_REPORT.md`。
