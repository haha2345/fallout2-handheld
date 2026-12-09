# 开发与测试

## 环境原则

开发者在已安装 JDK 17、Android SDK、NDK `27.3.13750724` 与 CMake `3.22.1` 的本机上，可通过仓库根目录 `tools/build_apk.ps1` 本地构建 APK（见 [../../README.md](../../README.md)），也可交由根目录 `.github/workflows/{ci,android-release}.yml` 在 GitHub Actions 上执行。除非用户明确要求，Agent 不得在本机擅自安装 Android SDK/NDK、模拟器或 Android Studio，只运行当前已具备依赖的测试。

快速 C++ 测试只需要支持 C++17 的编译器（完整 `ce_unit_tests` 需 CMake + Ninja + SDL2/zlib）。Java 测试需要 JDK 17；Android 打包还需要 Android SDK、NDK `27.3.13750724`、CMake `3.22.1` 和 Java 17。

## 快速测试

### CMake 全量 19 项 C++ 单元测试（ASan + UBSan）

在 `engine/` 目录下执行（包含 `message_dbcs_test`、`lan_save_transfer_test` 与 5 项 CJK/语言测试在内共 19 项）：

```sh
cmake -S . -B out/build/linux-asan -G Ninja -DFALLOUT_DIAGNOSTICS=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build out/build/linux-asan --target ce_unit_tests -j
ctest --test-dir out/build/linux-asan --output-on-failure
python3 tests/script_serialization_test.py
```

### 独立 CJK 与语言快测（无需 CMake）

```sh
set -e

c++ -std=c++17 -Wall -Wextra -Werror -Isrc \
  tests/cjk_charset_test.cc src/cjk_charset.cc -o /tmp/cjk_charset_test
/tmp/cjk_charset_test

c++ -std=c++17 -Wall -Wextra -Werror -Isrc -Ithird_party/stb \
  tests/cjk_font_coverage_test.cc src/cjk_charset.cc \
  -o /tmp/cjk_font_coverage_test
/tmp/cjk_font_coverage_test \
  files/ce.dat/fonts/cjk/MiSans-Medium.ttf \
  files/ce.dat/text/cht/game/ce.msg \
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

Windows 本地推荐在仓库根目录使用一键脚本并运行离线验签：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_apk.ps1 -Variant Release -Abi arm64-v8a
python -B tools\verify_release.py --require-sha256
```

CI（仓库根目录 `.github/workflows/android-release.yml`）使用的正式 arm64 命令：

```sh
cd engine/os/android
./gradlew assembleRelease \
  -PnativeBuildType=Release \
  -PabiFilters=arm64-v8a
```

输出：

```text
engine/os/android/app/build/outputs/apk/release/app-release.apk
```

Gradle 会优先读取 `-Pfallout2ce.releaseKeystoreProperties`，其次检查 `engine/os/android/release-keystore.properties` 与被忽略的 `engine/.android-signing/release-keystore.properties`（严禁把密钥或密码提交进仓库）。未配置签名时，`release` 构建默认报错拦截，仅当显式传入 `-Pfallout2ce.allowDebugReleaseSigning=true` 时才允许回退 debug 签名。

`phone` variant 使用 Release 原生优化和 `.debug` 测试包名；正式发布使用 `release` variant。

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

公开仓库提交前至少在仓库根目录运行：

```sh
git diff --cached --name-only
git grep -nE '/Users/|/home/|BEGIN (OPENSSH|PRIVATE)|ghp_|github_pat_' -- \
  ':!engine/os/web/vendor'
```

匹配结果需要逐条判断；通用示例路径可以保留，真实用户名、游戏包名、设备日志、
账号 Token 和私钥内容不得提交。

发布步骤见 [RELEASING.md](RELEASING.md)。
