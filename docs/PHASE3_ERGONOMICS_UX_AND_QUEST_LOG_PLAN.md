# 《辐射 2》掌机版（HF 1.6.2D）三期人体工学重构、全操作闭环与任务日志工程方案

> **目标基线**：`v1.1.1`（`HEAD=0eee884`） → 目标版本 `v1.2.0`
> **核心硬件靶标**：5.5 英寸 `1920×1080`（16:9 横屏，约 `400 PPI`，逻辑视口约 `640×360 dp` ~ `683×384 dp`，`1 dp ≈ 0.16 mm`）内置实体手柄安卓掌机（如 Retroid Pocket 6）及 Android 平板。
> **设计准则**：物理人体工学达标、现代 CRPG/战术游戏手柄直觉对齐、所有交互路径 100% 状态机闭环（零死胡同、零焦点死区、零模式吞没）。

---

## 一、需求分析与人体工学基线

### 1.1 物理人体工学硬指标（5.5 英寸掌机基准）

在 5.5 英寸 1080p 屏幕上，PC 端“靠鼠标像素级悬停”与普通手机移植“满屏塞微缩按钮”都会导致高频误触与视觉疲劳。本方案确立以下刚性物理阈值：

| 人体工学指标 | 刚性下限 | 推荐区间 | 当前 `v1.1.1` 违规点 |
| :--- | :---: | :---: | :--- |
| **触控独立热区最小尺寸** | `36 × 36 dp`（`5.8 mm`） | `40 × 42 dp`（`6.4–6.7 mm`） | 攻击模式芯片仅 `26 dp` 高；结束回合仅 `30 dp` 高；背包套装栏仅 `24 dp` 高；交易底栏三钮宽仅 `26–40 dp`。 |
| **相邻危险热区安全间距** | `4 dp` + `4 dp` Hit-Slop 拦截 | `5–6 dp` | 武器模式芯片点击偏出边缘直接穿透到底层地图格，引发战斗误走位扣 AP。 |
| **中文字符最小物理字高** | `10.0 dp`（`1.6 mm`） | 正文 `12.5–15 dp`，角标 `10–11 dp` | 战术轮盘扇区文字下限 `7.0 dp`（`1.1 mm`）；手柄底栏缩放后约 `7.4 dp`；背包分类签 `7.5 dp`。 |
| **同屏非模态交互浮卡上限** | 最多 `1` 张中央交互卡 | 手柄态边缘常驻控件 ≤ 3 组 | `HandheldSettings` 20+ 项默认全开，小地图、队友条、快捷拾取、开锁条、装弹横幅、气泡可同屏叠加。 |
| **高频快捷操作步数上限** | ≤ 2 步（按住+推摇杆松开） | 1–2 步直达，禁止轮盘内翻页 | 战术轮盘塞入 14+4 项触发翻页，选第 2 页道具需 5 步且破坏角度肌肉记忆。 |

### 1.2 六大核心业务痛点与需求拆解

| 需求编号 | 模块 | 现状缺陷本质 | 目标闭环体验 |
| :--- | :--- | :--- | :--- |
| **REQ-ERG-01** | **手柄技能与物品目标施放** | `touchControlsProcessGamepad` 完全未感知 `gameMouseGetMode() >= GAME_MOUSE_MODE_USE_CROSSHAIR`；直控模式下无准星可选目标，按 `A` 仍走 `playerPrimaryAction` 普通交互，按 `B` 无法取消，且排除了 `gDude` 导致无法对自己用急救/医疗。 | 选定主动技能或“对目标使用物品”后，自动切入**临时战术准星态**：智能初筛吸附（急救吸自己/伤员，开锁/陷阱吸门箱/陷阱）、摇杆微调或十字键左右快速轮换目标、`A` 施放技能并复位、`B` 随时取消。 |
| **REQ-ERG-02** | **废土任务日志与追踪系统** | 原版 `PipboyScreen::buildQuests` 仅能按城市翻查，无“进行中/已完成”全局汇总，接/交任务静默无反馈，跨城跑腿时 `Select` 情报卡看不到外地任务。 | 新增**实时任务状态追踪器**：接取/完成弹出 CRT 横幅提醒；Pip-Boy 与 `LB` 轮盘直达四态任务日志（`进行中 / 已完成 / 全部 / 按地区`）；支持最多 3 条置顶追踪，联动 `Select` 情报卡与世界大地图目的地脉冲靶标。 |
| **REQ-ERG-03** | **双轮盘减负与手势闭环** | `RB` 战术轮盘混塞低频配置与固定物品共 18 项导致翻页，硬编码 `U"More"`，仅支持按键后二次按 `A`。 | 剥离 5 项低频设置，双轮盘均锁定 **单页 ≤ 8 扇区**（固定角度肌肉记忆）；同时支持**“短按驻留 + A 确认”**与现代主机主流**“按住肩键 + 推摇杆 + 松开即触发”**双模式。 |
| **REQ-ERG-04** | **HUD 降噪、热区与战斗手柄** | 默认全开浮层挤压视野；战斗态 `LB/RB` 覆盖了轮盘语义；二期“纯移动悔棋”缺少手柄直达键与动态提示；全局改键污染菜单导航。 | 提供三档 HUD 复杂度预设（默认“掌机推荐档”）与中央浮卡互斥锁；补齐 `38–42 dp` 触控热区；战斗纯移动后按 **`B` 键一键悔棋退 AP**；自定义改键严格隔离在地图探索/战斗层，不破坏菜单 UI 键位。 |
| **REQ-ERG-05** | **背包三栏操作闭环** | 套装按钮“点击即换装”导致三槽非空后无法将新配装存入他槽；`[锁定/废品/轮盘]` 藏在右侧长文本滚动底部被裁剪，`mui_focus` 拒绝注册导致十字键永远移不过去；按 PID 全局锁死阻碍出售多余同名武器。 | 解耦“换装”与“选槽保存/长按覆盖”；将物品标记操作提至右栏底部**常驻不裁剪工具条**并同步注入 `X` 键动作菜单；升级为**“保底锁定（保护已穿戴件及最后 1 件，放行多余战利品）”**。 |
| **REQ-ERG-06** | **交易台与控制中心闭环** | 交易底栏在 `~100 dp` 宽度内横塞 3 个按钮致严重挤压，手柄逛商店无聚焦物品名称/属性预览；控制中心顶栏 5 页签与左栏 6 栏目双导航抢空间，即时保存与灰色失效 `[应用]` 按钮自相矛盾。 | 交易台底栏改为**上下双层宽按钮**并新增**手柄聚焦物品实时检视条**；控制中心改为顶层单级模式切换（浏览掌机页时收起左栏释放 25% 宽度），统一掌机页即时落盘契约并移除无效 `[应用]` 按钮。 |

---

## 二、整体架构约束与状态机实施方案

### 2.1 全局工程红线（Invariants）

1. **渲染期只读（Render-Pass Read-Only）**：`MuiScreen::build(MuiContext& ui)` 运行在 `renderPresent()` 栈内，严禁直接修改世界对象、背包槽位或地图状态；所有动作必须经 `gameCommandPost`、`inventoryQueueAction`、`barterQueueAction` 或主循环 `UpdateFrame()` 异步消费。
2. **零硬编码文本与三语字形 100% 校验**：新增 UI 文案统一分配在 `engine/files/ce.dat/text/{english,chinese,cht}/game/ce.msg` 的 **`1615..1674`** 区间（分别严格使用 `cp1252`、`gb18030`、`cp950` 编码，繁体注意避开 Big5 尾字节 `0x7D '}'` 裸露或确保通过 `message_dbcs_test`），全部字符必须通过 `MiSans-Medium.ttf` 零缺字测试。
3. **`SAVE.DAT` 二进制零侵入**：任务接取序号与置顶状态绝不篡改原版 `SAVE.DAT` 字节流，确保与 PC 版 HF 1.6.2D / RPU 双向无线传档 100% 兼容；扩展元数据存储在存档槽目录侧车文件 `SLOTxx/handheld_meta.ini`（随局域网扫码 ZIP 自动打包同步）。

---

### 2.2 子系统一：手柄技能与物品目标施放闭环（`REQ-ERG-01`）

#### 状态机闭环流转
```text
[正常探索/战斗态 (steer_mode = 0 直控 或 1 准星)]
   │
   ├── 触发源 1：Skilldex 选定技能 (开锁/偷窃/陷阱/急救/医疗/科学/维修)
   ├── 触发源 2：背包/快捷栏选择 "Use On (对目标使用物品)"
   ▼
[进入 TargetingOverride 瞄准覆盖态] (条件: gameMouseGetMode() >= GAME_MOUSE_MODE_USE_CROSSHAIR)
   ├─ 1. 挂起摇杆直控走路：即使 steer_mode == 0，左摇杆也立即接管虚拟准星平移
   ├─ 2. 首帧智能初筛吸附 (initTargetingCursor)：
   │     • 急救 / 医疗 / 治疗针类物品 → 优先吸附血量不满的同层队友或主角 gDude 本人
   │     • 开锁 / 陷阱 / 维修 / 科学 / 撬棍绳索 → 优先吸附当前 gAdsorbedTarget，其次 8 格内最近可作用门/箱/陷阱/终端
   │     • 偷窃 → 优先吸附 6 格内最近非敌对活体 NPC
   ├─ 3. 目标微调与快速切换：
   │     • 左摇杆：连续移动准星，靠近合法目标自动磁吸并显示目标名 + 技能成功率/物品名胶囊
   │     • 十字键 ◀ / ▶（或 LB / RB）：在当前视野所有合法候选目标间按屏幕 X 坐标确定性循环跳选（含 gDude 自身！）
   ├─ 4. 终态出口（严格闭环，无悬挂状态）：
   │     • 按 [A] 且已吸附合法目标 T → 调用 playerUseSkillOn(skill, T) 或 playerUseActiveItemOn(T) → 成功后复位 GAME_MOUSE_MODE_MOVE，恢复原 steer_mode
   │     • 按 [A] 但目标非法/过远 → 弹出世界反馈气泡并保持瞄准态（允许重选，不浪费操作）
   │     • 按 [B] → 播放取消音效，立即调用 gameMouseSetMode(GAME_MOUSE_MODE_MOVE)，恢复原 steer_mode
   │     • 打开 NearbyList (Y) 或点选消歧列表选定目标 T → 检测处于 TargetingOverride 时直接对 T 执行技能/物品，而非 playerPrimaryAction
```

#### 关键代码触点
* **`engine/src/touch_controls.cc`**：
  * 新增 `isGamepadSkillTargetable(Object* obj, int mouseMode)`：解除 `obj != gDude` 限制；放行同层 `gDude`、活体 NPC/队友、容器/门、带脚本或可交互的 `OBJ_TYPE_SCENERY` / `OBJ_TYPE_MISC` / 地面陷阱 `OBJ_TYPE_ITEM`。
  * 在 `touchControlsProcessGamepad` 顶部提取 `bool targetingMode = gameMouseGetMode() >= GAME_MOUSE_MODE_USE_CROSSHAIR;`，追踪 `gPrevTargetingMode` 处理进入首帧的智能落点与退出清理。
  * 拦截 `GamepadButton::B`（优先退出 `targetingMode`）、`DPadLeft/Right`（调用 `cycleSkillTarget(-1/+1)`）与 `GamepadButton::A`（分发 `playerUseActiveItemOn` / `playerUseSkillOn`）。
* **`engine/src/exploration_ux.cc`**：
  * 抽出公共分发函数 `explorationUxExecuteOrApplyActiveMode(Object* target)`，统一替换 `exploration_ux.cc:2056`（消歧列表）与 `2074`（附近交互列表）中的硬编码 `playerPrimaryAction`。
  * 在 `drawLockAssistBar`（`1518` 行）上锁辅助条激活且无模态窗口时，支持手柄按 **`X` 键** 直接触发 `LockpickSkill`（按钮文案前缀 `[X] 开锁 (85%)`），长按 `X` 触发 `LockUseItem`。
* **`engine/src/touch_hud.cc`**：
  * `buildGamepadHints` 检测到 `targetingSkill() != SKILL_INVALID || gameMouseGetMode() == GAME_MOUSE_MODE_USE_CROSSHAIR` 时，底部提示条独占显示：`[LS] 准星  [◀▶] 切换目标  [A] 施放  [B] 取消`。

---

### 2.3 子系统二：废土任务日志、动态提醒与跨城追踪（`REQ-ERG-02`）

#### 数据模型与侧车持久化（`engine/src/quest_tracker.{h,cc}`）

复用 `pipboy.cc` 已加载的 `gQuestDescriptions`（`location`, `description`, `gvar`, `displayThreshold`, `completedThreshold`），不重复解析 `quest.txt`：

```cpp
enum class QuestFilterTab : int {
    Active = 0,    // 进行中（置顶优先 -> 当前城市优先 -> 最新接取倒序）
    Completed = 1, // 已完成（最新完成倒序）
    All = 2,       // 全部已知任务
    ByArea = 3,    // 按城市分组（保留原版习惯）
};

struct QuestItemView {
    int questIndex;          // gQuestDescriptions 稳定索引（或 location*10000 + gvar 复合键）
    int locationMsgId;       // map.msg 城市名 ID
    std::string locationName;
    std::string description;
    int gvar;
    bool completed;
    bool pinned;             // 玩家手动置顶追踪（上限 3 条）
    bool isCurrentCity;      // 是否属于玩家当前所在地图对应城市
    uint32_t acceptedSeq;    // 接取先后递增序号
    uint32_t completedSeq;   // 完成先后递增序号
};
```

* **防误报状态同步状态机**：
  * **冷启动 / 读档 / 新开档（`questTrackerSyncBaseline()`）**：当 `lsgLoadGame` 或新游戏初始化完成时，扫描一遍所有 `gQuestDescriptions`，将已满足 `value >= displayThreshold` 的任务静默记入快照表（**不弹任何通知**），并从当前槽位 `SLOTxx/handheld_meta.ini`（无槽位时回退内存态）加载 `pinned_keys` 与 `accepted_seq`。
  * **运行时增量轮询（`questTrackerPollTransitions()`）**：在世界主循环每 `400 ms` 及退出对话界面（`GameMode::kDialog` 结束帧）比对 `gGameGlobalVars[gvar]`：
    * `prev < displayThreshold && curr >= displayThreshold && curr < completedThreshold` → 分配新 `acceptedSeq`，触发琥珀金 CRT 顶部通知卡 **`[新接任务] 克拉马斯：营救托尔的婆罗门`** + Pip-Boy 滴声；若当前置顶数 `< 3`，可选自动置顶。
    * `prev < completedThreshold && curr >= completedThreshold` → 分配 `completedSeq`，自动移除 `pinned` 标记，触发亮绿 CRT 通知卡 **`[任务完成] 克拉马斯：营救托尔的婆罗门`**。
  * **存读档与扫码传档闭环**：在 `lsgSaveGame` 成功后将当前内存态写入对应 `SLOTxx/handheld_meta.ini`；`lan_save_transfer.cc` 的 `SLOTxx` 递归打包器对 `.ini` 白名单放行，跨设备传档后置顶任务与接取顺序无损保留。

#### 多端 UI 联动触点
1. **Pip-Boy 任务中心全面升级（`mui_pipboy.cc`）**：
   * 在 `Section::Quests` 右侧 CRT 面板顶部增设 4 段式切换栏：`[进行中 (N)]`、`[已完成 (M)]`、`[全部 (N+M)]`、`[按地区]`（手柄按 `LT / RT` 切段，上下键滚任务，按 **`X` 键** 或点击右侧星标按钮 `[★ 追踪]` / `[☆ 追踪]` 置顶或取消）。
   * 列表每行采用高可读双行结构：首行左侧 `[★]` + `[城市胶囊]` + 任务正文（`14 dp`），已完成项以暗绿配勾选图标展示。
2. **一秒直达入口（`touch_hud.cc` + `pipboy.h`）**：
   * 扩展 `PipboyOpenIntent` 新增 `PIPBOY_OPEN_INTENT_QUESTS = 2`，`LB` 系统轮盘新增 **`[任务日志]`** 扇区，战斗外一键直达 Pip-Boy 任务页；`Select` 区域情报卡底部亦提供 `[查看全部任务]` 按钮。
3. **跨城追踪抬头可见（`exploration_ux.cc` + `mui_worldmap.cc`）**：
   * `Select` 区域情报卡分两栏显示：**`当前地区任务`** + **`追踪中任务（含目标城市名）`**，走出城门也不丢失目标。
   * 世界大地图（`mui_worldmap.cc`）：若某城市包含 `pinned == true` 的未完成任务，在该城市绿点外围绘制呼吸闪烁的琥珀金菱形追踪框，并在右侧城镇按钮旁置顶琥珀金 `★` 标。

---

### 2.4 子系统三：双轮盘精简与“按住-拨动-松开”人体工学（`REQ-ERG-03`）

1. **严格单页 ≤ 8 扇区规划（彻底废除轮盘翻页）**：
   * **`LB` 系统轮盘（固定 8 扇区，12 点钟顺时针）**：
     `0: 背包` | `1: 角色档案` | `2: 任务日志(新)` | `3: Pip-Boy/休息` | `4: 自动地图` | `5: 技能面板(Skilldex)` | `6: 快速存档` | `7: 系统菜单/控制中心`。
   * **`RB` 战术轮盘（动态 4~8 扇区，绝不超过 8 项）**：
     `0: 快捷医疗带` | `1: 切换装备预设` | `2: 主动声呐搜索` | `3: 自动战斗开关` + `4..7: 最多 4 个玩家背包自定义固定道具`。
   * *移除出轮盘的 5 项低频配置*：血条模式、走近攻击开关、射程预览开关、小地图开关、自动战斗风格（统一留在控制中心第 3 页签，避免污染高频战斗肌肉记忆）。
2. **双模手势状态机（兼容单手快拨与点击驻留）**：
   * 记录肩键按下时刻 `openTime`：
     * **快拨流（Hold & Flick）**：按住 `LB/RB` 期间推动左摇杆（模长 `>= 0.35`）选中扇区，松开 `LB/RB` 时立即触发该扇区并关闭轮盘（耗时 `< 0.4s`，1 次按键闭环）；若推过摇杆后又把摇杆放回中心死区（`< 0.20`）再松开肩键，则视为放弃选择直接关闭轮盘。
     * **驻留流（Tap & Pick）**：轻点 `LB/RB`（`< 220 ms` 内松开且期间未推摇杆），轮盘保持驻留打开，允许用摇杆/触屏慢慢挑选并按 `A` 确认、`B` 取消。
3. **可读性与本地化修复（`mui_radial.cc`）**：
   * 扇区最大数量降至 8 后，圆盘半径充裕，将扇区标签最小字号从 `7.0 dp` 提升至 **`10.0 dp`**；超长名称扇区内截断为前 4 字，轮盘正中央轴承区实时双行大字（`13 dp`）显示当前高亮扇区的**完整名称与剩余数量/AP 消耗**。
   * 将 `mui_radial.cc:61` 兜底分页文案 `U"More"` 替换为 `ce.msg` ID `1615`（`更多 / More`）。

---

### 2.5 子系统四：5.5" HUD 降噪、热区扩容与战斗手柄闭环（`REQ-ERG-04`）

1. **触控热区物理尺寸达标改造表（`hud_layout.cc` + `touch_hud.cc`）**：

   | 控件组 | 现尺寸 (`v1.1.1`) | 新尺寸 (`v1.2.0`) | 物理高度 (`400 PPI`) | 说明 |
   | :--- | :---: | :---: | :---: | :--- |
   | 四角触控按钮 `kButton` | `38 × 38 dp` | **`42 × 42 dp`** | `6.7 mm` | 手柄激活时自动淡出隐藏，纯触控时显著降低点偏率。 |
   | 武器攻击模式条 `Modes` | 框 `34 dp`（实高 `26 dp`） | **框 `44 dp`（实高 `36 dp`）** | `5.8 mm` | 芯片外围额外增加 `4 dp` Hit-Slop 吞噬边缘误触，防止穿透走位。 |
   | 右侧战斗组 `EndTurn / EndCombat` | `88 × 30 dp` | **`94 × 38 dp`** | `6.1 mm` | 符合拇指右侧握持弧线点击热区。 |

2. **中央交互浮卡互斥协调器（`exploration_ux.cc`）**：
   * 在 `explorationUxDrawHudInteractive` 中引入单一裁决优先级：
     `重叠点选消歧卡` > `智能开锁辅助条` > `悬浮快捷拾取卡` > `脱战双持快速装弹提示`。高优先级卡片激活时，低优先级卡片自动抑制不渲染，杜绝多卡叠罗汉。
3. **三档 HUD 视觉复杂度预设（控制中心一键应用）**：
   * **纯净经典档**：关闭小地图、左缘队友条、快捷拾取卡、脱战装弹卡，仅保留核心状态胶囊与武器台；
   * **掌机人体工学档（新默认）**：`hud_minimap_size = Small`，左缘队友条默认折叠为紧凑角标（点按或进战关注时展开），开启互斥快捷拾取与开锁辅助；
   * **平板全辅助档**：展开中号雷达与完整队友头像条。
4. **战斗手柄 `B` 键悔棋闭环与改键作用域隔离**：
   * **战斗 `B` 键优先级链**（`combat_tactics.cc` / `touch_controls.cc`）：
     `关闭已打开的轮盘/弹窗` → `取消当前瞄准部位/投掷选点/待确认目标` → **`若 combatTacticsCanUndoMove() 为真，一键执行纯移动撤销（退还 AP）`** → `若自动战斗运行中，立即中断自动战斗`。
   * `[撤销移动 (+N AP)]` 琥珀胶囊在手柄激活时自动渲染 **`[B] 撤销移动 (+N AP)`**，同时底部 `GamepadHints` 限制同屏最多 **5 项**（可悔棋时动态高亮显示 `[B] 撤销移动`）。
   * **改键分层（`gamepad_input.cc`）**：新增 `gamepadUiPressed()`（仅应用 Xbox/Switch `abxy_swap`，不受 `gamepad_remap` 影响）供 `mui_focus.cc` 与所有菜单屏幕使用；`gamepadPressed()`（应用自定义 `gamepad_remap`）仅供地图探索与战斗主循环使用。彻底避免玩家对调探索按键后导致菜单无法确认/返回。

---

### 2.6 子系统五：背包三栏闭环修复（`REQ-ERG-05`）

1. **三套装备预设“换装”与“录制”彻底解耦（`mui_inventory.cc`）**：
   * 将套装栏高度从 `24 dp` 增至 **`30 dp`**。
   * **短按 `[战斗] / [交涉] / [技术]`**：若槽位为空，直接存入当前穿戴并激活；若槽位非空，执行一键换装。
   * **点击 `[存当前]`**：不再盲目覆盖当前 `activeIdx`，而是切换进入 **`保存目标选择态`**（套装栏高亮闪烁提示 `存入槽位：`），此时再点击 `[战斗] / [交涉] / [技术]` 任意一槽即把**当前身上穿戴的装备**覆写进该目标槽，按 `B` 或再次点 `[取消]` 退出保存态。
   * **快捷进阶手势**：在任意套装按钮上**长按 `450 ms`**（触屏或手柄聚焦长按 `A`），直接将当前身上装备覆写进该槽并触发手柄短震反馈。
2. **破除 `[锁定 / 废品 / 固定轮盘]` 手柄焦点死区（`mui_inventory.cc`）**：
   * 将这三个操作从右栏 `inventory.info.item` 滚动文本流末尾剥离，移至右栏底部 `[装备 / 使用]` 主按钮正上方的**常驻固定工具行（高 `30 dp`，不受文本滚动裁剪）**：`[锁 锁定]` | `[废 废品]` | `[◎ 轮盘]`。
   * 手柄十字键从物品网格向右移动焦点时，无论物品描述有多长，均可 100% 稳定聚焦到这三个按钮；同时在背包格按 `X` 弹出的动作菜单中也同步追加锁定/废品快捷项。
   * 将 `mui_inventory.cc:1480, 1495` 的 `U"ΔAC"` / `U"ΔDMG"` 改为全字库兼容的 `AC` / `DMG` 带正负号差值展示。
3. **“保底锁定”智能防呆规则（`exploration_ux_policy.{h,cc}` + `inventory.cc` + `mui_barter.cc`）**：
   * 新增纯策略函数 `handheldAllowedLockedSaleCount(bool isLockedPid, int totalCarried, int equippedCount)`：
     * 若 `!isLockedPid`：允许出售/丢弃全部 `totalCarried`；
     * 若 `isLockedPid`：必须至少为玩家保留 **1 件（优先保护已穿戴在护甲/左右手上的实例）**，因此可安全出售/丢弃的多余战利品数量为 `max(0, totalCarried - max(1, equippedCount))`。
     * 当多余数量 `> 0` 时，交易界面允许把未穿戴的多余同名武器摆上交易桌（上限卡在保底线）；当仅剩最后 1 件或点击的是已穿戴件时，才拦截并提示“已锁定保底装备”。

---

### 2.7 子系统六：交易四栏与控制中心闭环修复（`REQ-ERG-06`）

1. **交易界面双层中央底栏与手柄物品检视条（`mui_barter.cc`）**：
   * **消除 `99 dp` 三钮挤压**：将天平图标上移融合进中栏差额状态框（`+$120` 旁），释放底部中央 `centerBottom` 全部宽度（约 `140–156 dp`），并将 `bottomHeight` 微调至 `56 dp` 拆为上下两层：
     * 上层（`24 dp`）：双按钮平分 **`[上废品]`**（宽 `~70 dp`）+ **`[配平]`**（宽 `~70 dp`，手柄按 `Select` 触发）；
     * 下层（`28 dp`）：全宽红色主按钮 **`[交易 (OFFER)]`**（宽 `~144 dp`）。彻底告别文字重叠与误触。
   * **新增手柄聚焦物品实时检视条**：在交易界面底部左/右信息区上方（或顶栏下方）增加 `22 dp` CRT 检视条，当手柄焦点落在任意一栏物品 `focusedItem` 上时，即时显示：`物品名称 | 单价 $X | 单重 Y lb | 核心属性（伤害/弹药口径/AC）`，无需逐个长按开菜单即可明明白白买装备。
   * 统一 `handleTap` 与 `handleQuickMove` 的队友交易判断为 `view.partyMemberBarter`。
2. **控制中心单级导航与保存契约统一（`mui_preferences.cc`）**：
   * **消除顶栏+左栏双导航空间浪费**：在界面最顶部设立双模总开关 **`[掌机与 Mod 控制中心]`** ↔ **`[原版游戏与系统设置]`**（支持 `LB / RB` 切换大页签）：
     * 处于 `[掌机与 Mod 控制中心]` 时，**完全收起左侧原版 6 栏目边栏**，让右侧面板 100% 铺满全屏宽度（滑块、多段选项与手柄矢量图解横向空间扩大约 `28%`）；
     * 处于 `[原版游戏与系统设置]` 时，显示左侧 6 栏目（游戏/战斗/声音/画面/游戏文件/关于）与底部的 `[全部重置] + [应用]`。
   * **统一保存契约**：从 `HandheldDisplay` 移除与原版 Display 重复且未走即时保存的 `Font` / `Game text size`（或将其接入 `applyHandheldRowSetting` 即时生效），并在所有掌机页签下**隐藏灰色无效的 `[应用]` 按钮**，底部仅保留 **`[恢复本页掌机默认]`**（确认后立即重置当前掌机页、刷新运行时并 `settingsSave()`）。
   * 在 `LAN 二维码无线传档` 开关行右侧或下方直接内嵌 **`[打开扫码传档服务]`** 快捷按钮，无需绕去原版“游戏文件”页寻找。

---

## 三、分波次实施计划（Milestones）

严格按“高阻断缺陷优先 → 核心新功能 → 全局体验收口”划分为 5 个可独立编译测试的里程碑：

| 阶段 | 里程碑名称 | 核心修改文件 | 交付目标与风险控制 |
| :---: | :--- | :--- | :--- |
| **M1** | **P0 手柄技能/物品瞄准全闭环** | `engine/src/touch_controls.cc`<br>`engine/src/exploration_ux.{h,cc}`<br>`engine/src/touch_hud.cc` | 解决手柄无法开锁/用技能/选自己/取消技能的严重缺陷；接入智能初筛吸附、十字键切目标与开锁条 `[X]` 快捷键。 |
| **M2** | **P0 背包、交易与双轮盘人体工学修复** | `engine/src/mui_inventory.cc`<br>`engine/src/inventory.cc`<br>`engine/src/mui_barter.cc`<br>`engine/src/mui_radial.cc`<br>`engine/src/exploration_ux_policy.{h,cc}` | 修复套装录制死锁、破除背包标记按钮焦点死区、上线保底锁定规则、重构交易双层宽按钮与聚焦物品检视条、精简战术轮盘至 ≤8 项并支持按住松开触发。 |
| **M3** | **P1 废土任务日志与跨城追踪系统** | `engine/src/quest_tracker.{h,cc}` *(新增)*<br>`engine/src/pipboy.{h,cc}`<br>`engine/src/mui_pipboy.cc`<br>`engine/src/mui_worldmap.cc`<br>`engine/src/lan_save_transfer.cc`<br>`engine/CMakeLists.txt` | 实现接/交任务 CRT 动态通知、Pip-Boy 四态筛选与置顶追踪、`LB` 轮盘一键打开任务日志、`Select` 情报卡与世界大地图追踪靶标联动、侧车元数据随存档同步。 |
| **M4** | **P1 HUD 降噪、热区扩容与控制中心整合** | `engine/src/hud_layout.cc`<br>`engine/src/combat_tactics.cc`<br>`engine/src/gamepad_input.{h,cc}`<br>`engine/src/mui_focus.cc`<br>`engine/src/mui_preferences.cc`<br>`engine/files/ce.dat/text/*/game/ce.msg` | 放大触控热区至 `38–42 dp`、实装中央浮卡互斥锁与三档 HUD 预设、绑定战斗 `B` 键纯移动悔棋、隔离菜单与玩法改键作用域、重构控制中心全宽布局与即时保存契约、三语 `ce.msg` 对齐。 |
| **M5** | **全链路自动化测试、APK 构建与真机验收** | `engine/tests/quest_tracker_test.cc` *(新增)*<br>`engine/tests/exploration_ux_policy_test.cc`<br>`tools/verify_release.py`<br>`CHANGELOG.md` / `VERSION` | 跑通 WSL2 ASan+UBSan 全量单测、Android Gradle JUnit 单测、ARM64 Release APK 打包验签与掌机实机截图归档。 |

*(注：前序评估中提出的 `exploration_ux.cc` 与 `mui_preferences.cc` 模块物理拆分作为可选 **M6 重构波次**，在 M1–M5 功能稳定且测试全绿后按纯重构 PR 执行，避免功能开发与大面积代码搬迁混杂。)*

---

## 四、测试方案（Verification & Test Matrix）

### 4.1 C++ 纯逻辑与 ASan/UBSan 单元测试（WSL2 Ninja 构建）

在现有 19 项 `ce_unit_tests` 基础上扩展至 **21 项**：

1. **新增 `engine/tests/quest_tracker_test.cc`**：
   * **基线静默测试**：模拟读档时已有 5 个进行中任务、3 个已完成任务，调用 ` syncBaseline()` 验证返回 0 条弹窗通知；
   * **状态跃迁测试**：模拟 `gvar` 从 `0 -> displayThreshold`（验证产生 `Accepted` 通知且 `acceptedSeq` 递增）、从 `displayThreshold -> completedThreshold`（验证产生 `Completed` 通知且自动解除 `pinned`）、以及一步跳到 `completedThreshold` 的边界行为；
   * **置顶容量与排序测试**：验证最多置顶 3 条（第 4 条拒绝或FIFO提示），验证 `Active` 筛选下 `置顶 > 当前城市 > 最新接取` 的严格偏序关系；
   * **侧车序列化往返测试**：验证 `handheld_meta.ini` 读写对异常空行、非法整数与跨槽位隔离的鲁棒性。
2. **扩展 `engine/tests/exploration_ux_policy_test.cc`**：
   * **保底锁定公式测试**：覆盖 `(未锁定, 任意数量) -> 全放行`、`(已锁定, 背包 1 件未穿戴) -> 可卖 0`、`(已锁定, 背包 3 件含 1 件已穿戴) -> 可卖 2`、`(已锁定, 背包 1 件且已穿戴) -> 可卖 0` 等全部组合；
   * **改键分层测试**（或于 `gamepad_math_test.cc`）：验证自定义交换 `A <-> RB` 后，`gamepadPressed` 反映重映射，而菜单层 `gamepadUiPressed` 仍保持标准确认/切页语义。
3. **三语本地化与字形覆盖门禁**：
   * 运行 `cjk_font_coverage_test`、`chinese_ui_localization_test`、`message_dbcs_test`，校验 `english / chinese / cht` 三份 `ce.msg` 新增 `1615..1674` 条目 ID 100% 对齐、无 Big5 `}` 截断、在 `MiSans-Medium.ttf` 中 **缺失字形 = 0**。

**标准执行命令**：
```bash
cd engine
cmake -S . -B out/build/linux-asan -G Ninja -DFALLOUT_DIAGNOSTICS=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build out/build/linux-asan --target ce_unit_tests -j
ctest --test-dir out/build/linux-asan --output-on-failure
python3 tests/script_serialization_test.py
```

### 4.2 引擎内实景自动回归测试（`dev_autotest.cc` + WSLg ASan）

在 `dev_autotest.cc` 中补充 4 组端到端闭环剧本，开启 AddressSanitizer + UndefinedBehaviorSanitizer 运行：
1. **`handheld_skill_gamepad`**：在直控模式（`steer_mode = 0`）下模拟手柄打开 Skilldex 选“开锁” → 验证自动进入准星态并吸附上锁木门 → 按 `DPadRight` 切至旁边上锁箱子 → 按 `A` 成功执行 `playerUseSkillOn(SKILL_LOCKPICK)` 且鼠标模态自动归位 `GAME_MOUSE_MODE_MOVE`；再选“急救” → 验证默认吸附 `gDude` 本人 → 按 `B` 验证干净取消。
2. **`handheld_quest_lifecycle`**：加载阿罗由/克拉马斯地图 → 置位任务 `gvar` 模拟接任务 → 验证通知入队、`PipboyScreen`“进行中”计数 +1 → 模拟置顶后切大地图校验目标城市追踪标记 → 置位完成阈值验证自动移入“已完成”。
3. **`handheld_inv_barter_ergo`**：背包内录入第 1 套战斗装 → 换穿皮甲测试“存当前 → 选交涉槽”验证第 1 槽未被覆盖 → 手柄焦点右移验证无需滚屏即可点亮常驻 `[锁定]` 按钮 → 捡入第 2 把同名手枪进交易台验证可卖 1 把、留 1 把。
4. **`handheld_combat_undo_b`**：进入战斗纯移动 3 格 → 按手柄 `B` 键 → 验证角色瞬移回起点、AP 全额恢复且无任何 ASan 告警；随后开一枪再按 `B` 键 → 验证悔棋快照已失效不会回退。

### 4.3 Android 构建、JVM 单测与发布离线门禁

```powershell
# 1. Android JVM 单元测试（94+ 用例）
cd engine\os\android
.\gradlew.bat testDebugUnitTest

# 2. 构建 ARM64 Release 签名包并执行全量离线校验
cd ..\..\..
powershell -ExecutionPolicy Bypass -File tools\build_apk.ps1 -Variant Release -Abi arm64-v8a
python -B tools\verify_release.py --require-sha256
```

---

## 五、全链路验收清单（Acceptance Checklist）

只有以下 **26 项验收标准** 全部实测打勾，方可递增版本号并打 Tag 发布：

### A. 手柄技能与目标选择闭环
- [ ] **A1.** 在默认直控移动模式（`steer_mode = 0`）下选择“开锁/陷阱/科学/维修”，推左摇杆不再乱跑，而是平滑移动目标选择准星。
- [ ] **A2.** 选择“急救”或“医疗”技能时，初始目标默认吸附在主角自身或身边受伤队友身上，按 `A` 即可对自己施放治疗。
- [ ] **A3.** 处于技能或“使用物品于（Use On）”瞄准态时，按十字键 `◀ / ▶` 可在视野内所有可作用目标（门、箱、陷阱、机器、NPC、自身）间循环切换高亮。
- [ ] **A4.** 瞄准态下按 `A` 准确执行对应技能/物品（绝不退化为普通开门/普通对话），执行后自动退回常规移动模式；按 `B` 随时取消瞄准并播放取消反馈。
- [ ] **A5.** 瞄准态下通过 `Y` 键“附近物体列表”或触屏“重叠目标消歧框”点选目标时，同样正确释放当前挂载的技能/物品。
- [ ] **A6.** 走到上锁门/箱旁弹出“智能开锁辅助条”时，纯手柄可直接按 `X` 键一键调用队伍最高开锁角色开锁。

### B. 任务日志与跨城追踪系统
- [ ] **B1.** 对话接取新任务时，屏幕顶部弹出琥珀金 `[新接任务]` 提示；完成任务时弹出亮绿 `[任务完成]` 提示；**读档进入游戏时绝不重复误弹旧任务提示**。
- [ ] **B2.** Pip-Boy 任务页顶部具备 `[进行中] / [已完成] / [全部] / [按地区]` 四个标签，手柄 `LT / RT` 与触屏均可顺滑切换，各分类计数准确。
- [ ] **B3.** 在 `[进行中]` 列表按 `X` 键或点击星标可将最多 3 个任务设为“追踪中”，置顶任务自动排在列表最前，完成任务后置顶自动解除。
- [ ] **B4.** 战斗外打开 `LB` 系统轮盘，存在 `[任务日志]` 扇区，点击或松开肩键可一步直达任务列表。
- [ ] **B5.** 在野外或其他城市按 `Select` 打开区域情报卡时，能同时看到“本地活跃任务”与“跨城追踪任务”；打开世界大地图时，含追踪任务的城市有醒目脉冲靶标。
- [ ] **B6.** 通过局域网二维码无线导出再导入存档后，已置顶追踪的任务与接取排序保持不丢失。

### C. 双轮盘、HUD 人体工学与战斗手柄体验
- [ ] **C1.** `LB` 系统轮盘与 `RB` 战术轮盘在装满 4 个自定义道具时，**总扇区数均 ≤ 8 个，完全不出现翻页按钮**，且源码无硬编码英文 `U"More"`。
- [ ] **C2.** 双轮盘同时支持“按住 `LB/RB` + 推摇杆 + 松开肩键立即触发”与“短按打开 + 摇杆选定 + 按 `A` 确认 / 按 `B` 关闭”。
- [ ] **C3.** 轮盘扇区中文字号 ≥ `10.0 dp`，轮盘中心轴承区清晰显示当前指向功能的完整名称与参数（如药品剩余数量）。
- [ ] **C4.** 5.5 英寸屏幕上，四角触控按钮达 `42 dp`，攻击模式芯片可点击高度 ≥ `36 dp`（含边缘防穿透保护），右侧结束回合按钮高度 ≥ `38 dp`。
- [ ] **C5.** 地图中央交互浮卡（消歧卡、开锁条、快捷拾取卡、装弹提示）严格互斥，任意时刻同屏最多出现 1 张。
- [ ] **C6.** 战斗中发生纯移动（未攻击、未吃药、未触发检定）时，屏幕胶囊提示 `[B] 撤销移动 (+N AP)`，按手柄 `B` 键可一键退回移动起点并全额返还 AP。
- [ ] **C7.** 在控制中心自定义重映射探索/战斗按键（如对调 `A` 与 `RB`）后，所有菜单界面（背包、交易、设置、对话框）的确认/返回/切页键位依然保持标准手柄逻辑不错乱。

### D. 背包、交易与控制中心逻辑闭环
- [ ] **D1.** 背包三套预设均已存满装备时，点击 `[存当前]` 可明确选择要覆写 `[战斗] / [交涉] / [技术]` 哪一个槽位（或长按对应槽位直接覆写），绝不发生“点目标槽先把刚配好的装备脱掉”的死锁。
- [ ] **D2.** 背包选中任意长描述武器/护甲时，手柄仅用十字键即可直接从物品格移至右侧常驻的 `[锁定] / [废品] / [固定轮盘]` 按钮，无需预先推右摇杆滚屏。
- [ ] **D3.** 主角装备并锁定某把武器后，搜刮到的第 2 把同型号未装备武器可在交易界面正常出售；当试图出售身上正在穿戴的那把或背包最后 1 把保底武器时，准确拦截并提示。
- [ ] **D4.** 交易界面底部中央改为上下双层宽按钮（上层 `[上废品] + [配平]`，下层全宽 `[交易]`），简/繁/英三语文字均完整舒展无挤压；手柄在商人货物格移动焦点时，检视条实时显示该物品名称、单价、重量与核心属性。
- [ ] **D5.** 控制中心切换至“掌机与 Mod 控制中心”5 个子页时，左侧原版栏目栏自动收起，右侧占满全宽，底部不再显示常灰失效的 `[应用]` 按钮；`LAN 二维码传档` 开关旁可直接点击启动扫码传档。

### E. 构建与质量门禁
- [ ] **E1.** WSL2 `ASan + UBSan` 下 21/21 C++ 单元测试与 `dev_autotest` 新增闭环剧本 0 报错通过；Android `testDebugUnitTest` 全绿；`verify_release.py --require-sha256` 全部检查项输出 `[PASS]`。
