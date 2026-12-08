# 开发与测试

## 环境原则

Android SDK/NDK、模拟器或 Android Studio 不是默认安装项。用户没有明确要求
时，Android 构建交给 GitHub Actions；本机只运行已经具备依赖的测试。

快速 C++ 测试只需要支持 C++17 的编译器。Java 测试需要 JDK 17；Android
打包还需要 Android SDK、NDK `27.3.13750724` 和 Java 17。

## 快速测试

### CJK 与语言

```sh
set -e

c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/cjk_charset_test.cc src/cjk_charset.cc -o /tmp/cjk_charset_test
/tmp/cjk_charset_test

c++ -std=c++17 -Wall -Wextra -Werror -Isrc -Ithird_party/stb \
  tests/cjk_font_coverage_test.cc src/cjk_charset.cc \
  -o /tmp/cjk_font_coverage_test
/tmp/cjk_font_coverage_test \
  files/ce.dat/fonts/cjk/NotoSansTC.ttf \
  files/ce.dat/text/cht/game/ce.msg \
  files/ce.dat/fonts/cjk/NotoSansSC.ttf \
  files/ce.dat/text/chinese/game/ce.msg

c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/chinese_ui_localization_test.cc src/cjk_charset.cc \
  -o /tmp/chinese_ui_localization_test
/tmp/chinese_ui_localization_test \
  src/mui_dialog.cc \
  files/ce.dat/text/cht/game/ce.msg \
  files/ce.dat/text/chinese/game/ce.msg

c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/cjk_font_pack_test.cc src/cjk_font_pack.cc \
  -o /tmp/cjk_font_pack_test
/tmp/cjk_font_pack_test

c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/game_language_test.cc src/game_language.cc \
  -o /tmp/game_language_test
/tmp/game_language_test
```

### JVM 兼容测试

```sh
javac -encoding UTF-8 -d /tmp/android-game-language-test \
  -sourcepath os/android/app/src/main/java \
  tests/android/GameLanguageTestMain.java
java -cp /tmp/android-game-language-test \
  com.alexbatalov.fallout2ce.GameLanguageTestMain

javac -encoding UTF-8 -d /tmp/android-update-test \
  -sourcepath os/android/app/src/main/java \
  tests/android/UpdateReleaseCompatibilityTestMain.java
java -cp /tmp/android-update-test \
  com.alexbatalov.fallout2ce.UpdateReleaseCompatibilityTestMain
```

### Android 单元测试

仅在已有 Java 17 和 Android SDK 时运行：

```sh
cd os/android
bash ./gradlew --no-daemon testDebugUnitTest
```

## Android 构建

CI 使用的正式 arm64 命令：

```sh
cd os/android
./gradlew assembleRelease \
  -PnativeBuildType=Release \
  -PabiFilters=arm64-v8a
```

输出：

```text
os/android/app/build/outputs/apk/release/app-release.apk
```

Gradle 会优先读取 `os/android/release-keystore.properties`。本地私钥应放在
仓库外，或使用被忽略的 `.android-signing/`，并通过 Gradle 属性指定。不要把
密码写进仓库。

`phone` variant 使用 Release 原生优化和带诊断的测试包名；发布使用
`release` variant。

## 桌面 C++ 构建

macOS 示例：

```sh
cmake -S . -B out/build/macos -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build out/build/macos --target fallout2-ce
```

Linux 示例：

```sh
cmake -S . -B out/build/linux-x64-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build out/build/linux-x64-debug --target fallout2-ce
```

其他 preset 见 `CMakePresets.json` 和 `CONTRIBUTING.md`。

## Web

构建需要 Python 3.10+、CMake、Ninja 和 Emscripten 4.0.4：

```sh
python3 os/web/build.py --emsdk /absolute/path/to/emsdk
```

本机运行：

```sh
python3 os/web/serve.py --game /absolute/path/to/Fallout2
```

测试：

```sh
python3 -m unittest discover -s os/web -p 'test_*.py'
node --test os/web/test_*.mjs
python3 os/web/package.py --verify out/web/dist
```

完整 Web 说明见 [../os/web/README.md](../os/web/README.md)。

## 格式检查

C++ 使用 clang-format 18，通过 Docker 包装：

```sh
./fix_formatting.sh --check
```

没有 Docker 时该检查不能运行；最终交付时应说明这一点。文档和 YAML 可分别用
链接检查和 `actionlint`/YAML 解析验证。

## 提交流程

1. 检查 `git status`，只暂存本次相关文件。
2. 运行最接近改动边界的测试。
3. 检查 `git diff --check`。
4. 扫描私钥、密码、本机绝对路径、个人文件名、日志和构建产物是否进入暂存区。
5. 推送前确认没有修改 `dist/` 或独立双屏仓库。

公开仓库提交前至少运行：

```sh
git diff --cached --name-only
git grep -nE '/Users/|/home/|BEGIN (OPENSSH|PRIVATE)|ghp_|github_pat_' -- \
  ':!os/web/vendor'
```

匹配结果需要逐条判断；通用示例路径可以保留，真实用户名、游戏包名、设备日志、
账号 Token 和私钥内容不得提交。

发布步骤见 [RELEASING.md](RELEASING.md)。
