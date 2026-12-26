# 版本更新记录（Changelog）

本项目版本与 Git 标签严格遵循 **`vMAJOR.MINOR.PATCH`**（每次发布递增 `PATCH`，[VERSION](VERSION) 与 [engine/VERSION](engine/VERSION) 保持完全同步）。每次版本更新均在此归档更新明细与对应版本的实机功能截图，最终安装包体积、SHA-256 校验和与 `.apk.sha256` 侧车文件统一发布于 [GitHub Releases](https://github.com/haha2345/fallout2-handheld/releases)。

---

## v1.3.4 (2026-12-25)

本版本聚焦 **社区实机报错集中清零与诊断加固**：基于 `v1.3.1 ~ v1.3.3` 收集的 26 份真实玩家崩溃/卡死报告完成了全量符号化定位，彻底修复 **3 处原版无 Mod `P0` 崩溃**、**`v1.3.3` 全部 11 条中文 `.msg` 对话强退（`exit 1+native-crash`）**、**全部 3 条失焦误报卡死（`focus paused`）** 以及 **Android Tombstone 堆栈丢失问题**，并在 [README.md](README.md) 中新增玩家交流 QQ 群 **`1141653394`**。

### 核心更新与修复

1. **【P0-1】察觉专长（Awareness）查看目标 `snprintf` 崩溃修复（`proto_format_safe.h` / `proto_instance.cc`）**
   - 修复 `#F2-261225-4EF4BC`（原版繁体无 Mod 红镇仓库 `SIGSEGV fault=0xc`）：`objectExamineFunc()` 中 `format[80]` 拼接 `#535/#536/#537` 与 `#547` 易截断且繁体译文 `%d/%s` 语序与英文不同，导致整数弹药数被当作 `%s` 指针解引用。
   - 新增头文件 [engine/src/proto_format_safe.h](engine/src/proto_format_safe.h) 实现 `formatLocalizedMessageSafe()` / `formatProtoMsg()`（按整数/字符串独立类型游标取参，拦截 `%n`/`%p`/截断 `%`/空指针），将 `format` 扩至 `256` 字节，并全量替换 `objectLookAtFunc()` 与 `objectExamineFunc()` 内全部 11 处本地化 `snprintf`。

2. **【P0-2】地图边缘地板渲染光照越界崩溃修复（`tile.cc` / `light.cc`）**
   - 修复 `1a2a3c101ef29ed7`（原版无 Mod `NAVARRO.SAV` 边缘 `SIGSEGV SEGV_ACCERR`）：修正 `tileRenderFloorsInRect()` 中 `if (minX >= gSquareGridHeight)` 笔误并完整钳制 `minX/maxX/minY/maxY`；`lightGetTileIntensity()` 钳制下限 `>= 0`；`tileRenderFloor()` 补齐窗口缓冲边界、`_intensity_map` 下标越界回退 `_dark_trans_buf_to_buf()` 及 `intensityColorTable` 查表索引 `[0, COLOR_COUNT - 1]` 钳制。

3. **【P0-3】战斗动画结束空指针解引用崩溃修复（`combat.cc`）**
   - 修复 `1a298fa3bc614b80`（原版无 Mod 战斗 `SIGSEGV fault=0x50`）：在 `_combat_anim_finished()` 中对 `_main_ctd.attacker` 及 `_scr_end_combat()` 中的 `gDude`/`attacker` 补齐空指针保护，杜绝 `_apply_damage()` 后对空 `attacker` 解引用 `combat.results`。

4. **【P1-1】中文 `.msg` 自愈加载与彻底移除对话缺文本 `exit(1)`（`message.{h,cc}` / `scripts.cc` / `game_dialog.cc`）**
   - 修复 Sonora（`沙利文`）与 FO1in2（`罗仑佐`）共 **11 条** `v1.3.3` `exit 1+native-crash` 崩溃：将 `MESSAGE_LIST_ITEM_FIELD_MAX_SIZE` 从 `1024` 扩至 `4096`，超长字段安全截断（不劈开双字节 DBCS）并继续消费至 `}`；`messageListLoadInLanguage()` 失败时依次清残余、按 `MessageDbcsMode::None` 重试（兼容无 BOM 的 UTF-8 中文 `.msg`）、再回退 `text\english\...`；`scriptsGetMessageList()` 补齐越界校验、失败清理及脚本报错上报；移除 `game_dialog.cc` 全部 4 处 `exit(1)` 强杀并改为非致命 `"Error"` 回退与日志记录。

5. **【P1-2】失焦 `focus paused` 误报卡死弹窗修复（`error_report.cc` / `HangWatchdog.java` / `MainActivity.java`）**
   - 修复 `v1.3.3` 全部 **3 条**卡死报告（`#F2-261225-B8C81D`、`#F2-261223-338EF5`、`#F2-261223-9A8F7E`）：下拉通知栏/游戏助手/悬浮窗触发 `onWindowFocusChanged(false)` 停帧但未触发 `onPause()` 导致 20 秒后误弹无响应。现已在 `MainActivity.onWindowFocusChanged()` 中失焦即停看门狗并隐藏弹窗、获焦且 `activityResumed` 时重置计时，同时在 `nativeWatchState()` 与 `HangWatchdog.java` 新增 `PAUSED_BIT` 原生失焦保护。

6. **【P1-3】无应用帧崩溃自动合并 Android Tombstone 堆栈（`diagnostic_sanitizer.h` / `error_report.cc`）**
   - 修复 `#F2-261223-A78D17` 等报告主栈缺失应用帧时跳过 `TombstoneReader` 兜底的问题：新增 `diagnosticStackHasAppFrames()` 与去重合并的 `mergeCrashStacks()`，仅捕获信号头或系统帧时自动追加 Android 系统 Tombstone 堆栈并同步刷新 `crash_latest.log`。

7. **社区入口与单元测试回归**
   - [README.md](README.md) 新增玩家交流 QQ 群 **`1141653394`** 并同步版本号与离线反馈渠道说明。
   - **回归验证**：WSL2 `ASan+UBSan` 全量构建（`224/224` 目标含 `fallout2-ce`）与 `ce_unit_tests` **`26/26`** 通过（扩充 `diagnostic_sanitizer_test` 与 `message_dbcs_test`）；`script_serialization_test.py` 通过（`2,328` save/parse、`608` reader）；Android Gradle JVM 单测 **`12` 套件 / `113` 项**（`112 passed, 1 skipped, 0 failed`，含更新后的 `HangWatchdogTest`）；3 项独立 `javac` CI 兼容性测试通过；Android 15 模拟器 `16:9` 启动、进图与诊断中心截图目视验收通过。

### `v1.3.4` Android 15 模拟器（`16:9`）验收截图

| 主菜单（`v1.3.4` · 反馈入口与版本标识） | 游戏内实机渲染（克拉马斯·市中心） |
| :---: | :---: |
| ![v1.3.4 主菜单](docs/screenshots/v1.3.4/01_main_menu_v134.png) | ![v1.3.4 游戏内实机](docs/screenshots/v1.3.4/02_ingame_runtime_v134.png) |

| 三标签完整报错诊断中心（`v1.3.4`） |
| :---: |
| ![v1.3.4 完整报错诊断中心](docs/screenshots/v1.3.4/03_diagnostic_center_v134.png) |

---

## v1.3.3 (2026-12-23)

本版本一次落地三大独立立项：**内置「废土主角修改器」六大分区升级**、**国内极速免费 OTA 在线更新与后台断点续传**、以及 **游戏内三标签完整报错诊断中心与零成本一键直发开发者邮箱（`woden3702@gmail.com`）**。全部功能均已通过 **WSL2 `ASan+UBSan`（`26/26` C++ 单测含新增 `diagnostic_sanitizer_test`）**、**Android Gradle JVM 单测（`112/112`）**、**3 项独立 `javac` CI 兼容性测试**、**Cloudflare Worker + Pages 国内免代理直连真实发信验收** 以及 **Android 15 模拟器多比例（`16:9` / `4:3`）全链路回归与截图验收**。

### 核心更新与修复

1. **内置「废土主角修改器」六大分区升级（`cheat_controller.{h,cc}` / `mui_cheats.cc` / `critter.{h,cc}` / `perk.{h,cc}` / `item.{h,cc}` / `combat.cc` / `worldmap.{h,cc}`）**
   - **严格限定主角（`gDude`）作用域**：绝不影响队友或 NPC；支持在控制中心顶栏与游戏暂停菜单快捷打开（默认关闭，按需开启）。
   - **六大功能页签**：① **状态**（一键回满 HP/AP、清毒、清辐、解除全部部位残废）；② **属性**（`S.P.E.C.I.A.L.` 基础七围直调）；③ **技能**（18 项技能数值与特长 Tag 切换）；④ **专长**（119 项常规专长 / 植入体 / 特征等级增减与「已拥有」筛选）；⑤ **声望物资**（业报声望、瓶盖、经验值、角色等级、最大负重加成及常用物资发放）；⑥ **无痕开关**（新增主角无限弹药与无限汽车能源，连同无限负重/无限 AP/上帝模式/95% 必中共 6 项仅存配置文件、零污染原生 `SAVE.DAT`）及基于会话快照的 **「撤回本次修改」**。

2. **国内极速免费 OTA 在线更新与后台断点续传（`UpdateRelease.java` / `UpdateDownloader.java` / `UpdateManager.java` / `UpdateFileProvider.java` / `app_update.{h,cc}` / `mui_update.cc` / `releases/ota_mirrors.json`）**
   - **多路 CDN 竞速与热更新镜像清单**：通过 4 路 jsDelivr CDN 动态拉取 `releases/ota_mirrors.json` 国内镜像列表，并发探活竞速选优并在故障时无缝切换备用线路；弹窗与后台进度条实时显示下载速度与线路标识（`国内加速` / `GitHub 直连`）。
   - **真断点续传与游戏内后台静默下载**：支持 `HTTP 206 Range` + `64 KB` 原子块对齐续传、`ETag` / `Last-Modified` 校验、随时暂停/继续/清除缓存；游戏进行中可在 `设置 → 关于` 开启后台低优先级（`THREAD_PRIORITY_BACKGROUND`）非阻塞下载，不掉帧不影响游玩；下载完成后经严格 SHA-256 校验，并保留「存档并返回主菜单后再安装」的安全护栏。

3. **游戏内三标签完整报错诊断中心与零成本一键直发邮箱（`diagnostic_sanitizer.h` / `error_report.{h,cc}` / `FeedbackClient.java` / `FeedbackManager.java` / `CrashLog.java` / `ProblemDialog.java` / `tools/feedback_relay_worker/` / `releases/feedback_endpoints.json`）**
   - **完整报错查看器（保留原始十六进制错误码）**：修复原 `cleanLine` 将 `0x8202` 等十六进制错误码脱敏为 `…` 的问题；升级 `ReportScreen` 为三标签诊断中心：**「摘要报告」**、**「完整脚本与日志」**（首屏直显 `0x...` 原始错误码与全部 Mod 加载顺序，支持查看 64 条唯一脚本报错、64 条近期事件及 `session_latest/prev.log`）、**「崩溃与卡死堆栈」**（完整显示 `crash_latest.log` / `hang_latest.log`）。
   - **零成本（\$0/月）国内直发 `woden3702@gmail.com`**：搭建 Cloudflare Pages（国内免代理直连主端点）+ Worker（备用端点）+ Google Apps Script → Gmail 双路免费转发器（服务端硬编码锁定收件邮箱，单 IP 限流、GZIP 解压、`256 KB` 上限拦截、工单号 `#F2-YYMMDD-XXXXXX` 回显），并支持 5 个分类标签、顶部「补充说明」输入框（修复弹窗按钮被底层页签拦截及点击穿透）、离线发件箱原子暂存与下次联网自动补发，以及 ANR/卡死系统弹窗一键直发。
   - **三处约定反馈入口与三语对齐**：新增主菜单右上角 **`[问题反馈]`**、暂停菜单 **`[问题反馈]`** 与控制中心顶部栏 **`[问题反馈]`**（不占用游戏 HUD 与轮盘）；简/繁/英 `ce.msg` 对齐扩充至 **946** 条（`MiSans-Medium.ttf` 零缺字，繁体 CP950 零新增 `0x7D` 尾字节冲突），`ce_unit_tests` 扩充至 **26 项**，Android JVM 单测扩充至 **112 项**。

### `v1.3.3` Android 15 模拟器（`16:9` / `4:3`）核心功能验收截图

| 废土主角修改器 — 专长 / 植入体 / 特征（`16:9`） | 废土主角修改器 — 6 项无痕运行时开关（`16:9`） |
| :---: | :---: |
| ![v1.3.3 废土主角修改器专长页](docs/screenshots/v1.3.3/01_protagonist_editor_perks_v133.png) | ![v1.3.3 废土主角修改器无痕开关](docs/screenshots/v1.3.3/02_protagonist_editor_runtime_v133.png) |

| OTA 国内加速与断点续传进度弹窗（`16:9`） | 游戏内后台非阻塞 OTA 下载（`16:9`） |
| :---: | :---: |
| ![v1.3.3 OTA 国内加速与断点续传](docs/screenshots/v1.3.3/03_ota_domestic_mirror_resume_v133.png) | ![v1.3.3 OTA 游戏内后台下载](docs/screenshots/v1.3.3/04_ota_ingame_background_v133.png) |

| 三标签诊断中心 — 首屏直显 `0x8202` 与全部 Mod（`16:9`） | 控制中心顶栏 `[问题反馈]` 入口（`4:3`） |
| :---: | :---: |
| ![v1.3.3 完整报错诊断中心](docs/screenshots/v1.3.3/05_diagnostic_center_full_hex_log_v133.png) | ![v1.3.3 控制中心反馈入口 4:3](docs/screenshots/v1.3.3/06_feedback_entries_4x3_control_center_v133.png) |

---

## v1.3.2 (2026-12-22)

本版本聚焦 **社区高频体验精修与操控响应打磨**：落地任务顶部弹窗 RPU 精准对齐与防重播、手柄切页/触屏切页签后首按 `A` 键零丢键、探索跑图 60 FPS 保活与微卡顿消除、战斗 HUD 外置「自动战斗」一键胶囊开关、探索镜头平滑自动跟随、小地图关闭引导与长按地图键快捷恢复、以及控制中心内置 `mods_order.txt` Mod 可视化启停管理。全部改进已在 **WSL2 `ASan+UBSan`（`25/25` 含属性测试）**、**Android 15 模拟器多比例（`16:9` / `3:2` / `4:3 640×480`）** 与 **联想拯救者 Y700（2025，Android 16，3040×1904 @ 440dpi，16:10）** 实机完成闭环验收。

### 核心更新与修复

1. **任务顶部弹窗精准对齐与防重播（`pipboy.{h,cc}` / `quest_tracker.{h,cc}` / `tools/audit_hf162d.py`）**
   - **丹恩城 `1501` 错位自愈**：修复原版 `data\quests.txt` 覆盖 RPU `quests.msg` 导致丹恩城任务行号 `+1` 错位串台的问题，并在 `zz_hf162d_handheld_fix.dat` 置顶锚定 RPU 权威 `data\quests.txt`。
   - **多阶段跳变合并与防重播**：同一 `GVAR` 单帧多阶段跳变合并为单条通知；`knownRecords_` 单调递增记忆已接取/已完成状态并持久化至侧车 `handheld_meta.ini`（经属性测试 `Q1` 捕获并修复阈值回落时 `serializeMetaIni()` 误清零的问题）；读档时清空残留横幅队列，杜绝旧任务重复播报。

2. **手柄切页 / 触屏切页签后首按 `A` 键零丢键修复（`gamepad_input.cc` / `mui_focus.{h,cc}` / `mui_pipboy.cc` / `mui_preferences.cc`）**
   - 将全局 `150ms` 无差别吞键守卫重构为按物理按键独立作用域的 `gSuppressedBounceUntilMs` 防抖，`LB/RB/LT/RT` 或触屏切页不再误吞随后的第一下 `A` 键。
   - Pip-Boy 与控制中心将 `LT/RT` 切页轮询提前至控件树构建前同帧生效并调用 `muiFocusInvalidateScopeFocus(true)`，首帧按 `A` 时自动绑定首个主内容区控件。

3. **探索跑图微卡顿消除与平滑自动跟拍镜头（`fps_limiter.cc` / `touch_controls.{h,cc}` / `main.cc` / `gamepad_math.{h,cc}` / `settings.{h,cc}` / `exploration_ux.cc`）**
   - **跑图保活 60 FPS 与零分配快路径**：闲置省电降帧阈值放宽至 `8000ms`，并在主角移动、战斗、缩放与镜头跟随期间持续调用 `fpsLimiterNotifyActivity()` 保活 `60 FPS`；`quest_tracker` 采用整型 `GVAR` 快照零堆分配快路径，小地图标记向量容量复用（`reserve(64)`）并节流刷新。
   - **三档探索镜头自动跟随**：新增 `settings.handheld.camera_follow_mode`（`关闭` / `安全区平滑（默认）` / `始终居中`），采用时间无关指数平滑跟拍；手指拖屏或推右摇杆即刻让位，下一次移动指令自动恢复。

4. **战斗 HUD 外置「自动战斗」胶囊与小地图长按快捷恢复（`hud_layout.{h,cc}` / `touch_hud.cc` / `exploration_ux.{h,cc}`）**
   - **独立外置「自动战斗」胶囊开关（`HudElementId::AutoCombat` / `"hud.20"`）**：右下战斗组新增 `[自动]` / `[● 自动中]` 独立按钮，单击即开；开启期间**无论单击、长按或处于攻击动画/慢帧（`!gEnabled`）下，以及按手柄 `B` 键，均即刻停止自动战斗**；每场战斗结束自动归零。窄矮屏 `4:3 640×480` 自动多行紧凑停靠，零重叠、零裁切。
   - **小地图关闭引导与长按恢复**：点击右上小地图 `×` 关闭时弹出恢复方式提示；长按右上角地图键（`"hud.6"`）直接切换小地图显隐，不再误开全屏自动地图。

5. **控制中心内置「Mod 可视化启停管理」与形式化属性测试套件（`sfall_ext.{h,cc}` / `mui_preferences.cc` / `ce.msg` / `handheld_invariants_property_test.cc` / `dev_autotest.cc`）**
   - **可视化 `mods_order.txt` 管理器**：新增 `SfallModOrderDoc` 统一解析与原子写回 `mods/mods_order.txt`，完整保留注释与顺序并自动发现未登记 `.dat`；锁定 `CoreRequired` 核心包开启与 `BlockedX86` 不兼容 Mod 关闭，`A/B/C/D_car.dat` 车皮单选互斥；提供 `全部 / 已启用 / 未启用` 筛选标签与「退出并重启游戏后生效」状态横幅。
   - **三语对齐与属性测试**：简/繁/英 `ce.msg` 新增 `1751..1772` 对齐至 **824** 条（零 `MiSans` 缺字，繁体 CP950 零 `0x7D` 尾字节冲突）；新增 `handheld_invariants_property_test.cc` 覆盖核心不变量，`ce_unit_tests` 扩充至 **25 项**；新增 `handheld_v132_e2e` 与 `handheld_v132_combat_hud` 自动化验收剧本。

### `v1.3.2` 联想拯救者 Y700（3040×1904）实机与 `4:3` 小屏验收截图

| 小地图关闭后长按地图键快捷恢复（Y700 `16:10`） | 探索镜头自动跟随三档设置（Y700 `16:10`） |
| :---: | :---: |
| ![v1.3.2 小地图长按恢复](docs/screenshots/v1.3.2/01_minimap_restored_y700_v132.png) | ![v1.3.2 探索镜头自动跟随](docs/screenshots/v1.3.2/02_camera_follow_setting_y700_v132.png) |

| 控制中心内置 Mod 可视化启停管理（Y700 `16:10`） | 战斗 HUD 外置「自动中」胶囊（Y700 `16:10`） |
| :---: | :---: |
| ![v1.3.2 Mod 可视化启停管理](docs/screenshots/v1.3.2/03_visual_mod_manager_y700_v132.png) | ![v1.3.2 战斗自动中胶囊 Y700](docs/screenshots/v1.3.2/04_combat_auto_pill_y700_v132.png) |

| `4:3`（`640×480`）窄矮屏战斗 HUD 零重叠停靠 |
| :---: |
| ![v1.3.2 4:3 战斗自动中胶囊](docs/screenshots/v1.3.2/05_combat_auto_pill_4x3_640x480_v132.png) |

---

## v1.3.1 (2026-12-20)

本版本面向 **3K 高分平板真机适配、UI 叠加软锁根治与社区实机崩溃修复** 进行系统性加固：首次在 **联想拯救者 Y700（2025，Android 16，3040×1904 @ 440dpi，16:10）** 上完成全链路实机安装、HF 1.6.2D 导入与交互验收，根治了「附近可交互目标」压住对话窗、轮盘与模态窗双层触控死锁、哔哔小子休息触发事件遮挡等多处 P0 软锁，补全了 sfall `fs_*` 虚拟文件系统指令与 `db.cc` 内存透读，并修复了社区反馈的三类崩溃/卡顿问题。

> [!NOTE]
> **真机覆盖说明**：本版本已在 **联想拯救者 Y700（2025，Android 16，3040×1904 @ 440dpi）** 上完成实机安装、HF 1.6.2D 导入与专项验收（补齐了 `v1.2.1` 中标注的 3K 平板真机验证缺口；`SHARP` 缩放到边、无 FBO 异常与伪影、全面屏安全区与 ZUI 自由窗口缩放均通过验证）。暂未在平板上通过触控自动化覆盖大地图旅行、克拉马斯交易与完整敌方回合流程。

### 核心更新与修复

1. **P0 叠加软锁与窗口层级根治（`exploration_ux.{h,cc}` / `game_dialog.cc` / `mui.cc` / `pipboy.cc` / `mui_pipboy.cc`）**
   - **修复「附近可交互目标」与「选择重叠目标」压住对话/搜刮窗导致的永久软锁**：为 `NearbyListScreen` 与 `DisambiguatorScreen` 补齐 `isActive()` 覆盖，关闭时立即 `muiRemove(this)` 并在 `build()` 提前返回；在 `gameDialogEnter()` 及地图/楼层切换时统一调用 `explorationUxCloseModals()`，同时补齐 `explorationUxOpenNearbyList()` / `executeDeferredOverlayAction()` 模态守卫并去重 `NearbyListScreen` 重复出口条目。
   - **修复轮盘打开时弹出模态窗导致的双层触控死锁**：`muiPush()` 在推入模态窗口时自动关闭 `muiRadial`，战斗进退与部位瞄准选定同步关闭轮盘并在 `_combat_input()` / `gameHandleKey()` 中拦截轮盘开启期间的误触输入。
   - **修复哔哔小子休息期间触发事件被遮挡**：在 `queueProcessEvents()` 执行期间临时让出 `PipboyScreen::isActive()` 焦点，避免后续弹出的对话或模态窗被压在底层。
   - **模态窗口动态置顶与隐藏模态窗透传**：`mui.cc` 在持久模态窗从非激活转为激活时自动提至栈顶；`window_manager.cc` 对 `WINDOW_HIDDEN | WINDOW_MODAL` 窗口不再拦截下层按钮与菜单栏点击。

2. **Y700 3K 平板 UI 适配、返回键与交互体验修复（`combat_tactics.cc` / `touch_hud.cc` / `touch_controls.{h,cc}` / `mui_inventory.cc` / `mui_character.cc` / `mui_barter.cc` / `mui_notify.cc` / `mui_skin.cc` / `mui_preferences.cc` / `ce.msg`）**
   - **顶部 HUD 避让与重叠目标消歧**：战斗命中率/友军误伤浮标、敌人血条/状态徽标、`再点一次结束回合` 提示条以及 `选择重叠目标` 弹窗统一避让顶部 HUD 与 `HP/AC` 状态栏；`选择重叠目标` 对相同目标地图与楼层的出口去重。
   - **平板预设、文言与控件可读性**：放大平板尺寸下的「平板全辅助」雷达小地图档位；在平板高分模式下将设置页签与说明调整为「显示与字体」与通用密度文案；修正 1998 工业风红圆 `±` 按钮高光遮挡减号的问题；对齐角色属性表 `好`（1 字）与双字评级的数值框，汉化 `专长` 页签；背包选中已装备物品时主按钮切换为 `卸下`，并将平板背包套装预设按钮重构为清晰的 `2×2` 网格。
   - **返回键与模态弹窗修复**：修复 Android 返回键在技能/物品瞄准模式及长按物体轮盘开启时误弹暂停菜单的问题；对话页物理 `ESC` 改走 `muiRequestBack()`；`muiRunModal()` 下 `ESC` 优先关闭 `muiRadial`；修复 `gLogOpen` 打开时隐藏 `撤销移动` 按钮、队伍命令弹窗在敌方回合误响应、以及 `ActionListScreen` 重入卡死问题。
   - **其它模态与布局完善**：区域搜刮拾取改为帧后延迟执行避免 `build()` 重入；修复 `ElevatorScreen` 缺失仪表贴图时的卡死隐患；补齐 `OverwriteConfirmScreen` 非堆叠滚动裁剪、存档说明/角色名编辑框点击外部取消与 GBK 字节上限检查、`UseItemScreen` 长按提示顶部避让、`TownMapScreen` 出口标签钳制、`LootScreen` 底部负重/体积防重叠、`PreferencesScreen` 返回取消改键监听、`BarterScreen` 紧凑筛选栏本地化与平板底部按钮加高、以及 `muiNotify` 对话窗口顶部边框避让；新增 `ce.msg` ID `1746..1750`（三语对齐至 **802** 条）。

3. **社区崩溃/卡顿修复与崩溃报告可符号化（`sfall_filesystem.{h,cc}` / `sfall_opcodes.cc` / `db.cc` / `interpreter.cc` / `sfall_script_hooks.cc` / `object.{h,cc}` / `proto_instance.cc` / `item.cc` / `animation.cc` / `error_report.cc`）**
   - **HF `Undefined opcode 8202` 与脚本卡顿（`fs_*` + `db.cc` 透读）**：完整实现 sfall 虚拟文件系统指令族（`fs_create`/`fs_size`/`fs_pos`/`fs_seek`/`fs_resize` 及全部读写指令，共 18 个 `fs_*` 指令），并通过 `db.cc` 内存快照流让修改后的虚拟文件真正被引擎读取，使 `gl_k_goris_derobing.int` 与 `gl_k_walking_speed.int` 零报错生效。
   - **v1.2.0 `SIGABRT / std::bad_alloc` 根因修复**：致命报错脚本（如 `InventoryFilter.dat` 与原版内存 hack 指令）此前在钩子重入时被清空 `PROGRAM_FLAG_FATAL_ERROR` 标志并持续泄漏脚本栈帧（最多达数百次）；现已改为致命报错后永久停跑，零重试、零栈泄漏。
   - **v1.3.0 Sonora `SIGSEGV (fault=0x20)` 修复**：`USE_OBJ_ON` 脚本销毁物品后继续走 `_protinst_default_use_item()` 并在 `itemGetType()` 空指针解引用 `proto`；新增 `ScopedObjectDestroyWatch` 销毁哨兵与 `itemGetType()` 空指针保护。
   - **寻路越界与可符号化崩溃报告**：修复 `pathfinderFindPath()` 在无效起点/终点（`from == -1`）时的全局缓冲越界读（ASan 捕获）；`error_report.cc` 在启动阶段采集并输出信号安全的 `Lib base`、`Build-id` 及每帧 `(so+0x偏移)`，便于后续玩家报告直接定位源码行。
   - `dev_autotest.cc` 新增 4 套 P0/P1 叠加与轮盘死锁回归剧本（`sim_p0_nearby_script_talk`、`sim_p0_radial_called_shot`、`sim_p0_radial_combat_start`、`sim_p0_nearby_loot`）。

### 验证与暂缓说明

- **验证**：WSL2 `ASan+UBSan` `ce_unit_tests` **`24/24`** 通过（注：`dfile_test` 因本地 GCC 链接顺序需设置 `ASAN_OPTIONS=verify_asan_link_order=0`）；`script_serialization_test.py`（`2,328` save/parse + `608` reader）；`os/web` Python 测试 **`21` 项（`18 passed, 3 skipped`）**；Gradle `:app:testDebugUnitTest` 与两项独立 JVM 测试通过；WSLg 平板分辨率 `dev_autotest` P0/P1 回归剧本全部通过；联想拯救者 Y700（2025，Android 16，3040×1904）实机覆盖安装与验证通过（零崩溃、零 `SCRIPT_ERR`）。
- **暂缓**：① 进战时镜头自动居中（强行居中易引起远距离开战画面跳动）；② 120 Hz 屏幕上锁 60 FPS 与轻微帧间隔波动（按游戏逻辑设计保留）。

### `v1.3.1` 联想拯救者 Y700（3040×1904）真机实测截图

| 主菜单（`v1.3.1` · 16:10 全面屏） | 显示与字体设置（平板全辅助预设） |
| :---: | :---: |
| ![v1.3.1 主菜单](docs/screenshots/v1.3.1/01_main_menu_v131.png) | ![v1.3.1 显示与字体设置](docs/screenshots/v1.3.1/02_display_font_settings_v131.png) |

| 平板全辅助小地图与结束回合提示避让 `HP/AC` | 角色属性表数值对齐与「专长」页签 |
| :---: | :---: |
| ![v1.3.1 平板 HUD 与战斗提示](docs/screenshots/v1.3.1/03_tablet_hud_combat_toast_v131.png) | ![v1.3.1 角色属性表](docs/screenshots/v1.3.1/04_character_special_v131.png) |

| 背包 `2×2` 套装网格与「卸下」主按钮 |
| :---: |
| ![v1.3.1 背包 2×2 套装与卸下](docs/screenshots/v1.3.1/05_inventory_unequip_loadout_v131.png) |

---

## v1.3.0 (2026-12-15)

本版本围绕 **复古 Pip-Boy 2000 CRT 视觉主题、4:3 / 3:2 紧凑小屏掌机适配、存档直接覆盖二次确认、控制中心内置金手指系统** 以及 **2–4 GiB Zip64 导包修复与导入完成引导** 五大核心方向完成系统级升级，并在本地 **Android 15（`zh-Hans-CN`，高 DPI `1080×2400 @ 420dpi` / `1440×960 @ 400dpi` / `960×720 @ 320dpi` / `640×480 @ 240dpi`）模拟器全链路实测** 与 **WSL2 `ASan+UBSan` 全量自动化回归** 中全部跑通验收。

### 核心更新与修复

1. **Pip-Boy 2000 复古磷光绿 CRT 主题与三主题实时切换（`mui_skin.{h,cc}` / `mui_draw.{h,cc}` / `mui.cc` / `mui_radial.cc` / `settings.{h,cc}` / `game_config.cc`）**
   - 控制中心新增三档 **界面视觉主题**（`现代简绿 Classic` / `1998 工业风 Industrial` / `Pip-Boy 复古绿 Pip-Boy CRT`），实时切换全部菜单、HUD 与双轮盘外观；`game_config.cc` 自动将旧配置 `[handheld] industrial_skin=0|1` 迁移至 `handheld_theme=0|1`（全仓移除 `settings.handheld.industrial_skin` 旧引用）。
   - 新增 `MuiThemePalette` 统一语义色板、`muiSkinDrawSurfacePanel()` 与单批 `SDL_RenderGeometry` 扫描线绘制 `muiDrawScanlines()`；`mui_radial.cc` 在 Pip-Boy 模式下渲染 `#041006` 声纳雷达同心环、`#28F05A` 发光扇区与 `#FFB642` 焦点准星。

2. **4:3 / 3:2 紧凑掌机布局、Android 动态密度保底与三档 UI 缩放预设（`MainActivity.java` / `hud_layout.cc` / `mui_screen_plan.{h,cc}` / `mui_inventory.cc` / `mui_barter.cc` / `mui_character.cc` / `mui_game_dialog.cc` / `mui_options.cc` / `touch_hud.cc` / `exploration_ux.cc`）**
   - **Android 实时 `DisplayMetrics` 密度与 `320 dp` 短边保底**：`MainActivity.java` 在 `onCreate` / `onConfigurationChanged` 缓存 `DisplayMetrics.density` 并经 JNI 暴露给 `hudGetScreenDensity()`，同时按渲染短边像素钳制 `density <= shortPx / 320.0f` 且强化物理像素保底约束 `muiMinTouchPx` / `muiMinCjkTextPx`（>= `36 dp` 触控热区、>= `10.5 dp` CJK 字高），确保高 DPI 手机与 `640×480 @ 240dpi` 小屏文字与按键均不缩水失真；控制中心「5.5 寸显示与字体」保留 **三档 `UI Scale Preset`**（`紧凑 85%` / `标准 100%` / `大号 115%`）。
   - **背包与交易 2 栏重构**：4:3/3:2 紧凑模式下，背包折叠为左侧大格列表 + 右侧 `[装备 | 详情]` 切换区（含 `MuiIcon::Rotate` 矢量旋转按钮、过滤栏窄屏居中文字防粘连、`640×480` 装备栏与手部槽防底溢约束）；交易台折叠为 `[背包 | 商人]` 切换区 + 右侧上下摆台与 `>= 36 dp` 底部双层按钮。
   - **对话、角色、页签与小屏 HUD 零重叠**：`mui_game_dialog.cc` 自适应压缩右侧第 5 颗页签间隙确保 `640×480` 完整不裁边；`mui_character.cc` 折叠立绘为 `[详情]` 抽屉并先测右栏数值宽度防止 `最大负重` 与 `99999` 重叠；`touch_hud.cc` 与 `exploration_ux.cc` 在窄矮横屏下收窄按钮至 `36 dp`、自动切换 `2×2` 工具栏并收窄/避让悬浮小地图，实现 `640×480` / `960×720` 全区零重叠。

3. **存档直接覆盖与安全对比确认弹窗（`mui_loadsave.cc` / `loadsave.{h,cc}` / `quest_tracker.{h,cc}`）**
   - 存档界面的「储存」模式开放直接覆盖现有手动存档与快速/自动存档槽位（支持快速/自动槽位转正至手动槽位，标题预填并支持覆盖前中文编辑）。
   - 新增居中 **对比二次确认弹窗 `OverwriteConfirmScreen`**：并排展示 **原存档 vs 新存档** 的槽位、标题、角色与等级（`questTrackerReadSlotPlayerLevel`）、所在地图与时间；**默认将 `[取消]` 注册为手柄首选焦点**、`[确认覆盖]` 标为 `Danger` 危险警示红，支持 `B` / `ESC` / 弹窗外点击安全取消。

4. **控制中心内置金手指系统（`cheat_controller.{h,cc}` / `mui_cheats.{h,cc}` / `mui_preferences.cc` / 引擎安全钩子）**
   - 严格保持探索与战斗界面纯净：**内置金手指入口仅位于「掌机与 Mod 控制中心 → 手柄与操控」**（默认关闭，不向 `LB/RB` 轮盘或暂停菜单添加入口）。
   - 提供 **战斗 / 属性 / 物资 / 持续** 四页签面板（支持回满生命治愈残废、清毒清辐、经验/技能点/SPECIAL `[1..10]` 调整、瓶盖与医疗/科技/动力套装发放，以及 **无限负重 / 无限 AP / 上帝模式 / 95% 必中** 四项仅存于配置文件、零污染 `SAVE.DAT` 的持续开关与一键重置）；所有世界修改通过命令队列在主循环与战斗安全帧边界刷新执行。

5. **2–4 GiB Zip64 导包修复、导入完成引导与自动化验收扩展（`import_archive.cc` / `ImportActivity.java` / `activity_import.xml` / `ce.msg` / `dev_autotest.cc`）**
   - **修复 2–4 GiB 官方整合包 `broken zip directory`（`import_archive.cc`）**：`ZipArchive::findEnd` 在 32 位 EOCD 尚未溢出 `0xFFFF / 0xFFFFFFFF` 时主动识别前置 Zip64 EOCD Locator（`0x07064B50`）与 Zip64 EOCD（`0x06064B50`），校准 `recordOffset` 与目录偏移（实测 `3.05 GB` / `8,971` 条目官方整合包直接导入成功）。
   - **导入完成持久化引导与矮屏自适应**：安卓 `ImportActivity` 导入完成后保持 **`导入完成`** 持久化摘要页（显示写入体积、目标路径、`Fallout2_HF162D_Package.zip` 可安全删除提示、切勿卸载提醒，按 `B` / 返回直接启动进入游戏 `MainActivity`）；`ImportActivity.java` + `activity_import.xml` 新增 `adaptPanelForViewport()`，解决 `640×480 @ 240dpi` 矮横屏下滚动区塌缩遮挡正文的问题。
   - 简/繁/英三语 `ce.msg` 对齐新增 `1675..1745`（总计 **797** 条全对齐，`MiSans-Medium.ttf` 零缺字）；`ce_unit_tests` 扩充至 **22 项**；`dev_autotest` 新增 `handheld_v130_16x9`、`handheld_v130_4x3_inv`、`handheld_v130_3x2_barter`、`handheld_v130_functional_e2e`、`handheld_v130_4x3_e2e` 与 `handheld_v130_cfg_mig` 实景自动化验收剧本。

### `v1.3.0` 多分辨率实景仿真验收截图（WSLg Offscreen `ASan+UBSan` · HF 1.6.2D）

| Pip-Boy CRT 控制中心（三主题 & 缩放预设） | 内置金手指四页签面板（Pip-Boy CRT） |
| :---: | :---: |
| ![v1.3.0 Pip-Boy CRT 控制中心](docs/screenshots/v1.3.0/01_pipboy_crt_control_center_v130.png) | ![v1.3.0 内置金手指面板](docs/screenshots/v1.3.0/02_builtin_cheats_panel_v130.png) |

| 存档直接覆盖对比二次确认弹窗 | 探索 HUD 与 Pip-Boy 声纳雷达轮盘 |
| :---: | :---: |
| ![v1.3.0 存档覆盖确认弹窗](docs/screenshots/v1.3.0/03_save_overwrite_confirm_v130.png) | ![v1.3.0 Pip-Boy HUD 与轮盘](docs/screenshots/v1.3.0/04_pipboy_crt_hud_and_radial_v130.png) |

| `4:3`（`960×720`）紧凑 2 栏背包（`[装备｜详情]`） | `3:2`（`1440×960`）紧凑 2 栏交易（`[背包｜商人]`） |
| :---: | :---: |
| ![v1.3.0 4:3 紧凑背包](docs/screenshots/v1.3.0/05_compact_4x3_inventory_v130.png) | ![v1.3.0 3:2 紧凑交易](docs/screenshots/v1.3.0/06_compact_3x2_barter_v130.png) |

---

## v1.2.1 (2026-12-15)

本版本为面向社区实机反馈与崩溃邮件的 **P0 专项修复与系统优化小版本**，重点解决 HF 1.6.2D 玩家长时交易崩溃、直装原版整合包闪退、背包无法阅读书籍、跨图定时炸药误伤与跨图进战、双通道手柄按 `B` 退回主菜单误穿透、纯触屏缺少取消/返回按钮、以及高分辨率/新架构平板 GPU 掉帧与 FBO 溢出隐患。

> [!NOTE]
> **真机覆盖诚实说明**：作者手头暂无 **Retroid Pocket 4 Pro（RP4 Pro）、骁龙 8 Elite 旗舰设备与拯救者 Y700（3K 平板）**，因此防连击穿透调优、Android `opengles2` 硬件渲染调度及 3K `SHARP` 合成纹理解限均系基于源码根因与机制分析的针对性系统优化，已在本地 WSL2 `ASan+UBSan`（`21/21` 单元测试）与 WSLg 桌面仿真（`10/10` 含未打补丁 HF 1.6.2D 与 `2560×1600` 3K 分辨率端到端实景剧本）中全数跑通验证；真机长时手感与硬件驱动表现欢迎持有上述设备的机友实测并反馈。

### 核心更新与修复

1. **交易 ~5 秒内存崩溃与原版 HF 1.6.2D 直装防崩（`inventory.cc` / `game_dialog.cc` / `sfall_ext.{h,cc}` / `sfall_metarules.cc`）**
   - **修复交易界面临时数组泄漏**：在物品栏与对话/交易嵌套模态循环中周期性调用 `DeleteAllTempArrays()`，并将 `gBarterPartyTargets` 改为静态副本与单帧只读缓存，消除在交易界面停留数秒触发临时数组无限膨胀引发的 `SIGABRT / std::bad_alloc`。
   - **兼容未清理的电脑端 HF 1.6.2D 整合包**：`sfall_ext.cc` 新增 `sfallIsIncompatibleX86Mod()`（自动跳过硬编码 x86 原版地址的 `InventoryFilter.dat` 与 `F2MechanicsMiniRework.dat`）与 `sfallParseModOrderLine()`（安全剥离 `mods_order.txt` 中的 `;` / `#` 行内注释）；`sfall_metarules.cc` 在检测到未打手持补丁的 `glochkzf.int` 触发 `signal_close_game` 时自动拦截，防止直装后启动即强退。

2. **背包书籍阅读闭环与双布局使用入口（`inventory.cc` / `mui_inventory.cc` / `item.cc`）**
   - 完善 `inventoryCanUseOnSelf()` 与 `inventoryUseMiscOrWeaponItem()` 对技能书籍及自用杂项的支持，阅读书籍后通过 `muiNotify()` 实时弹出中文学习提示与上限警告。
   - 统一平板高分窗口模式（`tall`）与 5.5 寸掌机横屏模式（`!tall`）选中物品后的底部 `[穿戴 / 使用]` 主按钮（`inventory.equip_use`），点按操作列表改用 `muiChooseAction` 列表框（不再误走长按径向菜单），并为 `booksGetInfo()` 补充输出指针判空保护。

3. **离开地图容器定时炸药防误伤与防跨图进战（`queue.cc` / `actions.{h,cc}` / `map.cc` / `scripts.{h,cc}`）**
   - 离图触发队列爆炸（`!animate && mapExitScriptsRunning()`）且炸药未由主角或队友携带（如留在地面或箱子/容器内）时，强制启用 `excludeParty = true` 过滤主角与队友伤害并屏蔽 `scriptsRequestCombat()`；在 `_map_save_in_game(true)` 清理遗留的待触发战斗请求，彻底解决离开地图后莫名扣血及跨图强行进入战斗的问题。

4. **双通道手柄去重与退回主菜单防弹跳穿透保护（`gamepad_input.cc` / `mui_focus.{h,cc}` / `mui.cc` / `mainmenu.cc`）**
   - 强化 `SDL_CONTROLLERBUTTON*` 与 Android 镜像 `SDL_KEYDOWN/UP`（含 `AC_BACK` / `ESCAPE` / `RETURN`）`250 ms` 双通道去重过滤；新增 `gamepadSuppressHeldButtons()` 与 `muiFocusResetConfirm()`，在弹窗退出时建立 `150 ms` `A / B` 键防穿透保护窗（保持方向键实时响应），拦截松开 `B` 后紧随的 `A / RETURN` 误触发。
   - 修复 `mainmenu.cc` `mainMenuWindowUnhide()` 中 `paletteFadeToForMenu` 淡入动画耗尽 `150 ms` 保护窗的问题，在淡入结束后补齐保护窗重置（RP4 Pro 实机弹跳隐患待对应真机验证）。

5. **纯触屏取消/返回闭环与潜行移动保持（`touch_hud.cc` / `mui_game_dialog.cc` / `settings.h`）**
   - **纯触屏无手柄交互补全**：触控进入技能/物品瞄准态时在屏幕底端居中显示危险红按钮 `[× 取消]`（`hud.cancel_target`）；在原版游戏原生弹窗界面激活 `VanillaModalBackScreen` 右上角浮动 `[← 返回]` 按钮（`hud.vanilla_modal_back`）；在对话交易页签顶部标签栏补全 `[← 返回]` 按钮（`dialog.tab.back`）一键切回对话。
   - **潜行体验优化**：将 `QolSettings::walk_when_sneaking` 默认值调整为 `true`，确保激活潜行后点击移动不会自动退出潜行状态。

6. **3K 平板 FBO 保护、GLES2 渲染调度与高刷新帧控（`world_view.cc` / `svga.cc` / `fps_limiter.cc`）**
   - **3K 缩放合成纹理防溢出**：将 `WORLD_VIEW_FILTER_SHARP` 整数预放大倍数限制在 `<= 3`，并将合成 FBO 尺寸钳制在硬件最大纹理与 `[1920..2560] × [1080..1600]` 上限内，超限或创建失败时依次降级 `factor = 1` 与 `worldViewDrawDirectFallback()` 直绘兜底。
   - **Android GLES2 与高精限帧**：Android 平台优先请求 `"opengles2"` 渲染驱动与 `SDL_RENDERER_ACCELERATED` 标志；`FpsLimiter` 改用 `SDL_GetPerformanceCounter()` 分段高精度休眠替代粗粒度 `SDL_Delay` 轮询（骁龙 8 Elite / Y700 等设备帧率与温控表现待对应真机反馈）。

7. **应用重塑、细节体验打磨与 P0 自动化防线扩展**
   - 启动器应用名统一为 **`Fallout 2 Handheld`**，替换全新废土掌机机械齿轮桌面图标；控制中心掌机子页支持 `LT / RT` 快捷轮切、交易台检视条改用 UTF-32 安全截断防止多字节中文乱码、任务追踪器增强 GBK/UTF-8 编码兼容并在主循环推进横幅生命周期。
   - 单元测试 `ce_unit_tests` 扩充至 **21 项**（新增 `p0_regressions_test`），`dev_autotest` 新增 `handheld_p0_raw_barter_books`、`handheld_p0_bomb_sneak_touch_gpu`（覆盖 `854×480` 与 `2560×1600`）及 `handheld_p0_mainmenu_gamepad_bounce` 3 套端到端实景回归剧本。

### `v1.2.1` 本地实景仿真验收截图（WSLg `ASan+UBSan` · HF 1.6.2D · `854×480` 掌机与 `2560×1600` 3K）

| 主菜单 `v1.2.1`（`B`+`A` 防穿透后稳留主菜单） | 背包选中书籍统一显示 `[穿戴 / 使用]` 按钮 |
| :---: | :---: |
| ![v1.2.1 主菜单防弹跳](docs/screenshots/v1.2.1/01_main_menu_v121.png) | ![v1.2.1 背包书籍使用按钮](docs/screenshots/v1.2.1/02_book_use_button_v121.png) |

| 背包阅读《急救指南》中文提示与消耗闭环 | 交易界面 405 帧防崩与右上角 `[← 返回]` 按钮 |
| :---: | :---: |
| ![v1.2.1 阅读书籍提示](docs/screenshots/v1.2.1/03_book_read_toast_v121.png) | ![v1.2.1 交易界面返回按钮](docs/screenshots/v1.2.1/04_barter_back_v121.png) |

| 触控技能瞄准态底部 `[× 取消]` 按钮 | `2560×1600` 3K `SHARP` 合成渲染与防溢出 |
| :---: | :---: |
| ![v1.2.1 触控取消瞄准](docs/screenshots/v1.2.1/05_touch_cancel_target_v121.png) | ![v1.2.1 3K SHARP 缩放](docs/screenshots/v1.2.1/06_sharp_3k_tablet_v121.png) |

---

## v1.2.0 (2026-12-10)

本版本完成 **第三阶段人体工学重构、全操作闭环与实时任务日志系统**（详见 [第三阶段人体工学重构与任务日志工程方案](docs/PHASE3_ERGONOMICS_UX_AND_QUEST_LOG_PLAN.md)），并修复超大视口渲染缓冲下的地图物体渲染与触控命中表初始化缺陷，全面经过 WSL2 `ASan+UBSan` 实景自动化回归与 Retroid Pocket 6（`Android 13`）真机复验。

### 核心更新与修复

1. **手柄技能与物品目标施放闭环（`touch_controls.cc` / `exploration_ux.cc` / `touch_hud.cc`）**
   - **临时战术准星覆盖态**：在直控移动模式（`SteerMode::Direct`）下选定 Skilldex 主动技能或背包“对目标使用物品”进入 `GAME_MOUSE_MODE_USE_CROSSHAIR` 时，左摇杆自动接管准星平移而非触发人物乱跑。
   - **智能初筛与快速切目标**：`initTargetingCursor()` 依据当前技能/物品类型智能吸附初始目标（急救/医疗/治疗针优先吸附血量不满的同层队友或 `gDude` 本人；开锁/陷阱/维修/科学优先吸附当前交互目标或附近门箱/陷阱；偷窃优先吸附邻近非敌对活体 NPC），并支持十字键 `◀ / ▶` 在视野合法目标间确定性循环切换；`isGamepadSkillTargetable()` 解除 `gDude` 排除限制。
   - **闭环出口与直达快捷键**：按 `A` 准确执行 `playerUseSkillOn()` / `playerUseActiveItemOn()` 并复位鼠标模式，目标非法时弹出反馈气泡并保持瞄准态；按 `B` 随时取消；`Y` 键附近交互列表与触屏重叠消歧卡统一经 `touchControlsApplyActiveTargetingOn()` 消费当前瞄准模式；智能开锁条支持手柄按 `X` 直接开锁、`buildGamepadHints()` 在瞄准态底部独占显示操作提示条。

2. **废土实时任务日志与跨城追踪系统（`quest_tracker.{h,cc}` / `mui_pipboy.cc` / `mui_worldmap.cc` / `lan_save_transfer.cc`）**
   - **无感读档基线与增量通知**：新增 `QuestTrackerState`（`quest_tracker.{h,cc}`），读档与新开档通过 `questTrackerSyncBaseline()` 静默快照已有任务不误弹提醒；主循环定时与退出对话后经 `questTrackerPollTransitions()` 监测 `gGameGlobalVars`，接取或完成任务时分别弹出琥珀金 `[新接任务]` / 亮绿 `[任务完成]` CRT 顶部横幅提示。
   - **Pip-Boy 四态任务日志与置顶追踪**：`PipboyScreen::drawQuests()` 顶部新增 `[进行中 / 已完成 / 全部 / 按地区]` 四段筛选栏（支持 `LT / RT` 切换），支持 `X` 键或星标按钮置顶最多 `3` 条追踪任务（已完成自动解除置顶）；实机复测并修复 `PipboyScreen::drawQuestCardsList()` 中 `cardId` 先于 `pinId` 注册导致触控点击 `[☆ 追踪]` 被卡片吞没的问题（同时在点击星标时抑制卡片高亮）。
   - **跨城联动作战与侧车持久化**：`LB` 系统轮盘新增《任务日志》直达入口；`Select` 区域情报卡分栏展示本地与跨城追踪任务；世界大地图在包含置顶追踪任务的城市绿点外围绘制呼吸闪烁琥珀金追踪菱形框；扩展元数据保存于原版 `SAVE.DAT` 之外的 `SLOTxx/handheld_meta.ini`，并随局域网二维码传档自动打包同步。

3. **双轮盘精简与“按住-拨动-松开”双模手势（`mui_radial.{h,cc}` / `touch_hud.cc`）**
   - **单页 ≤ 8 扇区硬上限**：剥离 5 项低频设置项回控制中心，将 `LB` 系统轮盘（8 扇区）与 `RB` 战术轮盘（基础 4 扇区 + 最多 4 个固定道具）均收敛为单页，彻底取消轮盘翻页并移除硬编码 `U"More"`（改为 `ce.msg` ID `1615`）；实机复测修复 `LB` 轮盘第 7 扇区标题截断问题，采用简洁本地化标签（`设定` / `Settings`）。
   - **双模手势与可读性**：支持“按住肩键 + 推摇杆 + 松开即触发（Hold & Flick）”与“轻点驻留 + `A` 确认（Tap & Pick）”双模式；扇区字号提升至 `10 dp+`，轮盘中心轴承区双行大字实时展示完整名称与数量/AP 消耗。

4. **HUD 降噪、触控热区扩容与战斗手柄闭环（`hud_layout.cc` / `combat_tactics.cc` / `gamepad_input.cc` / `exploration_ux.cc`）**
   - **触控热区达标与浮卡互斥**：四角快捷按钮放大至 `42 × 42 dp`，武器攻击模式条增至 `44 dp`（实高 `36 dp` + `4 dp` Hit-Slop 防边缘误触穿透），右侧战斗结束按钮增至 `94 × 38 dp`；`explorationUxDrawHudInteractive()` 建立单一裁决互斥锁（重叠消歧 > 智能开锁 > 快捷拾取 > 脱战装弹），同屏最多渲染 1 张中央交互浮卡。
   - **三档 HUD 预设与战斗 `B` 键悔棋**：新增“纯净经典 / 掌机人体工学（默认）/ 平板全辅助”三档 HUD 预设（掌机推荐档默认折叠左缘队友角标）；战斗纯移动后可直接按手柄 `B` 键一键撤销移动并全额退还 AP，底部提示条动态高亮 `[B] 撤销移动`；拆分 `gamepadUiPressed()` 与 `gamepadPressed()`，将自定义改键严格隔离在探索/战斗玩法层，不破坏菜单确认与返回语义。

5. **背包、交易台与控制中心交互闭环（`mui_inventory.cc` / `inventory.cc` / `exploration_ux_policy.{h,cc}` / `mui_barter.cc` / `mui_preferences.cc`）**
   - **背包三栏闭环**：`30 dp` 三槽装备预设彻底解耦“一键换装”与“存当前选槽 / 长按 `450 ms` 覆写”；将 `[锁定 / 废品 / 轮盘]` 移至右栏底部主按钮正上方的常驻不裁剪工具条并同步注入 `X` 键动作菜单，消除长描述滚屏造成的焦点死区；新增 `handheldAllowedLockedSaleCount()` 保底锁定规则，保护已穿戴件及最后 1 件物品并放行多余同名战利品出售。
   - **交易台双层宽按钮与手柄检视条**：将天平图标上移融入差额区，交易台底部中央重构为上下双层宽按钮（上层 `[上废品] + [配平]`，下层全宽 `[交易]`）并新增 `22 dp` 手柄聚焦物品实时检视条（名称、单价、重量与核心属性）。
   - **控制中心单级全宽与即时保存**：顶层切换为 `[掌机与 Mod 控制中心]` ↔ `[原版游戏与系统设置]`，浏览掌机页时自动收起左侧 6 栏目边栏释放横向宽度，移除掌机页无效的灰色 `[应用]` 按钮并统一即时落盘与 `[恢复本页掌机默认]`，在无线传档开关旁内嵌快捷启动按钮。

6. **底层地图渲染与点击命中修复（`engine/src/object.cc`）**
   - 修复 `objectsInit()` 与 `_obj_offset_table_init()` 在超大逻辑渲染缓冲（如 `worldView` `2688×2016` 边界超出 `200×200` 地图网格）时，`tileFromScreenXY(bounds.left, bounds.top)` 对双奇偶行均返回 `-1` 导致 `_offsetTable[0/1]` 保持未初始化、进而引起人物与地图物体漏渲染及触控命中测试失效的隐藏缺陷：通过向屏幕中心平移整数倍六角晶格周期 `(64*m, 48*k)` 定位合法参考格，并以 `ignoreBounds=true` 计算线性偏移表，彻底恢复世界渲染与触控点选精度。

7. **三语 `ce.msg` 与自动化验收体系扩展**
   - 简/繁/英三语 `ce.msg` 对齐新增 `1615..1674` 共 60 条词条（累计 733 条全对齐，`MiSans-Medium.ttf` 零缺字）；`ce_unit_tests` 扩展至 **20 项**（新增 `quest_tracker_test`），WSLg `ASan+UBSan` 实景自动化回归扩展至 6 组完整闭环剧本。

### `v1.2.0` 实机更新验证截图（Retroid Pocket 6 · Android 13 · `1920×1080`）

| 单级全宽控制中心与三档 HUD 预设 | 8 扇区单页系统轮盘与《任务日志》入口 |
| :---: | :---: |
| ![v1.2.0 单级全宽控制中心](docs/screenshots/v1.2.0/01_control_center_v120.png) | ![v1.2.0 8 扇区系统轮盘](docs/screenshots/v1.2.0/02_system_radial_v120.png) |

| 手柄医疗/技能瞄准覆盖态与底部提示条 | Pip-Boy 四态废土任务日志与置顶追踪 |
| :---: | :---: |
| ![v1.2.0 手柄技能瞄准态](docs/screenshots/v1.2.0/03_skill_targeting_v120.png) | ![v1.2.0 Pip-Boy 任务日志](docs/screenshots/v1.2.0/04_pipboy_quests_v120.png) |

| 背包三槽预设与底部常驻锁定/废品/轮盘栏 | 交易台双层宽按钮与手柄实时检视条 |
| :---: | :---: |
| ![v1.2.0 背包预设与常驻底栏](docs/screenshots/v1.2.0/05_inventory_presets_bar_v120.png) | ![v1.2.0 交易台双层按钮与检视条](docs/screenshots/v1.2.0/06_barter_inspector_v120.png) |

---

## v1.1.1 (2026-12-09)

本版本聚焦 **Android 11–16（含 Retroid Pocket 6 / Android 13）存储与字体加载稳定性**、**简/繁/英三语及界面细节全量对齐**、**局域网传档与原生层安全边界加固**，以及 **物理掌机操作体验与发布流程完善**。

### 核心更新与修复

1. **内置 `ce.dat` 迁入内部存储与 Android 13/FUSE 文件系统根治**
   - **脱离外部 FUSE 挂载**：将 APK 内置 `ce.dat`（含 `MiSans` 中英文字体、三语 `ce.msg`、19 章攻略、触控贴图与脚本）默认解压位置迁至应用内部私有存储（`getFilesDir()/ce.dat`，原生 `ext4/f2fs`），绕过 Android 11–16 Scoped Storage/FUSE 过滤与权限隔离；保留外部存储路径作为兼容回退，并对 8 项核心字体与文本文件做非空哨兵校验、逐文件 `fsync` 及中断换目录恢复自愈。
   - **自底向上路径锚定与兼容层修复**：绝对路径大小写解析改为从最深可读/已缓存父目录自底向上锚定并加入互斥锁、`..` 规范化与 FUSE 空目录兜底；修复 `compat_mkdir_recursive` 遇已存在目录（`EEXIST`）提前中断与越界问题、`fileFindFirst` 未转义 `\` 与 FUSE/microSD 下 `DT_UNKNOWN` 目录误判、`dfile` 二分查找正斜杠 `/` 失败、`chs_font_manager` 回退补搜 `fonts\cjk\`，以及 `xfile`、`save_storage`（只读存档改用 `O_RDONLY` `fsync`）、`file_tree`、`sfall_ini`、`mui_draw` 等 10+ 项文件边界隐患。

2. **三语本地化对齐、UI 交互与内存优化**
   - **673 条三语 `ce.msg` 100% 双向对齐**：简/繁/英 `ce.msg` 对齐全部 673 条词条（含 267 条掌机新增词条），修复 Big5 繁体词条末字节含 `}` 的解析截断问题，并全量校验 `MiSans-Medium.ttf` 零缺字。
   - **UI / 战斗 / 手柄体验修复**：统一按键映射文案与空白处取消改键监听行为，修复交易 `int64_t` 差值溢出、护甲脱卸与双持换装边界、小地图敌友颜色误标、R3 长按放大镜与手柄热插拔/按键抬起处理、轮盘分页与控制中心字体/Mod 缓存；共享 CJK TTF 字库缓冲使内存占用降低约 31 MB。

3. **局域网无线传档、存档隔离与崩溃保护**
   - **无线传档加固**：PIN 鉴权改用加密安全随机数（CSPRNG），加固 HTTP 请求与 ZIP 路径遍历/`..`/大小写重名边界检查，采用流式打包降低传输峰值内存。
   - **存档与日志保护**：后台切出与自动滚存严格隔离到末尾专用槽位 `SLOT996`，手动存档零污染；完善同秒多崩溃唯一归档、JNI UTF-8 严格编解码、`AllowBackup=false` 与只读 `LogFileProvider`。

4. **掌机硬件适配、自动化部署与 CI/Release 规范**
   - **Android 13 + 物理掌机专项优化**：将开放游戏目录与公共镜像日志固定到主存储（防止插入 microSD 卡时目录漂移）；`MainActivity` / `ImportActivity` / `GamesActivity` 统一为 `sensorLandscape` 并补全 `configChanges`（切换 Xbox/Retro 手柄模式或插拔外设不重启重建）；导入与选游戏界面新增物理手柄焦点框与 `B` 键返回；隔离 `Games.tidy()` 异常与支持目录扫描中途取消。
   - **工程化与发布闭环**：仓库根目录接入 GitHub Actions CI 与 Release 工作流，构建自动联动 `.git/HEAD` 更新内嵌哈希，`verify_release.py` 全量校验 `aapt2` 清单、内嵌提交哈希与 43/43 `assets/ce.dat` 完整性，`deploy_to_handheld.ps1` 增加 Android 13 `/data/local/tmp` 推送中转与开放目录自动识别。

### `v1.1.1` 实机更新验证截图（Retroid Pocket 6 · Android 13）

| 主菜单（脱离 FUSE 后高清中文与版本标识） | 控制中心「Mod 与整合包」（`ce.dat` 内部挂载与字库诊断） |
| :---: | :---: |
| ![v1.1.1 主菜单](docs/screenshots/v1.1.1/01_main_menu_v111.png) | ![v1.1.1 Mod 与字体诊断](docs/screenshots/v1.1.1/02_mod_font_diagnostics.png) |

| 手柄键位图解与新版映射/自由改键 | 新游戏 GBK 人物档案高清中文排版 |
| :---: | :---: |
| ![v1.1.1 手柄键位与改键](docs/screenshots/v1.1.1/03_gamepad_keybinding.png) | ![v1.1.1 新游戏中文渲染](docs/screenshots/v1.1.1/04_new_game_gbk_character.png) |

---

## v1.1.0 (2026-12-08)

基于 `fallout2-ce` 整合进单一开源仓库，面向 5.5 英寸 1080p 掌机与 HF 1.6.2D 中文整合包重构现代化 CRPG 体验：

- **现代化战斗与探索辅助**：走近攻击（`Approach & Attack`）绿色虚线路径与 AP 浮标预演、战斗纯移动一键撤销并全额退还 AP、4 种战术自动战斗风格（均衡 / 激进突袭 / 保守风筝 / 续航自愈）、掩体透视剪影、VATS 绿线人体靶框部位瞄准、声呐搜索脉冲、重叠点选消歧、悬浮快捷拾取卡、智能上锁快捷开锁辅助条、左缘队友快捷条、彩色分类全自动地图及 HUD 实时雷达小地图。
- **装备、攻略百科与无线传档**：背包贵重物品锁定防丢 + 废品一键清仓、`战斗装 / 交涉装 / 技术装` 三槽位快速换装、可视化掌机手柄按键图解与自由改键、大地图 `1x/2x/3x` 行军倍速与遭遇侦察横幅、Pip-Boy 离线内置 19 章全地图全分支真实攻略集，以及局域网二维码无线扫码 `.zip` 传档。
- **HF 1.6.2D 修复与离线日志**：补丁修复 `scripts\glochkzf.int` 启动强退、调整 28 个 Mod 加载顺序、清洗 66 个 `.msg` 与 7 个 `.ini`；支持应用私有与 `Android/media/` 双写黑盒事件日志、原生崩溃异步信号栈回溯及一键分享诊断包（详细构建与验收记录见 [构建、测试与真机验证报告](docs/BUILD_AND_TEST_REPORT.md)）。

### `v1.1.0` 代表功能截图

| 掌机与 Mod 控制中心 | 战斗走近攻击虚线预演与掩体透视 |
| :---: | :---: |
| ![控制中心](docs/screenshots/03_control_center.png) | ![走近攻击预演](docs/screenshots/04_combat_approach.png) |

| VATS 绿线人体靶框部位瞄准 | 离线诊断日志与关于页面 |
| :---: | :---: |
| ![VATS 部位瞄准](docs/screenshots/05_vats_called_shot.png) | ![关于与离线日志](docs/screenshots/02_about_logs.png) |

---

## v1.0.0 (2026-12-06)

- 完成 HF 1.6.2D Android 掌机初始重构版：`MiSans` 字体渲染引擎、1998 废土工业风触摸/手柄双模 UI、基础 Mod 修复包（`zz_hf162d_handheld_fix.dat`）、离线崩毁/卡死日志与安装包打包验签流程上线（历史详细记录参见 [README.md](README.md) 与 [docs/MOD_AUDIT_REPORT.md](docs/MOD_AUDIT_REPORT.md)）。
