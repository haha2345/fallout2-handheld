# 辐射 2 HF 1.6.2D 安卓掌机版构建、验证与部署报告（`v1.1.1`）

> **当前版本**：`v1.1.1`（`versionName=1.1.1`, `versionCode=10101001`；完整更新明细与实机截图见 [CHANGELOG.md](../CHANGELOG.md)）
>
> **目标设备形态**：5.5 英寸 `1920×1080`（16:9 横屏）内置实体手柄安卓掌机（已于 Retroid Pocket 6 / Android 13 实测）及 Android 平板（Android 15 实测）
> **构建架构**：`arm64-v8a`（NDK `27.3.13750724` / CMake `3.22.1` / AGP `8.7.3` / Gradle `8.9`）
> **当前验证范围**：**全仓 WSL2 ASan/UBSan 19/19 单元测试、Android Gradle JUnit 4 94/94、离线发布验签及 Android 13 掌机 + Android 15 平板双真机实测全部完成**

---

## 一、核心交付产物清单

| 产物 | 路径 | 规格与校验状态 |
| :--- | :--- | :--- |
| **Release ARM64 APK** | `releases/Fallout2-Handheld-HF162D-v1.1.1-arm64.apk` | `v1.1.1`（`10101001`），APK Signature Scheme v2 正式证书验签与 43/43 `ce.dat` 对账通过；精确字节数与下载见 [GitHub Releases](https://github.com/haha2345/fallout2-handheld/releases) |
| **APK SHA-256 校验文件** | `releases/Fallout2-Handheld-HF162D-v1.1.1-arm64.apk.sha256` | LF 格式标准侧车校验文件，由 `build_apk.ps1` 自动生成并经 `verify_release.py --require-sha256` 核验 |
| **HF 1.6.2D 掌机兼容修复 DAT** | `releases/zz_hf162d_handheld_fix.dat` | `494,839` 字节，74 个条目（通过 DAT2 排序 + zlib 解压校验） |
| **物理 GBK `.ini` 与攻略覆盖层** | `releases/handheld_overlay/` | 7 个修复后 GBK `.ini`（无 BOM）+ 19 章纯文本全流程真实攻略 `handheld_guide.txt` |
| **掌机专用 Mod 加载顺序** | `releases/mods_order_handheld.txt` | 调整 `talking_heads_audio.dat` 先于 `talking_heads.dat`；启用 `WM_CHS_v0.5`/`DOGMET`/`Z_UP_video`/`D_car`；置底修复包 |
| **多 Mod 审计与逆向报告** | [MOD_AUDIT_REPORT.md](MOD_AUDIT_REPORT.md) | 覆盖 33 个活跃层 + 10 个禁用 Mod，AUD-01 ~ AUD-08 全量结果 |
| **离线全量验收脚本** | [verify_release.py](../tools/verify_release.py) | 一键校验签名、ELF64 AArch64、MiSans 字库、`.msg`、DAT、P0 Mod 与 `handheld_overlay/` |
| **本地一键构建脚本** | [build_apk.ps1](../tools/build_apk.ps1) | 支持 `Release`/`Phone`/`Debug` 与代理配置，自动归档并算 SHA-256 |
| **ADB 一键部署脚本** | [deploy_to_handheld.ps1](../tools/deploy_to_handheld.ps1) | 一键 `adb install -r` + 推送 `.dat`/`mods_order.txt`/`handheld_overlay` + 清理 4 个旧散 `.msg` + 可选 logcat |

---

## 二、多 Agent 分波次并行工程落地汇总

工程已在单一仓库内整合引擎目录 `engine/`、自动化构建验收工具 `tools/` 与掌机修复覆盖层 `releases/`。第一阶段与第二阶段先后完成 HF 1.6.2D 资产兼容性修复、MiSans 中文字库架构、1998 废土工业风 HUD 与掌机控制中心、现代化探索/战斗/对话/交易玩法、以及离线黑盒诊断日志与原生崩溃捕获体系。

1. **Wave 1A — HF 1.6.2D 多 Mod 反编译排障**：
   - 修复 **P0 启动强退**：`rpu_chinese_simplified.dat` 中 `scripts\glochkzf.int` 因 CE 下 `eax_available()==0 && sfall_ver_major < 5` 误入 `call_offset_v2` 分支触发 `signal_close_game()`，已补丁移除强退分支；
   - 修复 **18 个脚本降级**：修正 `mods_order_handheld.txt` 中 `talking_heads_audio.dat` 与 `talking_heads.dat` 顺序，消除 `cck9.int` 等 18 个脚本倒退问题；
   - 修复 **5 名女性队友护甲贴图缺失**：`mods\npcarmor.ini` 中 `CombatMk3=16777372`（`HFCABL` 0 FRM）回退修正为 `16777376`（`hfcmbtb`）；
   - 清洗 **66 个问题 `.msg`**（41 处漏 `#` 续行、9 处残留 `。]`/`]。`、3 处重复 ID 等）及 **7 个 `.ini`**（含 `mods\sfall-mods.ini` 双节头与 UTF-8→GBK 转码）。
2. **Wave 1B — 根治安卓中文乱码与 `MiSans` 渲染架构**：
   - 引入用户提供的 `MiSans-Medium.ttf`、`MiSansLatin-Medium.ttf`、`MiSansLatin-Demibold.ttf` 并移除双体积庞大的 `NotoSansSC.ttf`/`NotoSansTC.ttf`；
   - 修复 `game.cc` 初始化顺序（`chsFontsInit`/`gameCharsetInit` 提前于主菜单与启动图）与 `mui_draw.cc` `gCjkFont` 独立槽位污染问题；
   - 实现 `8` 页 `1024×1024` LRU 分页动态字形图集与阴影文字描边；
   - 修补 `import_archive.cc` 压缩包文件名编码回退链（UTF-8 → GBK → CP866），同步更新 `AppLanguage.java` / `UiFont.java` 与 `ce.msg` 新增条目 `1300..1459`。
3. **Wave 2A & 2B — 1998 废土工业风皮肤、一等公民手柄与 `mui_focus`**：
   - 新增 `src/mui_skin.{h,cc}`、`src/mui_radial.{h,cc}`、`src/mui_screen_plan.{h,cc}` 与 `src/hud_layout.{h,cc}`，复刻 45° 钢板斜边、六角铆钉、CRT 绿屏、小红/大红按钮、七段 LED 数码管与琥珀金焦点锁定框；
   - 极简掌机主 HUD 与 `LB`/`RB` 金属轴承双轮盘菜单（`src/touch_hud.{h,cc}`）；
   - 双通道 `SDL_GameController` + Android KeyCode 输入与震动反馈（`src/gamepad_input.{h,cc}`）、通用立即模式焦点导航与焦点作用域栈（`src/mui_focus.{h,cc}`）、以及平滑续步直控 ↔ 磁吸游标双模探索移动（`src/touch_controls.cc`）。
4. **Wave 3 & Wave 4 — 8 大界面 5.5" 1080p 适配与 18 项现代化玩法整合**：
   - **战斗战术与 VATS**：`src/combat_tactics.{h,cc}` + `src/mui_called_shot.cc` + `src/map_hints.cc` + `src/animation.{h,cc}`（唯一“走近再攻击”状态机、1x~4x 仅敌方回合加速、敌人头顶血条/状态徽标、命中率/AP 浮标、连发误伤红警与手雷爆炸环、腰带快捷医疗槽、三重安全阀自动战斗、R3 长按 `2.5x` 战术放大镜与 Pip-Boy 绿线人体靶框部位瞄准）；
   - **对话/背包/区域搜刮/交易**：`src/mui_game_dialog.cc`（左右分栏电台终端、已读选项变暗绿、历史回看与语音重播）、`src/mui_inventory.cc` + `src/mui_loot.cc`（三栏钢板背包、分类筛选与区域搜刮）、`src/mui_barter.cc`（四区交易 + 七段 LED 比价与 `[Select]` 自动配平瓶盖差价）；
   - **探索/Pip-Boy/自动滚存/控制中心**：`src/exploration_ux.{h,cc}`（前方交互物吸附、附近物体快速列表、`Select` 区域情报卡、脱战 5 秒双持一键装弹提示、地图图钉与大地图任务角标）、`src/autosave_ring.{h,cc}`（进图/战前/切后台 5 槽位循环自动存档）、以及 `src/mui_preferences.cc`（`OPBASE` 四页签“掌机与 Mod 控制中心”）。
   - 修复 Windows `FetchContent` CRLF 行尾导致 `os/android/app/build.gradle` `assertSdlJavaBindingsMatch` 误报的问题（在 `build.gradle` 对比前归一化 `\r\n`→`\n`，保持 `org/libsdl/app/` 原生文件未修改）。
5. **Stage 2 — P1 功能缺口补齐与实景 ASan 集成测试**：
   - **战斗体验 P1（`src/combat_tactics.{h,cc}`, `src/combat_tactics_logic.{h,cc}`, `src/touch_hud.cc`, `src/world_view.{h,cc}`, `src/tactical_view.{h,cc}`, `src/touch_controls.cc`）**：快捷嗑药改用动态 `inventoryGetInvenApCost()`（支持原版 4 AP 及 Quick Pockets 减免）；新增只读 `combatTacticsPreviewApproach` 并在世界地图绘制绿色虚线路径、落点与总 AP/命中率胶囊；投掷/火箭 `blastRadius > 0` 支持无锁定目标时按光标/待定格显示波及范围；致残状态细分为手臂（`1467`）/腿部（`1468`）；友军误伤红框与警示胶囊采用脉冲闪烁；触控 `EndTurn` 接入 `EndTurnConfirmState` 2.5s 防误触二段确认；修复 R3 放大镜松开卡死且通过 `worldViewSetTemporaryZoom` 与 `tacticalViewSetTempMagnifier` 实现平滑缩放/临时透视而不污染 `settings.world_view.zoom`。
   - **掌机操控、探索与多语言 P1**：`exploration_ux.cc` 吸附半径收紧至 `3/5` 格，探索模式 A 支持 D-Pad 左右切换吸附目标与顺滑步链续接；新增 `exploration_ux_policy.{h,cc}` 将 `handheld_pins.ini` 解析到可写配置/内部存储目录并原子写入，同时将 `"handheld"` 加入 `game_config.cc` `kPortSections`；`mui_worldmap.cc` 新增手柄左摇杆/十字键虚拟光标（边缘随动）、`A` 前往/进城与 `Y` 插拔图钉；补全 `mui_character.cc` / `mui_inventory.cc` `LB`/`RB` 切换、`mui_quantity.cc` `LT`/`RT` ±10、`game_dialog.cc` 键盘 1–9 已读同步及 `proto_instance.cc` `objectUnlock()` 开锁震动反馈；控制中心新增 `touch_walk_confirm` / `end_turn_confirm` / `right_stick_sensitivity` / `touch_hud_opacity` 4 项持久化设置；消除 `mui_pipboy.cc` / `exploration_ux.cc` 硬编码文本（三语言 `ce.msg` 新增 `1462..1486`），并在 `chs_font_manager.cc` 增加字体名日志与 `MiSans-Medium.ttf` 兜底回退。
6. **离线崩溃与运行日志系统（`CrashLog.java`, `LogFileProvider.java`, `error_report.{h,cc}`, `paths.{h,cc}`）**：
   - 将所有界面联系方式与更新仓库切换至 `woden3702@gmail.com` 与 `haha2345/fallout2-handheld`；
   - 运行时双写 `session_latest.log` / `session_prev.log` 至应用私有目录（`<externalFilesDir>/logs/`）与安卓 11–15 文件管理器无需特殊权限即可直接浏览的公共目录（`/sdcard/Android/media/io.github.imbaner.fallout2ce/logs/`）；
   - 安装 `SIGSEGV` / `SIGABRT` / `SIGFPE` / `SIGILL` / `SIGBUS` 与 `std::set_terminate` 异步信号安全原生崩溃处理器（`_Unwind_Backtrace` + `dladdr` + 双缓冲近 20 条事件快照），并串联 Java `UncaughtExceptionHandler` 与 ANR 看门狗 `hang_latest.log`，下次启动自动回显报错详情并永久归档最近 10 份崩溃日志；
   - 提供自定义只读 `LogFileProvider` 与问题报告界面/关于页“一键分享诊断日志”功能。
7. **`v1.1.0` — 现代化掌机 CRPG 深度交互升级与 19 章全流程真实攻略集**：
   - **动态点选世界反馈与探索辅助**：点击空容器/无战利品尸体/上锁箱/不可拾取物时弹出动态脉冲环与语义提示气泡；新增主动搜索声呐脉冲、重叠目标点选消歧列表、免开界面悬浮快捷拾取卡、智能上锁快捷开锁辅助条、左缘可折叠队友头像快捷条、自定义战术轮盘槽位、彩色分类全自动地图与 HUD 右上角实时雷达小地图（交互控件统一接入顶层 `HudScreen` 分发层）；
   - **手柄可视化改键与 4 种自动战斗战术风格**：设置中心新增可视化掌机矢量按键图解与自由改键页（支持一键恢复默认），自动战斗扩展为均衡、激进突袭、保守风筝、续航自愈 4 种风格；
   - **第二阶段 5 大掌机增强（详见 [PHASE2_HANDHELD_ENHANCEMENTS_PLAN.md](PHASE2_HANDHELD_ENHANCEMENTS_PLAN.md)）**：① 背包贵重物品锁定防丢 + 废品标记与交易页一键清仓；② 战斗纯移动一键撤销（瞬移归位并退还 AP，任何非纯移动动作或状态变化即刻失效）；③ 大地图 `1x / 2x / 3x` 行军调速与野外技能遭遇侦察横幅；④ `战斗装 / 交涉装 / 技术装` 三套装备预设一键切换；⑤ 局域网二维码无线扫码传档（内置 ISO/IEC 18004 QR 矩阵渲染与非阻塞 HTTP 传档服务，支持 `SLOTxx/proto/` 队友原型子目录递归打包/解包、原空槽位号还原与 `loadsave.cc` 基础原型自愈回退）；
   - **内置 19 章全地图全分支真实攻略百科**：Pip-Boy 百科内置 `handheld_guide.txt`（19 章、`17,863` 字，覆盖阿罗由至英克雷钻井平台全主线、四大城市家族与善恶多结局路线及 HF 1.6.2D / RPU 扩展内容，零缺字，同步提供外部热更新覆盖支持）。

8. **`v1.1.1` — 全仓安全加固、Android 13 掌机存储脱离 FUSE 与三语/工程闭环（详见 [CHANGELOG.md](../CHANGELOG.md)）**：
   - **Android 13 / Retroid Pocket 6 系统性加固**：将内置 `ce.dat` 迁入内部 `ext4/f2fs` 存储并加入 8 项核心资源自愈、逐文件 `fsync` 与自底向上绝对路径锚定；修复 `compat_mkdir_recursive` `EEXIST` 中断、`fileFindFirst`/`DT_UNKNOWN`、`dfile` 正斜杠查询、`chs_font_manager` 回退漏搜 `fonts\cjk\` 等底层文件问题；锁定主存储媒体目录防止 microSD 卷漂移，全 Activity 改为 `sensorLandscape` + 完整 `configChanges`，补齐导入/选游戏页面手柄焦点框与 `B` 键返回；
   - **三语与多模块稳定性**：简/繁/英 673 条 `ce.msg` 双向对齐、Big5 双字节尾字节解析修复、`shared_ptr` 共享 CJK 字库缓冲（省 ~31 MB RAM）、局域网传档 CSPRNG PIN 与流式 ZIP 降峰值内存、后台切出存档隔离到专用滚存槽 `SLOT996`；
   - **构建与验收闭环**：新增仓库根目录 `.github/workflows/{ci,android-release}.yml`、`gitver.cmake` 绑定 `.git/HEAD` 自动刷新哈希，`verify_release.py` 增加 `aapt2` 清单、内嵌哈希与 43/43 `assets/ce.dat` 全量核验，`deploy_to_handheld.ps1` 增加 Android 13 `/data/local/tmp` 推送兜底。

---

## 三、`v1.1.1` 构建、离线验签与双真机复验摘要

### 3.1 `v1.1.1` 构建与自动化测试结果

- **Android ARM64 Release**：`powershell -ExecutionPolicy Bypass -File tools\build_apk.ps1 -Variant Release -Abi arm64-v8a` -> `BUILD SUCCESSFUL`（`v1.1.1` / `versionCode=10101001`，正式签名证书指纹 `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`）；
- **`verify_release.py --require-sha256`**：APK v2 签名、证书指纹 pin、`.apk.sha256` 匹配、`aapt2` 清单（非 debuggable）、ELF64 AArch64、`HEAD` 哈希内嵌、**43/43 `assets/ce.dat` 全量非空对账**、`MiSans-Medium`（`29,571` 字形）/ 三语 673 条 `ce.msg` / 19 章攻略 0 缺字、74 条目 DAT2 与 7 个 GBK INI 全项 `[PASS]`；
- **WSL2 ASan+UBSan 与 Android Gradle 单测**：`ce_unit_tests` **`19/19` PASS**（含新增 `platform_compat_test` 多层 `0111` 祖先目录 / `compat_mkdir_recursive` / `..` 用例与 `dfile_test` 正斜杠用例）、`script_serialization_test.py`（2,328 + 608）PASS、`os/web` 21 项 PASS（skipped 3），Android `testDebugUnitTest` **`94/94` PASS**（含 `ce.dat` 缺失自愈与交换恢复用例）。

### 3.2 Retroid Pocket 6（Android 13）与 Android 15 平板双机复验（`v1.1.1`）

- **Retroid Pocket 6（`kalama` / Android 13 / SELinux Permissive / `1920×1080`）**：主动删除外部 FUSE `ce.dat` 后冷启动，确认外部不再生成且 `debug.log` 明确从 `/data/data/io.github.imbaner.fallout2ce/files/ce.dat` 挂载、`TrueType CJK Font: ACTIVE`、`MiSans-Medium.ttf: OK (7913 KB)`；四屏截图归档于 [docs/screenshots/v1.1.1/](screenshots/v1.1.1/) 并嵌入 [CHANGELOG.md](../CHANGELOG.md)，全程 `logcat` 0 崩溃、0 JNI 错误、0 `avc: denied`。
- **Android 15 平板（`DiPad150` / `3096×2064`）**：17+ 屏全链路实测（主菜单、改键监听空白取消、LAN 二维码扫码 PIN 鉴权传档与 `HTTP 403/400/200` 校验、`SLOT08` 读档、HUD 彩色雷达与 19 章攻略、后台切换滚存隔离 `SLOT996`）及删除外部 FUSE `ce.dat` 后脱离 FUSE 启动复验均通过。

### 3.3 `v1.1.0` 历史基线构建与验证详情

- **历史版本快照**：`v1.1.0`（`versionCode=10101000`）本地构建 APK（`10,070,517` 字节）与 `verify_release.py` 全量验收记录保留如下：

1. `[PASS] APK Signature Verified`：`apksigner verify --verbose --print-certs` 验证 `APK Signature Scheme v2: true`（非 `Android Debug` 临时证书）；
2. `[PASS] ELF64 AArch64 & Version verified`：
   - `lib/arm64-v8a/libfallout2-ce.so`（`6,755,248 bytes`，`ELF64 LE EM_AARCH64`，内嵌 `v1.1.0` 版本号与 `VERSION` 文件同步校验通过）
   - `lib/arm64-v8a/libfallout2-import.so`（`803,920 bytes`，`ELF64 LE EM_AARCH64`）
3. `[PASS] Bundled CJK fonts verified`：`assets/ce.dat/fonts/cjk/` 完整内置 `MiSans-Medium.ttf`（`29,571` 字形）、`MiSansLatin-Medium.ttf`（`1,336` 字形）、`MiSansLatin-Demibold.ttf`、`MiSans-LICENSE.txt`、`font.ini`，且 **0 个 `NotoSans*` 残留文件**；
4. `[PASS] ce.msg & Bundled Walkthrough verified`：267 条掌机 UI 字符串（ID `1300..1614`）在简/繁/英三语全部齐备，内置 19 章攻略（`17,863` 字）在 `MiSans-Medium.ttf` 中 **缺失字形数均为 0**；
5. `[PASS] DAT fix pack verified`：`zz_hf162d_handheld_fix.dat` 共 74 条目严格满足 `db.cc` ASCII 大小写不敏感二分查找顺序、zlib 全部解压正常、`scripts\glochkzf.int` 偏移 `340..348` 已打上无条件跳转补丁（`c001000001de8004`，跳过启动强退分支）、64 个中文 `.msg`（`text\chs\*`）在 `MiSans-Medium.ttf` 缺失字形数为 0，且 `mods_order_handheld.txt` 已启用 `WM_CHS_v0.5.dat` / `DOGMET.dat` / `Z_UP_video.dat` / `D_car.dat`；
6. `[PASS] Physical GBK INI overlay verified`：`releases/handheld_overlay/` 下 7 个 `.ini` 文件均无 UTF-8 BOM 且通过 GBK 严格校验。

### 3.3 WSL2 Linux `ASan+UBSan`、CJK 与实景集成测试结果

1. **WSL2 5 项独立 CJK/语言测试**：`cjk_charset_test`、`cjk_font_coverage_test`（`MiSans-Medium.ttf`）、`chinese_ui_localization_test`、`cjk_font_pack_test`、`game_language_test` 全部输出 `ok`；
2. **`tests/script_serialization_test.py`**：`PASS: 2328 save/parse cases` + `PASS: 608 reader cases`；
3. **WSL2 `out/build/linux-asan`（`-fsanitize=address,undefined -fno-omit-frame-pointer`）单元测试**：完整引擎 `fallout2-ce` 与 `ce_unit_tests` 编译通过，`ctest --output-on-failure` **12/12 全部通过**（`save_catalog_test`、`sound_tempo_test`、`file_tree_test`、`platform_compat_test`、`dfile_test`、`mui_screen_plan_test`、`autosave_ring_test`、`gamepad_math_test`、`combat_tactics_logic_test`、`crash_archive_policy_test`、`exploration_ux_policy_test`、`sfall_global_vars_test`）；
4. **WSL2 WSLg `ASan+UBSan` 实景集成测试（`--dev-skip-opening-movies --dev-new-game`，加载 HF 1.6.2D + 28 Mods + `ce.dat` + `handheld_overlay`，`ASAN_OPTIONS=detect_leaks=0 LIBGL_ALWAYS_SOFTWARE=1`）**：
   - `firstmap`（exit 0）：验证世界加载、`MiSans-Medium.ttf` 启用、触控与缩放正常（`zoom 1.850`, `227` 非循环调色板色表就绪）；
   - `handheld_combat`（exit 0）：验证敌我开战、`combatTacticsPreviewApproach` 只读无副作用（`previewed=1, moveTile=18091, totalAp=7, medCost=4`）、`EndTurnConfirmState` 状态机及真实触发 `combatTacticsAttack`；
   - `handheld_autosave`（exit 0）：验证写入手工档 Slot 1 后异步 `AutoSaveReason::MapEnter` 落盘 `[AUTO] Map #1` 至末尾滚存槽（0-based `995` / `SLOT996`）、15s 防抖冷却生效且未污染手工档，并调用 `lsgLoadGameFromSlot(995)` 成功回读游戏状态；
   - `handheld_controls`（exit 0）：验证 `worldViewSetTemporaryZoom(2.5f)` 后 `settings.world_view.zoom` 未被污染（保持 `1.000`）、`gamepadResetState()` 与 `explorationUxResolvePinsPath()` 正常。
   - **以上 4 项全程 0 ASan 内存越界/UAF 报错、0 异常崩溃**（仅上游 `.int` 脚本存在与本次无关的 sfall opcode 8202 提示）。

### 3.4 Android Java / JVM 单元测试说明

- **Java CLI 回归**：`UpdateReleaseCompatibilityTestMain` 输出 `ok`（仓库指向 `haha2345/fallout2-handheld`）。
- **Android Gradle 单元测试**：`UpdateReleaseTest` 与 `ProblemDialogTest` 定向测试通过；完整 `testPhoneUnitTest` 为 72 passed/skipped、1 pre-existing failure（`RealGamesTest` 跳过）。
- **已知 Windows 宿主机测试局限**：上游 `GameSavesTest > exportThenImportElsewhere` 在 Windows 宿主机运行会失败，原因是上游 [GameSaves.java:169](../engine/os/android/app/src/main/java/com/alexbatalov/fallout2ce/GameSaves.java#L169) 调用 `File.renameTo` 覆盖已存在的 `saves.txt`（POSIX/Linux 与 Android 允许原子替换，Windows NTFS `renameTo` 拒绝覆盖现有文件），该问题仅影响 Windows 宿主机单测，不影响安卓真机运行。

---

## 四、Android 15 平板真机实测与部署指南

1. **Android 15 平板真机实测已通过项目**：
   - 导入完整 HF 1.6.2D + 28 Mods + 修复包后的启动、主菜单、四页签控制中心、神殿开荒；
   - 背包装备长矛与切换武器模式、真实战斗（巨蚁交战、Approach & Attack 绿色虚线路径预演、柱后红色透视剪影、VATS 绿线人体靶框部位瞄准击杀）；
   - Skilldex、潜行、物品高亮、区域信息卡、克林特对话 + 历史回看 tab + 四区交易界面 + 径向轮盘；
   - 新版关于页面（`woden3702@gmail.com` + 分享日志 + 离线日志路径）、问题回报弹窗及系统分享面板（`diagnostic_*.log` 双写至私有与 `Android/media/` 目录，无 `FileUriExposedException` 或原生崩溃）；
   - **`v1.1.0` 新增特性真机全链路实测**：主菜单 `v1.1.0` 徽标与原有存档无缝读取、右上角实时雷达小地图点按呼出彩色分类全自动地图、Pip-Boy 19 章内置攻略排版渲染（0 缺字）、背包三套装备预设栏与物品锁/废品角标、可视化手柄按键图解与改键页、战斗纯移动 `撤销移动 (+5 AP)` 触控瞬移归位与 AP 退还、以及局域网二维码无线扫码传档（PIN 鉴权、单槽/全槽含 `proto/` 子目录 `.zip` 下载与上传回环校验，全程 0 崩溃）。
2. **真机待继续深度体验与回归项**：
   - 使用实体自带物理手柄测试双通道键位手感、摇杆步链、`LB`/`RB` 切换、长按 `R3` 透视放大镜及马达震动反馈。
3. **快速部署命令**：
   ```powershell
   Set-Location "<REPO_ROOT>\tools"
   .\deploy_to_handheld.ps1 -Logcat
   ```
   该脚本自动安装 `Fallout2-Handheld-HF162D-v<VERSION>-arm64.apk` 并推送 `zz_hf162d_handheld_fix.dat`、`mods_order_handheld.txt`（重命名为 `mods_order.txt`）及 `handheld_overlay/` 覆盖层（含 `handheld_guide.txt`）。
