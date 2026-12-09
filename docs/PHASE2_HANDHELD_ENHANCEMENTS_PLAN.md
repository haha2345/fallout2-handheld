# 《辐射 2》掌机版（HF 1.6.2D）二期五项现代化掌机功能工程实施方案

本文档定义《辐射 2》Android 掌机版二期五项体验增强功能的完整技术方案、配置持久化结构、交互边界与验收标准。所有功能均作为可选项接入 `fallout2.cfg` 的 `[handheld]` 配置节与游戏内“掌机控制中心 / 游戏文件”设置页，玩家可随时按个人习惯独立开启或关闭。

---

## 一、五项功能工程概览对比

| 功能名称 | 配置开关与持久化键 | 核心触点模块 | 解决的掌机痛点 |
| --- | --- | --- | --- |
| 背包物品防丢锁与废品一键交易 | `item_lock_junk`、`locked_item_pids`、`junk_item_pids` | `mui_inventory.cc`、`mui_barter.cc`、`inventory.cc` | 避免触屏拖拽或连点误卖任务关键装备，并省去战后逐格点击售卖数十件战利品的重复操作。 |
| 战斗单步纯移动悔棋撤销 | `combat_move_undo` | `combat_tactics.{h,cc}`、`player_commands.cc`、`combat.cc` | 消除小屏幕或摇杆误触六角格导致的走错位浪费行动点，同时严禁任何攻击或随机检定后回退。 |
| 大地图行军倍速与侦察预警卡 | `worldmap_speed_ctrl`、`worldmap_speed` | `mui_worldmap.cc`、`worldmap.cc` | 缩短前期无车阶段跨城跑图的现实等待时间，并在触发野外遭遇时用高对比战术横幅清晰预警。 |
| 三套装备预设一键换装 | `loadout_presets_enabled`、`loadout_presets` | `mui_inventory.cc`、`touch_hud.cc`、`exploration_ux.cc` | 支持在战斗装、交涉装与技术/开锁装之间一键切换护甲和左右手装备，免去频繁翻找背包。 |
| 局域网二维码扫码无线传档 | `lan_save_transfer` | `lan_save_transfer.{h,cc}`、`mui_preferences.cc`、`mui_loadsave.cc` | 无需插拔数据线或折腾 Android 分区权限，手机或电脑浏览器扫码即可无线备份、下载与导入存档。 |

---

## 二、总体架构约束

1. **渲染期只读与主循环异步执行**：
   `MuiScreen::build(MuiContext& ui)` 运行在 `renderPresent()` 渲染栈内部。任何涉及物品转移、穿脱装备、坐标回退、地图加载或模态对话框的操作，一律通过 `inventoryQueueAction()`、`barterQueueAction()`、`combatTacticsUpdateInCombat()` 或界面 `runPending()` 在主循环安全阶段执行。
2. **零硬编码中文与字库 100% 覆盖**：
   C++ 源码内不硬编码任何中日韩字符（`REQ-CJK-03`）。新增 UI 文案统一分配在 `files/ce.dat/text/{english,chinese,cht}/game/ce.msg` 的 `1571..1614` 区间，分别以 `cp1252`、`gb18030`、`cp950` 编码保存，并强制通过 `MiSans-Medium.ttf` 的 `cmap` 字形覆盖校验，杜绝出现缺字方块。
3. **纯逻辑分层可测试**：
   PID 集合解析与序列化、锁定与废品互斥状态机、三套装备预设编解码、二维码矩阵编码等纯算法抽离至无 SDL 依赖的策略层（`exploration_ux_policy.{h,cc}` 与独立辅助函数），纳入 `ctest` 自动化回归测试。

---

## 三、分项详细工程设计

### 1. 背包物品“锁定防误卖/防误丢”与“废品标记 + 一键上桌交易”

#### 1.1 数据与配置模型
- `settings.handheld.item_lock_junk`（`bool`，默认 `true`）：总开关。关闭时隐藏锁/废品角标、详情栏标记按钮及交易页一键上废品按钮，且不拦截丢弃与交易。
- `settings.handheld.locked_item_pids`（`std::string`，默认空）：升序逗号分隔的物品原型编号（`pid & 0xFFFFFF`），如 `"7,74,242"`。
- `settings.handheld.junk_item_pids`（`std::string`，默认空）：升序逗号分隔的废品原型编号列表。
- **互斥与安全不变量**：
  - 同一物品 PID 不能同时处于“锁定”和“废品”状态：设为锁定时自动从废品集合移除；设为废品时自动从锁定集合移除。
  - 货币瓶盖（`PID_BOTTLE_CAPS = 41`）禁止标为废品，防止一键清废品时把现金误摆上交易桌。

#### 1.2 UI 布局与交互流程
- **角标视觉反馈**：在背包列表（`mui_inventory.cc`）与交易四栏列表（`mui_barter.cc`）绘制物品格时，对已锁定物品在格子右上角绘制琥珀金底 `[锁]` 徽章，对废品物品绘制暗绿底 `[废]` 徽章。
- **详情栏快捷标记**：在玩家自身背包查看物品详情（`InventoryScreen::buildItemInfo`）底部，提供并排双按钮 `[锁定防丢]` / `[已锁定]` 与 `[标为废品]` / `[已标废品]`，点击即时切换并自动写回 `settingsSave()`。
- **防误丢/防误卖拦截**：
  - 在背包界面将已锁定物品拖入右侧丢弃区时，拦截 `InventoryActionType::Drop`，播放警告音并弹出通知“该物品已锁定，无法丢弃或出售”。
  - 点击背包左下角 `[全部丢弃]` 时，自动过滤掉所有已锁定物品；若列表全部为锁定物品，则提示已跳过锁定物品。
  - 在交易界面点击、手柄按 `X` 快移或拖拽玩家侧已锁定物品至交易桌（`LIST_PLAYER -> LIST_PLAYER_TABLE`）时，直接拦截并弹出上述锁定提示（与队友交换装备 `partyMemberBarter` 时允许正常调配，或同样提示解锁后再转移以防误给 NPC 商人）。
- **交易界面一键上废品**：
  - 在 `BarterScreen::build` 底部中央天平控制区（非队友交易时），将原 `[配平瓶盖]` 区域布局为紧凑双按钮 `[上废品]` + `[配平]` + 右侧红色大按钮 `[交易]`。
  - 新增 `BarterActionType::MoveAllJunk`：在 `inventory.cc` 交易主循环中遍历当前左侧角色背包，跳过当前已穿戴在护甲槽/左右手槽的物品与已锁定物品，将其余命中 `junk_item_pids` 的物品整组移入 `playerTable`，并刷新交易总额与音效。

---

### 2. 战斗单步纯移动“悔棋撤销”

#### 2.1 状态快照与严防刷骰子（Anti-Save-Scum）规则
- `settings.handheld.combat_move_undo`（`bool`，默认 `true`）：战斗移动悔棋开关。
- 快照数据结构 `CombatMoveUndoSnapshot`：
  - `bool valid = false;`
  - `int originTile = -1;`
  - `int originRotation = 0;`
  - `int originAp = 0;`
  - `int originFreeMove = 0;`
  - `int originHp = 0;`
  - `int mapId = -1;`
  - `int elevation = 0;`
- **记录规则**：
  - 仅当 `isInCombat()`、当前行动者为 `gDude`、未开启自动战斗（`!settings.handheld.combat_auto`）且未处于“抵近并攻击”（`!combatTacticsIsApproaching()`）时生效。
  - 在 `playerMoveTo()` 调用 `dudeRunToTile / dudeMoveToTile` 之前，若当前无有效快照（或玩家上次位置等于快照起点），记录玩家当前 `tile`、`rotation`、`gDude->data.critter.combat.ap`、`_combat_free_move`、当前生命值及所在地图楼层。这样玩家连续点两步微调走位也可一键退回本次移动起点；退回后快照重置，下次移动可重新记录。
- **立即失效触发器（触发任一条件立刻清空快照）**：
  1. 发起任何攻击或抵近攻击（`playerAttack`、`combatTacticsAttack`、`_combat_attack_this`、`combatTacticsNotifyAttackImpact`）。
  2. 使用手上物品、战术快捷打药或投掷物（`playerUseActiveItemOn`、Quick Meds Belt 使用药品）。
  3. 使用主动技能（`playerUseSkillOn`）。
  4. 打开背包并发生战斗内换装/扣减背包 AP，或生命值发生任何增减（`critterGetHitPoints(gDude) != originHp`，例如踩中陷阱、辐射或火焰伤害）。
  5. 回合结束、战斗结束、地图或楼层切换、读档或开启自动战斗。

#### 2.2 UI 与安全回退执行
- 当快照 `valid == true`、`gDude->tile != originTile`、`!animationIsBusy(gDude)` 且被恢复的 AP 大于 0 时，在 `combatTacticsDrawOverlay(ui)` 屏幕底部中央偏上绘制琥珀金高对比胶囊按钮：`[撤销移动 (+N AP)]`。
- 点击该胶囊按钮时仅置位 `gPendingMoveUndo = true`；在下一帧主循环 `combatTacticsUpdateInCombat()` 中安全执行：
  - 调用 `objectSetLocation(gDude, originTile, originElevation, nullptr)` 与 `objectSetRotation(gDude, originRotation, nullptr)`；
  - 恢复 `gDude->data.critter.combat.ap = originAp` 与 `_combat_free_move = originFreeMove`；
  - 调用 `_obj_process_seen()`、`tileCenter(originTile)`（若镜头偏离）、`tileWindowRefresh()` 与 `interfaceRenderActionPoints()`，播放清脆机械回退音效并清空快照。

---

### 3. 世界大地图行军倍速档位（`1x / 2x / 3x`）与野外侦察预警卡

#### 3.1 零数值偏差的倍速时间步进
- `settings.handheld.worldmap_speed_ctrl`（`bool`，默认 `true`）：大地图倍速与侦察增强开关。
- `settings.handheld.worldmap_speed`（`int`，取值 `1 / 2 / 3`，默认 `1`）：当前行军倍速档位。
- **数学一致性保证（不改变遇敌率、油耗与时间流速比）**：
  在 `worldmap.cc` 中，大地图每步位移由 `wmTravelTickDue(now)` 控制（默认节拍为 `worldmapTravelDelay`），而随机遭遇判定在 `wmRndEncounterOccurred()` 中有一道 `1500 ms` 真实时间节流锁，旅途回血在 `wmTravelUpdate()` 中有一道 `1000 ms` 真实时间节流锁。
  启用 `S` 倍速（`S ∈ {1, 2, 3}`）时，同步将上述三个真实时间间隔除以 `S`：
  - 行军步进间隔：`effectiveDelay = max(1u, worldmapTravelDelay / S)`
  - 随机遭遇检定节流：`effectiveRndCooldown = 1500u / S`
  - 旅途自然回血节流：`effectiveHealInterval = 1000u / S`
  - 遭遇闪烁动画等待：`200 / S`
  由此保证每走过一个世界子格（Subtile）触发的游戏内时钟推进（`18000` ticks）、汽车油耗（`100`）、野外回血次数以及随机遭遇掷骰次数与 `1x` 原版严格相等。

#### 3.2 大地图顶部倍速胶囊与野外遭遇预警横幅
- 在 `WorldmapScreen::build` 顶部状态条（日期/油量卡片）右侧紧邻位置新增一键循环按钮 `[行军 1x]` / `[行军 2x]` / `[行军 3x]`（处于 `2x/3x` 时以琥珀金高亮描边，同时支持手柄在世界地图按 `LB/RB` 快捷切档）。
- 当 `state.encounter == true`（触发野外遭遇或特殊奇遇闪烁阶段）时，在大地图顶部中央渲染工业风 CRT 侦察预警横幅（普通遭遇显示警报橙 `[! 发现野外遭遇]`，特殊奇遇显示亮金 `[★ 发现特殊奇遇]`），与随后的高对比大按钮侦察确认框平滑衔接。

---

### 4. 三套装备预设（战斗装 / 交涉装 / 技术装）一键换装

#### 4.1 持久化编码与槽位定义
- `settings.handheld.loadout_presets_enabled`（`bool`，默认 `true`）：装备套装预设开关。
- `settings.handheld.loadout_presets`（`std::string`）：分号分隔的 3 组槽位，每组为 `armorPid,leftPid,rightPid`（0 表示该部位留空/徒手），例如 `"232,396,40;74,0,0;17,75,308"`：
  - 预设 1：`战斗装`（主力护甲 + 主副武器）
  - 预设 2：`交涉装`（魅力/外观服饰或便装）
  - 预设 3：`技术装`（携带开锁器、电子开锁器、维修工具、盖革计数器或运动传感器）
- `settings.handheld.active_loadout`（`int`，`0..2`，默认 `0`）：最近一次激活或选中的预设索引。

#### 4.2 界面入口与主循环安全换装
- **背包页一键切换与录制栏**：
  在 `mui_inventory.cc`（仅当查看主角自身背包且非搜刮容器时，`view.critter == gDude && view.container == nullptr`）中栏人物预览框上方或旋转按钮旁增设一排紧凑预设条：`[战斗]`、`[交涉]`、`[技术]`、`[存当前]`。
  - 点击 `[存当前]`：读取当前 `view.armor`、`view.leftHand`、`view.rightHand` 的 `pid & 0xFFFFFF`，写入当前激活的预设槽位并调用 `settingsSave()`，弹出“已保存至 XX 套装”提示。
  - 点击 `[战斗] / [交涉] / [技术]`：激活该槽位；若该槽位尚未保存过任何物品，则直接将当前穿戴保存进去并提示；若已保存，则向背包动作队列投递换装指令（依次将背包内匹配 PID 的护甲移至 `InventoryDropTarget::Armor`、左右手物品移至 `LeftHand / RightHand`，若槽位记录为 `0` 则卸回背包）。
- **探索态战术轮盘快捷换装**：
  在 `touch_hud.cc` 的 `RB` 战术轮盘中（当开启套装预设时）支持一键循环切换下一套已配置的装备预设，在 `explorationUxUpdateFrame()` 主循环中调用 `inventoryEquipFunc / inventoryUnequipFunc` 与 `adjustCritterStatsOnArmorChange`、`intfaceUpdateItems` 完成无感换装，并在战斗中严格遵守换装 AP 规则（战斗中通过战术轮盘切换需至少具备背包行动点，否则提示行动点不足）。

---

### 5. 局域网网页二维码扫码无线传档

#### 5.1 安全网络模型与生命周期
- `settings.handheld.lan_save_transfer`（`bool`，默认 `true`）：无线传档功能开关。
- **按需启停、零后台暴露**：
  不设任何后台线程或常驻端口。仅当玩家在 `设置 -> 游戏文件 -> 局域网扫码传档`（或在 `存读档界面` 点击 `[扫码传档]` 按钮）打开模态窗口 `muiLanSaveTransferRun()` 时：
  1. 创建非阻塞 TCP 监听套接字（跨平台封装 POSIX `socket/bind/listen/accept` 与 Windows `Winsock2`，兼容 Android 真机与桌面调试构建），优先绑定 `0.0.0.0:18220`，若端口占用则回退 `0` 由系统分配临时端口。
  2. 通过 UDP `connect()` 探测路由出口（不发送任何外部数据包）或枚举网卡地址获取本机局域网 IPv4 地址（如 `192.168.x.x`）。
  3. 使用随机种子生成 6 位数字一次性会话密钥 `k`（例如 `839204`），拼装完整访问地址 `http://<IP>:<Port>/?k=839204`。
  4. 在模态界面的 `60 FPS` 帧循环中每帧轮询非阻塞套接字处理 HTTP 请求；玩家点击 `[关闭]` 或按手柄 `B` 退出模态界面时，立即关闭所有客户端连接与监听套接字，清理临时导出缓冲。

#### 5.2 内置纯 C++ 二维码渲染与复古 CRT 网页端
- **纯 C++ 二维码矩阵生成器**：
  内置标准 ISO/IEC 18004 Byte 模式（Version 1–6 自动选型、纠错等级 L、GF(256) Reed-Solomon 纠错码与 8 种掩码惩罚评分择优）纯算法实现，无任何第三方库依赖，直接在掌机屏幕左侧用 `muiFillRect` 渲染带白色静区（Quiet Zone）的高对比度二维码，右侧显示大字号访问网址、一次性 PIN 码、当前存档总数与最近一次传输状态。
- **网页端功能与 ZIP 读写流水线**：
  - `GET /?k=<PIN>`：返回单文件自包含响应式 HTML5 页面（Pip-Boy 琥珀绿 CRT 主题，兼容 iOS Safari、Android Chrome 与桌面浏览器），表格列出所有已占用存档槽位（显示 `SLOTnn` 编号、存档备注名、主角姓名、游戏内年月日时间、快速存档/自动存档标记）。
  - `GET /download?k=<PIN>&slot=<N>`（或 `slot=all`）：在内存中按标准 ZIP（Store / CRC32，零损快速打包）将该槽位目录（含 `SAVE.DAT`、地图 `.sav`、`PREVIEW.PNG` 等全部文件）或全部非空槽位打包为 `fallout2_slot_XXXX.zip` / `fallout2_saves_all.zip` 流式返回浏览器下载。
  - `POST /upload?k=<PIN>`（二进制流或 `multipart/form-data` 上传 `.zip`，上限 `64 MB`）：写入临时文件后直接调用引擎现有的 `ImportArchive::open()` 解析 `.zip` 内容：
    - 若压缩包内含 `SLOTnn/SAVE.DAT` 目录结构，则按槽位安全导入（若目标槽位空闲则原位写入，若已占用则可通过网页勾选“覆盖同名槽位”或“导入到新空闲槽位”，默认安全导入到新空闲手动槽位以防误覆盖玩家旧档！）；
    - 若压缩包内直接是单个槽位的文件集合（根目录含 `SAVE.DAT`），则自动分配至 `lsgFindFreeManualSlot()` 空闲槽位写入。
    - 校验拒绝一切含 `..` 路径穿越或非存档目录结构的非法条目；导入完成后立即执行 `saveStorage::openDirectories()` 与 `lsgMobileRefreshSlots()`，网页端与掌机屏幕同步提示导入成功。

---

## 四、测试与发布验收清单

1. **纯算法单元测试（`exploration_ux_policy_test`）**：
   - 验证物品锁定/废品列表增删、去重、互斥规则及瓶盖防误标废品保护。
   - 验证三套装备预设字符串的序列化、反序列化、越界槽位容错与默认值。
   - 验证内置二维码编码器对典型局域网传档 URL（`http://192.168.1.108:18220/?k=654321`）生成的矩阵尺寸、定位图案（Finder Patterns）与掩码合法性。
2. **多语言与中文字库覆盖测试**：
   - `cjk_font_coverage_test` 校验简繁 `ce.msg`（含新增 `1571..1614`）及内置真实攻略 `handheld_guide.txt` 全部字符在 `MiSans-Medium.ttf` 中 100% 命中，0 缺字。
   - `chinese_ui_localization_test` 校验简繁英三语 `ce.msg` 消息编号严格对齐。
3. **引擎编译与自动化回归**：
   - WSL2 `linux-asan`（开启 AddressSanitizer）完整编译零警告，且 `ctest` 全部测试套 100% 通过。
4. **Android Release 打包与产物校验**：
   - 运行 `tools/build_apk.ps1` 编译并签名 `releases/Fallout2-Handheld-HF162D-v1.1.0-arm64.apk`，更新 `.sha256` 校验文件，并通过 `python tools/verify_release.py` 全量校验。
