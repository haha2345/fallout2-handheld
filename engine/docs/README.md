# 项目文档

本目录是 Fallout 2 CE Mobile 单屏中文版的文档入口。文档优先描述当前
根仓库；可重新生成的 `dist/` 和独立仓库 `fallout2ce-dualscreen-chs/`
不属于当前仓库的源码发布链。

## 先读什么

| 目标 | 文档 |
|---|---|
| 了解目录、文件职责和仓库边界 | [PROJECT_MAP.md](PROJECT_MAP.md) |
| 理解启动、导入、CJK、字体和更新链路 | [ARCHITECTURE.md](ARCHITECTURE.md) |
| 搭建开发环境、运行测试和构建 | [DEVELOPMENT.md](DEVELOPMENT.md) |
| 发布 Android APK、签名与校验 | [RELEASING.md](RELEASING.md) |
| 查看当前版本、已知限制和待验证项 | [STATUS.md](STATUS.md) |
| 排查中文乱码、繁体导入闪退或安装失败 | [android-cjk-diagnosis.md](android-cjk-diagnosis.md) |

Agent 必须遵守根目录 [AGENTS.md](../AGENTS.md)。

## 产品范围

这是一个基于 Fallout 2: Community Engine 的非官方移动端分支，提供：

- Android 单屏触控版，包名 `io.github.imbaner.fallout2ce`。
- 英文、简体中文 GBK 和繁体中文 Big5/CP950 游戏文本。
- Android launcher、游戏导入、存档、更新和中文界面。
- Web/WASM、iOS、macOS、Windows/Linux 构建源，但当前主要发布目标是
  Android arm64。

应用本身不包含 Fallout 2 游戏数据。玩家必须导入自己的游戏目录或压缩包。

## 根目录速览

```text
src/                 C++ 引擎、触控 UI、CJK、导入和存档
files/               会打包成 ce.dat 的引擎资源
os/android/          Android launcher 与 Gradle 构建
os/web/              Web/WASM 客户端与测试
os/{ios,macos,windows}/ 平台元数据和打包文件
tests/               C++ 与 Java/JVM 回归测试
.github/workflows/   CI、平台构建和 Android 发布
docs/                项目文档
extras/chs/          外部 CJK 字体配置示例
dist/                可选的本地 APK/校验产物，不属于源码
fallout2ce-dualscreen-chs/  独立双屏仓库，不属于本仓库
```

## 常用命令

快速中文回归测试：

```sh
c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/game_language_test.cc src/game_language.cc \
  -o /tmp/game_language_test
/tmp/game_language_test
```

完整 CJK 测试和 Android/Web 命令见 [DEVELOPMENT.md](DEVELOPMENT.md)。

## 专题文档

- [android-cjk-diagnosis.md](android-cjk-diagnosis.md)：中文设备诊断和最小证据。
- [android-touch-notes.md](android-touch-notes.md)：Android 触控实机笔记。
- [touch-architecture.md](touch-architecture.md)：从鼠标到触控原生命令的架构演进。
- [sfall-fixes-audit.md](sfall-fixes-audit.md)：sfall 兼容性审计。
- [sfall-fixes-carried.md](sfall-fixes-carried.md)：本分支携带的 sfall 修复。
- [release-notes/](release-notes/)：GitHub Release 说明。
- [../os/web/README.md](../os/web/README.md)：Web 构建、运行、存储和浏览器测试。

## 文档维护规则

- 构建命令只在一个主文档中维护，其他文档链接到该位置。
- 设备相关结论必须注明是否经过真实手机验证。
- 不得在文档中写入密码、keystore 内容、Token 或解码后的 Secret。
- 这是公开仓库；不得加入本机绝对路径、用户名、原始游戏压缩包、私人存档、
  未脱敏截图或日志。
- 个人 AI 配置、会话记录、模型偏好和本机 MCP 配置不进入仓库。只有经过审查、
  描述项目开发流程的根级 `AGENTS.md` 可以提交。
- 更新目录结构后同步修改 `PROJECT_MAP.md`。
- 发布后同步更新 `STATUS.md` 和对应 `release-notes/` 文件。
