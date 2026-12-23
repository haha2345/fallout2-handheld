# 辐射 2 HF 1.6.2D 安卓掌机版构建、验证与部署报告（`v1.3.3`）

> **当前版本**：`v1.3.3`（`versionName=1.3.3`, `versionCode=10103003`；完整更新明细与截图见 [CHANGELOG.md](../CHANGELOG.md)）
>
> **目标设备形态**：5.5 英寸 `1920×1080`（16:9 横屏）内置实体手柄安卓掌机（基线曾于 Retroid Pocket 6 / Android 13 实测）、`4:3`/`3:2` 小屏掌机（`640×480` / `720×960` / `1440×1080` / `1440×960` Android 15 模拟器实测）及 Android 16 3K 平板（联想拯救者 Y700 2025 `3040×1904 @ 440dpi` 实测）
> **构建架构**：`arm64-v8a`（NDK `27.3.13750724` / CMake `3.22.1` / AGP `8.7.3` / Gradle `8.9`）
> **当前验证范围**：**`v1.3.3`（三大立项：废土主角修改器六大分区 / 国内极速免费 OTA 后台断点续传 / 游戏内三标签完整报错诊断中心与零成本一键直发 `woden3702@gmail.com`）已通过 WSL2 `ASan+UBSan` `ce_unit_tests` `26/26`（新增 `diagnostic_sanitizer_test`）、Android Gradle JVM 单测 `112/112`（含 `ServerSocket` 回环 HTTP 测试）、3 项独立 `javac` CI 兼容性测试（`GameLanguageTestMain`、`UpdateReleaseCompatibilityTestMain`、`FeedbackClientCompatibilityTestMain`）、Cloudflare Worker + Pages 国内免代理直连真实 GZIP 邮件直发验证（`#F2-261222-511CE8` / `#F2-261222-0FD612`）、三语 `ce.msg` `946` 条对齐零缺字校验（繁体 CP950 零新增 `0x7D`）、Android 15 模拟器 `16:9` & `4:3` 端到端与 6 张归档截图目视验收，以及 `verify_release.py --require-sha256` 正式验签归档**。

---

## 一、核心交付产物清单

| 产物 | 路径 | 规格与校验状态 |
| :--- | :--- | :--- |
| **Release ARM64 APK** | `releases/Fallout2-Handheld-HF162D-v1.3.3-arm64.apk` | `v1.3.3`（`10103003`），APK Signature Scheme v2 正式证书验签与 `ce.dat` 全量对账通过；精确字节数与下载见 [GitHub Releases](https://github.com/haha2345/fallout2-handheld/releases) |
| **APK SHA-256 校验文件** | `releases/Fallout2-Handheld-HF162D-v1.3.3-arm64.apk.sha256` | LF 格式标准侧车校验文件，由 `build_apk.ps1` 自动生成并经 `verify_release.py --require-sha256` 核验 |
| **HF 1.6.2D 掌机兼容修复 DAT** | `releases/zz_hf162d_handheld_fix.dat` | `498,745` 字节，75 个条目（新增置顶 RPU 权威 `data\quests.txt`，通过 DAT2 排序 + zlib 解压校验） |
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

9. **`v1.2.0` — 第三阶段人体工学重构、全操作闭环与实时任务日志（详见 [PHASE3_ERGONOMICS_UX_AND_QUEST_LOG_PLAN.md](PHASE3_ERGONOMICS_UX_AND_QUEST_LOG_PLAN.md)）**：
   - **手柄技能与目标瞄准闭环（`touch_controls.cc`, `exploration_ux.cc`, `touch_hud.cc`）**：直控模式下进入 `GAME_MOUSE_MODE_USE_CROSSHAIR` 时自动切入临时战术准星覆盖态并支持智能初筛吸附（包含 `gDude` 本人及伤员/门箱/陷阱/NPC）、十字键 `◀/▶` 循环切目标、`A` 施放、`B` 取消、智能开锁条 `X` 键直开与底部独占提示条；
   - **实时废土任务追踪器与四态日志（`quest_tracker.{h,cc}`, `pipboy.{h,cc}`, `mui_pipboy.cc`, `mui_worldmap.cc`, `lan_save_transfer.cc`）**：引入静默基线快照 `questTrackerSyncBaseline()` 与增量轮询 `questTrackerPollTransitions()`，新增接取/完成 CRT 通知横幅、Pip-Boy 四态日志（`进行中 / 已完成 / 全部 / 按地区`、`LT/RT` 切页、`X`/触控星标置顶最多 3 条）、`LB` 轮盘《任务日志》入口、`Select` 区域情报卡跨城追踪与大地图闪烁追踪靶标；扩展数据存 `SLOTxx/handheld_meta.ini` 并随局域网扫码 ZIP 同步；
   - **双轮盘单页 ≤8 扇区与快拨手势（`mui_radial.{h,cc}`, `touch_hud.cc`）**：剥离 5 项低频设置，取消分页与硬编码 `U"More"`（改用 `ce.msg` ID `1615`），支持“按住肩键 + 推摇杆 + 松开触发”快拨流与“轻点驻留 + `A` 确认”双模手势；
   - **HUD 热区、背包、交易与控制中心闭环（`hud_layout.cc`, `combat_tactics.cc`, `gamepad_input.cc`, `mui_inventory.cc`, `inventory.cc`, `exploration_ux_policy.{h,cc}`, `mui_barter.cc`, `mui_preferences.cc`）**：四角热区 `42 dp` / 武器模式 `36 dp` 实高+Hit-Slop / 结束回合 `94×38 dp`、中央浮卡互斥锁、三档 HUD 预设、战斗 `B` 键纯移动悔棋、菜单与玩法改键作用域分离；背包三槽预设解耦存/换装与右栏底部常驻 `[锁定/废品/轮盘]` 工具条、`handheldAllowedLockedSaleCount()` 保底锁定；交易台双层宽按钮与 `22 dp` 手柄实时检视条；控制中心顶层单级全宽布局与即时保存契约；
   - **引擎渲染/命中底层修复与本地化校验（`object.cc`, `ce.msg`, `quest_tracker_test.cc`）**：修复 `objectsInit()` / `_obj_offset_table_init()` 在超大逻辑缓冲下的六角晶格周期偏移与 `ignoreBounds=true` 初始化缺陷；三语 `ce.msg` 新增 `1615..1674` 共 60 条词条（总计 733 条全对齐，`MiSans-Medium.ttf` 零缺字）；`ce_unit_tests` 扩充至 `20` 项。

---

## 三、`v1.3.0`、`v1.2.1` 与 `v1.2.0` 构建、离线验签与实景回归摘要

### 3.0 `v1.3.0` 五大核心升级、Android 15 模拟器全链路复测与 WSL2 实景验收

- **五大特性与真机修复落地**：
  1. **Pip-Boy 2000 复古磷光绿 CRT 主题与三主题统一切换**（`mui_skin.{h,cc}`, `mui_draw.{h,cc}`, `mui.cc`, `mui_radial.cc`, `settings.{h,cc}`, `game_config.cc`）：支持 `现代简绿 / 1998 工业风 / Pip-Boy 复古绿` 实时切换与旧配置 `industrial_skin` 自动迁移（全仓 `settings.handheld.industrial_skin` 引用清零）。
  2. **4:3 / 3:2 紧凑掌机适配、Android 实时密度保底与三档 UI 缩放预设**（`MainActivity.java`, `hud_layout.cc`, `mui_screen_plan.{h,cc}`, `mui_inventory.cc`, `mui_barter.cc`, `mui_character.cc`, `mui_game_dialog.cc`, `mui_options.cc`, `touch_hud.cc`, `exploration_ux.cc`）：引入 `MainActivity.getDisplayDensity()` JNI 查询与 `density <= shortPx / 320.0f` 短边保底，全仓统一物理像素下限 `muiMinTouchPx` / `muiMinCjkTextPx`（控制中心「5.5 寸显示与字体」保留 `85% / 100% / 115%` 三档预设）；`4:3`/`3:2` 下背包（`[装备 | 详情]` + `MuiIcon::Rotate` + 窄屏过滤栏与槽位防溢）、交易（`[背包 | 商人]`）、角色（`[详情]` 抽屉 + 右栏数值防重叠）、页签防裁切与探索 HUD `2×2` 工具栏/避让小地图全部零重叠。
  3. **存档直接覆盖与对比二次确认**（`mui_loadsave.cc`, `loadsave.{h,cc}`, `quest_tracker.{h,cc}`）：支持直接覆盖手动与快速/自动存档及快速档转正，`OverwriteConfirmScreen` 展示原/新存档对比并将 `[取消]` 设为默认焦点、`[确认覆盖]` 标红。
  4. **控制中心内置金手指系统**（`cheat_controller.{h,cc}`, `mui_cheats.{h,cc}`, `mui_preferences.cc` 及引擎安全钩子）：入口严格限定于控制中心「手柄与操控」（0 轮盘/暂停菜单项），提供战斗/属性/物资/持续四页签与不污染 `SAVE.DAT` 的配置持续开关。
  5. **2–4 GiB Zip64 导包修复、导入完成引导与三语对齐**（`import_archive.cc`, `ImportActivity.java`, `activity_import.xml`, `ce.msg`）：修复非溢出 32 位 EOCD 前置 Zip64 记录导致 `broken zip directory` 报错的问题；导入完成持久展示安装体积/目标路径/删包与防卸载提醒，支持 `640×480` 矮横屏自适配滚动及按 `B`/返回直接进入 `MainActivity`；三语 `ce.msg` 对齐至 **797** 条（`MiSans-Medium.ttf` 零缺字）。
- **Android 15 模拟器（`emulator-5554`, `x86_64`, `zh-Hans-CN`）全链路实测矩阵**：
  - **官方 `3.05 GB` Zip64 整合包导入**：实测挑选并解压 `Fallout2_HF162D_Package.zip`（`8,971` 条目，`3.4 GB`），验证 `1080×2400` 与 `640×480 @ 240dpi` 导入完成页完整滚动且按 `KEYCODE_BUTTON_B` 直接进入 `MainActivity`；
  - **多比例高 DPI 实机交互**：验证 `1080×2400 @ 420dpi`（`16:9` 控制中心切 Pip-Boy 复古绿、85%/100%/115% 缩放、四页签内置金手指实操、直接覆盖取消保护与确认重读、声纳雷达轮盘）、`1440×960 @ 400dpi`（`3:2` 紧凑 2 栏交易）、`960×720 @ 320dpi` 与 `640×480 @ 240dpi`（`4:3` 探索 HUD、背包与角色页签零重叠）；`adb logcat -d` 全程 `0` 崩溃/ANR/JNI 异常。
- **WSL2 `ASan+UBSan` 单元测试**：`ctest --test-dir out/build/linux-asan --output-on-failure` 通过 **`22/22`**；`python3 tests/script_serialization_test.py`（`2,328` save/parse + `608` reader）与 `python3 -B -m unittest discover -s os/web -p "test_*.py"`（`21` tests: `18 passed, 3 skipped`, `0 failed`）全部通过。
- **Android JVM 测试**：`GameLanguageTestMain` / `UpdateReleaseCompatibilityTestMain` 输出 `ok`，`.\gradlew.bat --no-daemon :app:testDebugUnitTest -PEXCLUDE_NATIVE_LIBS=true` `BUILD SUCCESSFUL`（`10` suites, `95` tests: `94 passed, 0 failed, 0 errors, 1 skipped`）。
- **多分辨率实景仿真验收（WSLg Offscreen `ASan+UBSan` · HF 1.6.2D）**：
  - `handheld_v130_functional_e2e`（`1920×1080 @ 2.5`）、`handheld_v130_4x3_e2e`（`640×480 @ 1.5`）、`handheld_v130_3x2_barter`（`1440×960 @ 2.25`）、`handheld_v130_cfg_mig`、`handheld_v130_16x9` 与 `handheld_v130_4x3_inv` 全部 PASS（覆盖高 DPI 像素高度断言、金手指开关/数值/套装/持续开关、`SAVE.DAT` 纯净度、覆盖取消与中文覆盖、快速档转正、`industrial_skin` 迁移、背包拖拽无抖动与 `[详情]` 抽屉开关）；
  - 6 张实景验收截图已归档至 [docs/screenshots/v1.3.0/](screenshots/v1.3.0/) 并嵌入 [CHANGELOG.md](../CHANGELOG.md)。

### 3.1 `v1.2.1` P0 专项修复、系统优化与全量本地仿真

- **P0 修复与系统优化清单**：
  - 交易 `~5s` 临时数组膨胀防崩（`inventory.cc` / `game_dialog.cc` 模态循环 `DeleteAllTempArrays()` 与 `gBarterPartyTargets` 静态副本）及未清理原版 HF 1.6.2D 直装防护（`sfall_ext.{h,cc}` 自动跳过 `InventoryFilter.dat` / `F2MechanicsMiniRework.dat`、剥离 `;`/`#` 行内注释；`sfall_metarules.cc` 拦截未补丁 `glochkzf` `signal_close_game`）；
  - 背包书籍阅读与双布局 `[穿戴 / 使用]` 统一按钮（`inventory.cc` / `mui_inventory.cc` / `item.cc`）；
  - 离开地图容器内定时炸药防误伤队友与防跨图进战（`queue.cc` / `actions.{h,cc}` / `map.cc` / `scripts.{h,cc}`）；
  - 双通道手柄 `250 ms` 去重、弹窗/主菜单淡入后 `150 ms` `A`/`B` 防连击穿透保护（`gamepad_input.cc` / `mui_focus.{h,cc}` / `mui.cc` / `mainmenu.cc`）；
  - 纯触屏瞄准底端 `[× 取消]`、原版模态弹窗右上角 `[← 返回]`、交易界面 `[← 返回]`（`touch_hud.cc` / `mui_game_dialog.cc`）及 `walk_when_sneaking = true`（`settings.h`）；
  - 3K `SHARP` 预放大/合成纹理上限与两级直绘兜底（`world_view.cc`）、Android `"opengles2"` 渲染优先（`svga.cc`）及 `SDL_GetPerformanceCounter()` 分段限帧（`fps_limiter.cc`）；
  - 控制中心 `LT/RT` 切页、交易检视条 UTF-32 安全截断、任务追踪器 GBK/UTF-8 兼容、`Fallout 2 Handheld` 应用名与定制废土掌机图标。
- **WSL2 `ASan+UBSan` 单元测试**：`ctest --test-dir out/build/linux-asan --output-on-failure` 通过 **`21/21`**（新增 `tests/p0_regressions_test.cc`，验证潜行默认开关、Mod 注释解析与过滤、SDL 虚拟手柄双通道去重与 150ms 弹跳保护）；
- **WSLg `ASan+UBSan` HF 1.6.2D 全量实景回归（10 组运行 `10/10` 退出码 `0`）**：
  - 在未打手持补丁 `raw_hf162d`（`854×480`）跑通 `handheld_p0_raw_barter_books`（确认跳过 x86-incompatible Mods、阅读《急救指南》涨技能并消耗、交易驻留 405 帧回收临时数组、`dialog.tab.back` 切回对话）；
  - 在已打补丁 `patched_hf162d`（`854×480`）与 `patched_3k`（`2560×1600`）双分辨率跑通 `handheld_p0_bomb_sneak_touch_gpu`（潜行保持、触控 `hud.cancel_target`、`hud.vanilla_modal_back`、`WORLD_VIEW_FILTER_SHARP` 3K 合成与离图容器炸药 0 伤/0 进战），跑通无 `--dev-new-game` 启动的 `handheld_p0_mainmenu_gamepad_bounce`（设定按 `B` 后紧随 `A`+`RETURN` 稳留主菜单）及全部 6 项既有 `handheld_*` 回归剧本；6 屏 `v1.2.1` 验收截图归档于 [docs/screenshots/v1.2.1/](screenshots/v1.2.1/)。
- **尚未覆盖的真机硬件环境**：本地 WSLg 采用 `LIBGL_ALWAYS_SOFTWARE=1` 软件渲染及虚拟手柄事件，**RP4 Pro、骁龙 8 Elite 及拯救者 Y700 等 3K 平板真机尚未实测**，需待后续社区真实设备反馈确认。

### 3.2 `v1.2.0` 构建与历史自动化基线结果

- **Android ARM64 Release**：`tools\build_apk.ps1 -Variant Release -Abi arm64-v8a` -> `BUILD SUCCESSFUL`（正式签名证书指纹 `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`）；
- **`verify_release.py --require-sha256`**：14/14 项检查全部 `[PASS]`（APK Signature Scheme v2 + 证书指纹 pin、`.apk.sha256` 侧车一致、`aapt2` 清单非 debuggable、ELF64 AArch64 `.so` 校验、43/43 `assets/ce.dat` 全量非空对账、`MiSans-Medium` 29,571 字形 / 733 条三语 `ce.msg` / 19 章攻略 0 缺字、74 条目 DAT2 与 7 个 GBK INI）；
- **脚本序列化与 Web Python 回归**：`python3 tests/script_serialization_test.py` **PASS**（2,328 save/parse + 608 reader 用例）；`python3 -B -m unittest discover -s os/web -p 'test_*.py' -v` **OK**（21 项：18 passed, 3 skipped，因本地未运行 Emscripten Web 构建跳过 3 项浏览器端运行测试）；
- **Android JVM / Gradle 单元测试**：JDK 17 独立回归 `GameLanguageTestMain` 与 `UpdateReleaseCompatibilityTestMain` 均输出 `ok`；`.\gradlew.bat testDebugUnitTest` **BUILD SUCCESSFUL**（10 个测试套件共 95 项：94 passed, 0 failed, 0 errors, 1 skipped in `RealGamesTest`）；
- **仓库卫生检查（CI `tools-check` 镜像）**：`VERSION` 与 `engine/VERSION` 严格同步，所有 `tools/*.py` AST 与 `py_compile` 全部通过，`verify_release.py --help` 正常。

### 3.3 `v1.2.0` 既有 6 组 WSLg 剧本基线明细

在 WSL2 WSLg 环境（`ASan + UBSan`、`ASAN_OPTIONS=detect_leaks=0 LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy`，挂载真实 HF 1.6.2D + 28 Mods + `ce.dat` + `handheld_overlay` 隔离沙盒）下，6 组端到端自动化剧本 **6/6 全部通过**（`exit=0`，0 ASan/UBSan 报错）：

1. **`handheld_skill_gamepad`**（exit `0`）：`handheld_skill_gamepad PASS (targetables=3, cycled=1)` — 验证直控模式下进入技能准星态、十字键切换目标、`A` 键施放与 `B` 键取消闭环；
2. **`handheld_quest_lifecycle`**（exit `0`）：`handheld_quest_lifecycle PASS (gvar=9, key=1019692599)` — 验证基线静默、GVAR 跃迁触发新接/完成通知、`QuestTracker` 置顶排序与大地图城市标联动；
3. **`handheld_inv_barter_ergo`**（exit `0`）：`handheld_inv_barter_ergo PASS (s0.left=4, s1.left=7, offeredKnives=1)` — 验证背包三槽预设不覆盖、焦点定位、`handheldAllowedLockedSaleCount` 保底锁定放行多余武器并在 `ARTEMPLE.MAP` 克林特交易台完成上桌验证；
4. **`handheld_combat_undo_b`**（exit `0`）：`handheld_combat_undo_b PASS (originTile=17488, postActionTile=18091, originAp=14)` — 验证战斗纯移动后 `B` 键一键退回起点并全额返还 AP、执行攻击动作后悔棋快照立即失效；
5. **`handheld_combat`**（exit `0`）：`handheld_combat PASS (previewed=1, moveTile=18091, totalAp=7, medCost=4)` — 验证走近攻击只读预演、动态快捷医疗 AP 消耗及攻击触发；
6. **`handheld_controls`**（exit `0`）：`handheld_controls PASS (zoomSettingPreserved=1.000)` — 验证临时战术放大镜不污染 `settings.world_view.zoom`、手柄重置与图钉路径沙盒隔离。

> 实景排查记录：测试过程中排查出 `engine/src/object.cc`（`objectsInit` 与 `_obj_offset_table_init`）在超大视口逻辑缓冲超出 `200×200` 地图边界时 `_offsetTable[0/1]` 未正确初始化的隐患，已通过六角晶格周期平移至中心与 `ignoreBounds=true` 修复并纳入最终构建。

### 3.3 Retroid Pocket 6（`Android 13` / `1920×1080`）`v1.2.0` 实体掌机真机复验

- **运行环境与日志核验**：部署至 Retroid Pocket 6 保留玩家游戏资产与存档实测，`debug.log` 与 `session_latest.log` 确认从内部存储 `/data/data/io.github.imbaner.fallout2ce/files/ce.dat` 加载 `MiSans-Medium.ttf`、`Build: F2 Touch 1.2.0 · Android 13` 及自动滚存 `SLOT996` 正常读档；`logcat` 全程 **0 `SIGSEGV`/`SIGABRT`、0 Java/JNI 异常、0 `avc: denied`**。
- **全功能真机逐项复测与即刻修复**：
  - 验证控制中心单级全宽展开、三档 HUD 预设切换与无失效 `[应用]` 按钮；
  - 验证 `LB` 8 扇区系统轮盘（实机发现第 7 扇区长标题截断问题，已在 `src/touch_hud.cc` `touchHudOpenSystemRadial` 调整为简洁本地化 `设定`/`Settings` 标签并重编复测通过）；
  - 验证医生/医疗技能瞄准覆盖态自动吸附队友并独占显示底部手柄提示条；
  - 验证 Pip-Boy 四态任务日志、`LT/RT` 切换与置顶追踪（实机发现 `src/mui_pipboy.cc` `drawQuestCardsList` 中 `cardId` 先于 `pinId` 注册导致触控点击 `[☆ 追踪]` 被卡片吞没的问题，调整为优先检测 `pinId` 并抑制卡片误高亮，重新打包上机实测触控点按 `[☆ 追踪]` 与十字键导航均即时切换为 `★ 追踪中`）；
  - 验证背包三槽预设、底部常驻 `[锁定防丢 | 标为废品 | 轮盘]` 工具条与交易台双层宽按钮 + `22 dp` 手柄实时检视条；
  - 以上 6 屏无遮挡 `1920×1080` 实机截图已归档至 [docs/screenshots/v1.2.0/](screenshots/v1.2.0/) 并嵌入 [CHANGELOG.md](../CHANGELOG.md)。

### 3.4 `v1.1.1` 与 `v1.1.0` 历史基线摘要

- **`v1.1.1`（`versionCode=10101001`）**：完成内部 `ext4/f2fs` 存储迁移脱离 FUSE、10+ 项文件兼容修复、673 条三语 `ce.msg` 对齐、`ce_unit_tests` `19/19`、Retroid Pocket 6（Android 13）与 Android 15 平板（`DiPad150` / `3096×2064`，17+ 屏全链路与 LAN 二维码传档 `HTTP 403/400/200` 校验）实测。

#### `v1.1.0` 历史基线构建与验证详情

- **历史版本快照**：`v1.1.0`（`versionCode=10101000`）本地构建 APK（`10,070,517` 字节）与 `verify_release.py` 全量验收记录保留如下：

1. `[PASS] APK Signature Verified`：`apksigner verify --verbose --print-certs` 验证 `APK Signature Scheme v2: true`（非 `Android Debug` 临时证书）；
2. `[PASS] ELF64 AArch64 & Version verified`：
   - `lib/arm64-v8a/libfallout2-ce.so`（`6,755,248 bytes`，`ELF64 LE EM_AARCH64`，内嵌 `v1.1.0` 版本号与 `VERSION` 文件同步校验通过）
   - `lib/arm64-v8a/libfallout2-import.so`（`803,920 bytes`，`ELF64 LE EM_AARCH64`）
3. `[PASS] Bundled CJK fonts verified`：`assets/ce.dat/fonts/cjk/` 完整内置 `MiSans-Medium.ttf`（`29,571` 字形）、`MiSansLatin-Medium.ttf`（`1,336` 字形）、`MiSansLatin-Demibold.ttf`、`MiSans-LICENSE.txt`、`font.ini`，且 **0 个 `NotoSans*` 残留文件**；
4. `[PASS] ce.msg & Bundled Walkthrough verified`：267 条掌机 UI 字符串（ID `1300..1614`）在简/繁/英三语全部齐备，内置 19 章攻略（`17,863` 字）在 `MiSans-Medium.ttf` 中 **缺失字形数均为 0**；
5. `[PASS] DAT fix pack verified`：`zz_hf162d_handheld_fix.dat` 共 74 条目严格满足 `db.cc` ASCII 大小写不敏感二分查找顺序、zlib 全部解压正常、`scripts\glochkzf.int` 偏移 `340..348` 已打上无条件跳转补丁（`c001000001de8004`，跳过启动强退分支）、64 个中文 `.msg`（`text\chs\*`）在 `MiSans-Medium.ttf` 缺失字形数为 0，且 `mods_order_handheld.txt` 已启用 `WM_CHS_v0.5.dat` / `DOGMET.dat` / `Z_UP_video.dat` / `D_car.dat`；
6. `[PASS] Physical GBK INI overlay verified`：`releases/handheld_overlay/` 下 7 个 `.ini` 文件均无 UTF-8 BOM 且通过 GBK 严格校验。

### 3.5 WSL2 Linux 早期 `ASan+UBSan`、CJK 与实景集成测试基线

1. **WSL2 5 项独立 CJK/语言测试**：`cjk_charset_test`、`cjk_font_coverage_test`（`MiSans-Medium.ttf`）、`chinese_ui_localization_test`、`cjk_font_pack_test`、`game_language_test` 全部输出 `ok`；
2. **`tests/script_serialization_test.py`**：`PASS: 2328 save/parse cases` + `PASS: 608 reader cases`；
3. **WSL2 `out/build/linux-asan`（`-fsanitize=address,undefined -fno-omit-frame-pointer`）单元测试**：完整引擎 `fallout2-ce` 与 `ce_unit_tests` 编译通过，`ctest --output-on-failure` **12/12 全部通过**（`save_catalog_test`、`sound_tempo_test`、`file_tree_test`、`platform_compat_test`、`dfile_test`、`mui_screen_plan_test`、`autosave_ring_test`、`gamepad_math_test`、`combat_tactics_logic_test`、`crash_archive_policy_test`、`exploration_ux_policy_test`、`sfall_global_vars_test`）；
4. **WSL2 WSLg `ASan+UBSan` 实景集成测试（`--dev-skip-opening-movies --dev-new-game`，加载 HF 1.6.2D + 28 Mods + `ce.dat` + `handheld_overlay`，`ASAN_OPTIONS=detect_leaks=0 LIBGL_ALWAYS_SOFTWARE=1`）**：
   - `firstmap`（exit 0）：验证世界加载、`MiSans-Medium.ttf` 启用、触控与缩放正常（`zoom 1.850`, `227` 非循环调色板色表就绪）；
   - `handheld_combat`（exit 0）：验证敌我开战、`combatTacticsPreviewApproach` 只读无副作用（`previewed=1, moveTile=18091, totalAp=7, medCost=4`）、`EndTurnConfirmState` 状态机及真实触发 `combatTacticsAttack`；
   - `handheld_autosave`（exit 0）：验证写入手工档 Slot 1 后异步 `AutoSaveReason::MapEnter` 落盘 `[AUTO] Map #1` 至末尾滚存槽（0-based `995` / `SLOT996`）、15s 防抖冷却生效且未污染手工档，并调用 `lsgLoadGameFromSlot(995)` 成功回读游戏状态；
   - `handheld_controls`（exit 0）：验证 `worldViewSetTemporaryZoom(2.5f)` 后 `settings.world_view.zoom` 未被污染（保持 `1.000`）、`gamepadResetState()` 与 `explorationUxResolvePinsPath()` 正常。
   - **以上 4 项全程 0 ASan 内存越界/UAF 报错、0 异常崩溃**（仅上游 `.int` 脚本存在与本次无关的 sfall opcode 8202 提示）。

### 3.6 Android Java / JVM 单元测试说明

- **Java CLI 回归**：`GameLanguageTestMain` 与 `UpdateReleaseCompatibilityTestMain` 均输出 `ok`（更新源指向 `haha2345/fallout2-handheld`）。
- **Android Gradle 单元测试**：`.\gradlew.bat --no-daemon :app:testDebugUnitTest -PEXCLUDE_NATIVE_LIBS=true` 在 Linux CI 与 Windows 宿主机下均全量通过（10 个测试套件共 95 项：`94 passed, 0 failed, 0 errors, 1 skipped` in `RealGamesTest`，其中 `GameSavesTest` 15/15 项在修复覆盖重命名兼容后已在 Windows NTFS 宿主机通过）。

---

## 四、Android 15 平板真机实测与部署指南

1. **Android 15 平板真机实测已通过项目**：
   - 导入完整 HF 1.6.2D + 28 Mods + 修复包后的启动、主菜单、四页签控制中心、神殿开荒；
   - 背包装备长矛与切换武器模式、真实战斗（巨蚁交战、Approach & Attack 绿色虚线路径预演、柱后红色透视剪影、VATS 绿线人体靶框部位瞄准击杀）；
   - Skilldex、潜行、物品高亮、区域信息卡、克林特对话 + 历史回看 tab + 四区交易界面 + 径向轮盘；
   - 新版关于页面（`woden3702@gmail.com` + 分享日志 + 离线日志路径）、问题回报弹窗及系统分享面板（`diagnostic_*.log` 双写至私有与 `Android/media/` 目录，无 `FileUriExposedException` 或原生崩溃）；
   - **`v1.1.0` 新增特性真机全链路实测**：主菜单 `v1.1.0` 徽标与原有存档无缝读取、右上角实时雷达小地图点按呼出彩色分类全自动地图、Pip-Boy 19 章内置攻略排版渲染（0 缺字）、背包三套装备预设栏与物品锁/废品角标、可视化手柄按键图解与改键页、战斗纯移动 `撤销移动 (+5 AP)` 触控瞬移归位与 AP 退还、以及局域网二维码无线扫码传档（PIN 鉴权、单槽/全槽含 `proto/` 子目录 `.zip` 下载与上传回环校验，全程 0 崩溃）。
2. **后续长流程体验与回归建议**：
   - 物理手柄双通道与 `LB`/`RB` 双轮盘闭环已于 `v1.2.0` 在 Retroid Pocket 6（Android 13）完成实机复验；后续重点关注繁体中文（`cht`）压缩包全流程与多端跨城追踪传档长流程体验。
3. **快速部署命令**：
   ```powershell
   Set-Location "<REPO_ROOT>\tools"
   .\deploy_to_handheld.ps1 -Logcat
   ```
   该脚本自动安装 `Fallout2-Handheld-HF162D-v<VERSION>-arm64.apk` 并推送 `zz_hf162d_handheld_fix.dat`、`mods_order_handheld.txt`（重命名为 `mods_order.txt`）及 `handheld_overlay/` 覆盖层（含 `handheld_guide.txt`）。
