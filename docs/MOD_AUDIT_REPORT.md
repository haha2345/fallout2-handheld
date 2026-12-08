# HF 1.6.2D Android 掌机版多 Mod 逆向与兼容性审计报告

> **审计基准**：`FalloutHF162_a.7z` + `HF162D补丁.zip`（覆盖）对比 `Fallout2-Mobile-chs-cht-arm64.apk` 与 `SFALL_COMPATIBILITY.md`  
> **审计工具**：[analyze_binaries.py](../tools/analyze_binaries.py)、[audit_hf162d.py](../tools/audit_hf162d.py)  
> **修复产物**：`releases/zz_hf162d_handheld_fix.dat`（494,839 bytes，74 文件）、`releases/mods_order_handheld.txt`、`releases/handheld_overlay/`（7 个物理 GBK `.ini`）

---

## 一、轨道 A：二进制、Hook 与字体机制逆向对比（`rea` 探测 + Python PE/ELF 静态分析）

### 1.1 `morluto/rea` 工具链探测记录

- 执行 `npx -y rea-agents@latest --help` 时，npm 输出 `EBADENGINE` 告警：`rea-agents@7.0.0` 要求 Node.js `^22.23.4 || ^24.22.1 || >=26.12.1`，而本地环境为 `v22.14.0`（npm `11.1.0`）。
- 经 `npm view rea-agents@7.0.0` 验证，该包依赖 `playwright-core`、`@lydell/node-pty` 等大型/原生编译模块；在本地环境中 `npx -y rea-agents@latest --help` 挂起超过 67 秒无输出且无本地 Ghidra 后端，因此中止并改用自研 Python PE32 / ELF64 静态分析器 [analyze_binaries.py](../tools/analyze_binaries.py) 完成全部导出表、导入表、区段与字符串逆向对比（原始 JSON 导出至 `audit_work/track_a_binaries.json`）。

### 1.2 PC 端 DLL（x86 PE32）vs Android 端引擎（ARM64 ELF64）对比

| 模块 | 来源 | 架构 / 大小 | 关键导出 / 依赖 | 核心机制与掌机移植结论 |
| --- | --- | --- | --- | --- |
| `ddraw.dll` (HF162D) | `HF162D补丁.zip` | PE32 x86 (`0x14c`), 901,120 B | 25 导出 (`DirectDrawCreate`, `DirectDrawCreateEx`, `DirectInputCreateA` 等); 导入 `KERNEL32/USER32/ADVAPI32/SHELL32/ole32/PSAPI/DDRAW` | **sfall 4.4.9 (2026)**；读取 `ddraw.ini`、`mods\mods_order.txt`、`TranslationsINI`、`sfall.dat`；注入 `fallout2.exe` 内存 Hook。**Android CE 不加载此 DLL**。 |
| `ddraw.dll` (HF162A) | `FalloutHF162_a.7z` | PE32 x86 (`0x14c`), 900,608 B | 同上 25 导出 | **sfall 4.4.8 (2025)**；HF162D 仅将其升级至 4.4.9。 |
| `fallout2font.dll` | `FalloutHF162_a.7z` | PE32 x86 (`0x14c`), 53,248 B | 9 导出 (`ClearFont`, `GetTextHeight`, `GetTextWidth`, `InitFont`, `SelectFont`, `SplitText`, `TextOutput`, `TextOutputL`, `TextOutputX`) | 依赖 `GDI32.dll` (`CreateFontA`, `CreateDIBSection`, `TextOutA`, `GetTextExtentPoint32A/W`) 与 `fallout2font.ini` (`Tahoma` / `宋体`, `CodePage=0`)。**Android CE 完全不使用此 DLL**。 |
| `f2_res.dll` | `FalloutHF162_a.7z` | PE32 x86 (`0x14c`), 290,816 B | 1 导出 (`Initialize`) | Mash 高清补丁（含 `Chinese 1.02` 签名），依赖 `d3d9.dll` / `d3dx9_31.dll` / `f2_res.ini` / `f2_res.dat`。CE 原生支持 `.edg` 卷屏边界，**不加载此 DLL**。 |
| `libfallout2-ce.so` | `Fallout2-Mobile-chs-cht-arm64.apk` | ELF64 AArch64 (`0xb7`), 6,106,880 B | 依赖 `libm.so`, `libOpenSLES.so`, `libdl.so`, `liblog.so`, `libandroid.so`, `libGLESv1_CM.so`, `libGLESv2.so`, `libc.so` | 原生 C++ 移植引擎，内置 SDL2 渲染、DAT2/sfall VM（报告版本 `4.3.4`）与 51 个 `HOOK_*` 枚举（部分未实现）。 |

### 1.3 字体与编码加载机制关键差异（P0 风险根源）

通过静态分析 `libfallout2-ce.so` 与 APK 内 `assets/ce.dat/fonts/cjk/font.ini`：
1. **TrueType 字体加载链**：CE 按 `fonts\<lang>\font.ini` → `fonts\chs\font.ini` / `fonts\cht\font.ini` → `fonts\cjk\font.ini` → `fonts\font.ini` 查找 TTF（`ce.dat` 内置 `NotoSansSC.ttf` 与 `NotoSansTC.ttf`）。
2. **语言解码器选择**：引擎日志签名 `Game language: %s -> %s (TEXT folders: chs=%d cht=%d)` 与 `CHS: Chinese TrueType fonts enabled (encoding %s, dir %s)` 表明：
   - 当 `fallout2.cfg` 设置 `language=chs` / `chinese` 时，CE 使用 **GBK** 解码器读取 `.msg` 与游戏文本；
   - 值得注意的是，APK 自带的 `ce.dat/fonts/cjk/font.ini` 默认写为 `encoding=Big5` 且 `fileName=NotoSansTC.ttf`（繁体字形）。若后续引擎打包未覆盖 `fonts/chs/font.ini` 为 `NotoSansSC.ttf` + `encoding=GBK`，部分简体字形会退化为繁体异体字形（需 Wave 1B/引擎打包阶段配合配置 `fonts/chs/font.ini`）。
3. **混用 UTF-8 的后果**：HF162D 原包大量 `.ini`（如 `ddraw.ini`、`sfall-mods.ini`、`fo2tweaks.ini`、`rpu.ini`）为 **UTF-8** 编码；在 CE 按 GBK 解析时，注释或配置值中的多字节 UTF-8 字符会产生乱码甚至干扰节头解析。

---

## 二、轨道 B：8 大类跨 Mod 审计结果（AUD-01 ~ AUD-08）

全量扫描共覆盖 **33 个活跃层**（`master.dat`、`critter.dat`、`sfall.dat [HF162D]`、含 `WM_CHS_v0.5.dat` / `DOGMET.dat` / `Z_UP_video.dat` / `D_car.dat` 在内的 27 个活跃 Mod，以及最高优先级的散文件 `data/`）与 **10 个禁用 Mod**，完整结果保存于本地 `audit_work/audit_results.json`。

### AUD-01：同名 `.int` 脚本覆盖冲突（1,754 个生效脚本，1,256 个非完全一致覆盖）

> [!CAUTION]
> **P0 级加载顺序 Bug**：原版 `mods_order.txt` 将 `talking_heads_audio.dat` 放在 `talking_heads.dat` **之后**！而 `talking_heads_audio.dat` 内包含 **59 个旧版 `.int` 脚本**，`talking_heads_that_rpu_map_update_patch.dat` 仅修补了其中 41 个，导致其余 **18 个脚本被降级**（丢失 RPU 2.4.34 过程与 Talking Heads 新增过程）。

- **被 `talking_heads_audio.dat` 降级的 18 个脚本**（以 `scripts\cck9.int` 最典型：`rpu.dat` 72 procs → `talking_heads.dat` → `talking_heads_audio.dat` 暴跌至 33 procs，丢失 `Node001..Node016`、`Node800`、`Check_*_Third_Of_Areas`）：
  `acklint.int` (39→19), `acmynoc.int` (88→67), `actemvil.int` (61→41), `cck9.int` (72→33), `dcjoey.int` (79→59), `fcronmey.int` (50→30), `gcgordon.int` (86→49), `hcjacob.int` (101→75), `kcslim.int` (76→53), `mcjonny.int` (59→39), `ncangbis.int` (被散文件救回), `ncmason.int` (118→89), `ocdalia.int` (54→32), `rcmarion.int` (96→76), `rcwade.int` (55→32), `schenry.int` (61→39), `scmira.int` (68→44), `vcwalace.int` (98→78)。
- **已核查**：`talking_heads.dat` 与 `talking_heads_audio.dat` 的 59 个重名文件 **100% 为 `.int` 脚本，无任何音频/文本重叠**。因此只需在 `releases/mods_order_handheld.txt` 中将 `talking_heads_audio.dat` 移至 `talking_heads.dat` **之前**，即可在不丢失任何语音的前提下完全消除这 18 个脚本降级。
- **散文件 `data\scripts\*.int` 覆盖（12 个）**：
  - `gl_ammomod.int`、`gl_damage_info.int`、`gl_useable_jerky.int`：独立全局脚本。
  - `cmangel.int`：与 `x_rpu_companion_expansion.dat [HF162D]` 字节级完全一致（130,916 B，308 procs）。
  - `ncangbis.int`：在 `x_rpu_companion_expansion.dat`（101 procs）基础上合入了 Talking Heads 补丁（102 procs，新增 `TH_Version` 与 `art\heads\abottbf1.frm`），属于良性合入。
  - `vccasidy.int`（44,966→46,272 B，95→90 procs）、`kcsulik.int`（107→104 procs）、`nhmyron.int`（181→180 procs）、`ectrappr.int`（26→45 procs，合入 Talking Heads）、`abbey.int`、`ncr2.int`、`vctyctyd.int`：经校验其引用的 `.msg` ID 均存在于对应中文 `.msg` 中；其中 `vccasidy.int` 配套 HF162D 更新的 `VCCasidy.msg`。

### AUD-02：GVAR / MVAR 全局与地图变量检查

- `data\VAULT13.GAM`：`master.dat` 与 `rpu.dat` 均对齐为 **796 个 GVAR**（0..795）。
- 全量 `.int` 字节码扫描检出 6 处静态常量栈匹配越界（`cmangel.int` / `fcelgrd.int` / `ncstilit.int` `-1`、`wsterm4b.int` `-100`、`dctyler.int` / `mcjo.int` `864000`），经复核均为计算表达式（如 `global_var(X)` 之前栈上保留的秒数常量 `864000` 或条件返回值 `-1`）所致，**无真实越界 GVAR 写入**。
- `maps\*.gam`：共 13 张地图的 MVAR 数量在 `master.dat` → `rpu.dat` 间有扩展（如 `depolva.gam` 93→131、`depolvb.gam` 6→214），且均由 `rpu.dat` 统一提供配套脚本，未见高优 Mod 截断 `rpu.dat` MVAR 定义。

### AUD-03：`.msg` 语法、残留 `。]`/`]。`、编码与脚本消息引用完整性

- 共扫描 **2,742 个生效 `.msg` 文件**，编码分布：`gbk`: 1,105、`ascii`: 1,132、`gb18030-mixed`: 505（后者全为非中文语系如俄语/波兰语/法语/德语或少量含 Windows-1252 引号的英文 `.msg`）。
- **在所有 CHS 中文 `.msg` 中检出的真实问题（全部已修复并打包）**：
  1. **多行 `#` 英文注释漏 `#` 续行（41 个文件）**：译者将多行英文 `{id}{}{...}` 首行加 `#` 注释后，续行未加 `#` 导致大量裸英文与孤立 `}` 暴露在括号外（如 `abjason.msg`, `abmatt.msg`, `bcjones.msg`, `ccgrdpa.msg`, `ccmandr.msg`, `ccxarn.msg` 含 `${133}` 拼写错写为 `$` 而非 `#`, `epac2.msg`, `epai13.msg`, `fsempter.msg` 多达 98 行等）。
  2. **`//` 注释缺 `#` 前缀（5 个文件）**：`ocgrutha.msg`, `scmerk.msg`, `scrobo.msg`, `gl_RegPoisMod.msg`, `text\chs\game\map.msg`（65 处行尾 `// *.MAP`）。
  3. **DOS EOF 残留 `\x1a`（2 个文件）**：`fcjuavki.msg`, `fcoz7.msg` 文件末尾存在 `0x1A` 控制字节。
  4. **括号外裸中文文本（1 处）**：`cmrhea.msg` 第 191 行 `{751}{}{出发吧老兄！}  出发吧老兄！`。
  5. **残留 `。]` / `]。`（9 个文件，共 22 处）**：HF162D 更新日志声称已全部清除，但实测仍有残留：`bcjones.msg` (ID 4038, 4039)、`cmangel.msg` (ID 520)、`cmrhea.msg` (ID 182, 312, 400, 401, 438, 459, 460)、`ectrappr.msg` (ID 123, 124, 125, 127)、`fcoz9.msg` (ID 136)、`mcMiria.msg` (ID 8006, 8007, 9240, 10033, 10035)、`cmbatai2.msg` (ID 44838)、`proto.msg` (ID 580)、`skill.msg` (ID 210)。
  6. **重复 Msg ID（3 个文件）**：
     - `cmangel.msg`（安琪拉）：第 230–233 行存在空占位 `{338}{}{}`..`{341}{}{}`，排在真正汉化行 236–239 `{338}..{341}` 之前，导致对话被空字符串覆盖！
     - `epac10.msg`：ID `322` 存在一条未删干净的中英混杂草稿行（L117）与正式译文行（L125）冲突。
     - `combatai.msg`（`x_rpu_companion_expansion.dat`）：存在 **47 处重复 ID**（70010–71105 英文未译块排在汉化块之前）。
  7. **跨 Mod 覆盖与缺行（已合并补齐）**：
     - `audio_chs.dat [HF162D]` 覆盖 `rpu_chinese_simplified.dat [HF162D]` 时意外丢失 `ccxarn.msg` 的 ID `900, 901` 与 `epac10.msg` 的 ID `1703`（原 `rpu_chinese_simplified.dat` 已有译文）；
     - `HF162D` 散文件 `VCCasidy.msg` 相比 `rpu_chinese_simplified.dat` 丢失了 `{30300}{}{[下一句]}`；
     - `ncftully.msg` 缺 `7700..7708`（9 条）、`bcjones.msg` 缺 16 条、`cmrhea.msg` 缺 13 条、`map.msg` 缺 4 条、`scrname.msg` 缺 3 条，均已从对应英文原版补全回退条目。
  - **说明**：`WM_CHS_v0.5.dat`（汉化路标，2 个 FRM）、`Z_UP_video.dat`（高清开场动画 `intro.mve`）、`D_car.dat`（完整车辆模型含大地图车辆图标；`A/B/C_car.dat` 为互斥备选皮肤保留注释）及 `DOGMET.dat`（狗肉补丁：`ecdogmet.int` 48 procs、无 RPU 过程回退、0 个 sfall opcode/hook）均已完成兼容性校验并在 `mods_order_handheld.txt` 中启用；`DOGMET.dat` 内 `ecdogmet.msg` 的 2 处 `。]` 与重复 ID `1110` 已并入修复包清零。P0 新音乐补丁 44 首曲目位于活跃 `data/sound/music/`，`sound_new.dat` 为可选 F3/NV 音效替换（原整合包默认禁用）。
  - **`.msg` 补充回填与对话指令扫描升级**：[audit_hf162d.py](../tools/audit_hf162d.py) 已扩展扫描 `gsay_reply`（`0x811E`）、`gsay_option`（`0x811F`）、`gsay_message`（`0x8120`）、`giq_option`（`0x8121`）与 `message_str`（`0x80FC`），修复前检出的 10 处“英文有、中文缺”对话引用（`bcjones`、`ccxarn`、`epac10`、`ncftully`）已全部由 `zz_hf162d_handheld_fix.dat` 补全（修复后缺失数为 **0**）。
  - **麦丽雅（`Miria_V1.dat`）vs `x_rpu_companion_expansion_v50_hotfix.dat` 说明**：`Miria_V1.dat` 同时提供了 `scripts\mcmiria.int`（85 procs）与 `text\chs\dialog\mcMiria.msg`（535 IDs）；`v50_hotfix` 仅提供英文 `text\english\dialog\mcmiria.msg`（829 IDs，无 `.int`），因此两者在运行期不会发生 ID 错配，`mcMiria.msg` 仅修复了 5 处 `。]`。

### AUD-04：`.msg` 音频键名与 `sound/Speech/` 断链及大小写检查

- 共索引 `sound/Speech/` 语音相关文件 **11,400+ 条**（含 `master.dat`、`talking_heads_audio.dat`、`cassidy_voice_joey_bracken_hq.dat` 及 `Fallout 2/data/sound/Speech/` 散文件）。
- 校验 **3,449 条** 非空 `{audio}` 引用：
  - **缺失音频文件 49 条**：绝大多数为 Talking Heads 预留 `.txt/.lip` 口型文件但无 `.acm` 音频（如 `epac10` `DEX52/109/36/51`、`epac11` `CAT2`、`fclaocho` `LAO33/39`、`hcsteve` `STEVE35`、`mcmiria` `MIRIA33`、`ncangbis` `ABSHP38/39`、`ncrenesc` `RENE15/34..38`、`ncsalvat` `SALVA2/5`），以及 `ahelder` `aeld14a..d`、`ncnikki` `NIKKI120..129`、`kcsulik` `slk10b`、`schenry` `HENRY/HENRY1414`、`scmira` `SKERI136`、`newr1` `made_man_name`（脚本动态占位）。
  - **大小写差异 633 处**（如 `.msg` 写 `aeld1`，实际文件为 `sound\Speech\ELDER\AELD1.ACM`）：在 `.dat` 打包内通过 `db.cc` 大小写不敏感二分查找可正常命中；**但若散文件直接裸放于 Android/Linux 大小写敏感文件系统会断链**，需保持语音以 `.dat` 形式挂载（`talking_heads_audio.dat` 等）。

### AUD-05：`npcarmor.ini` 与队友换甲 FID 存在性检查

> [!WARNING]
> **P1 隐身/缺失贴图 Bug**：`mods\npcarmor.ini` 中 5 名女性队友（`[7]` 麦丽雅、`[8]` 安琪拉、`[9]` 赛瑞、`[10]` 瑞亚、`[14]` 拉拉）的 `CombatMk3=16777372` 指向 `critters.lst[156]` (`HFCABL`)，但全量 29 个层中 **`art\critters\hfcabl*` 为 0 个文件**！装备对应护甲时会导致 `gl_npcarmor.int` 报 `[Error] NPC armor mod: Adjust FID missing` 或模型隐身。已在修补包 `mods\npcarmor.ini` 中将其回退修复为 `16777376`（`hfcmbtb`，实际存在 66 个 FRM）。

### AUD-06：sfall 扩展指令与 Hook 兼容性审查（对比 `SFALL_COMPATIBILITY.md`）

全量 1,754 个生效脚本共检出 97 个 sfall opcode、49 个 `sfall_func*`、59 个 Hook 注册点，其中 **18 处存在 P0 级别 CE 兼容风险**：

1. **【P0 致命阻断】`rpu_chinese_simplified.dat` → `scripts\glochkzf.int`**：
   - 反编译确认其逻辑：`game_loaded` 后检测 `eax_available`（CE 固定返回 `0`）与 `sfall_ver_major < 5`（CE 返回 `4`，成立），随后调用 `call_offset_v2(0x4C5C24, ...)`（CE 禁用 `🚫`）并直接落入 **`message_box("ERROR\n\n'...' not disabled\nFallout 2 must be restarted!")` + `signal_close_game()`**！
   - **后果**：若不修补，游戏在 Fallout2-CE 启动首帧即弹窗强退。
   - **已修复**：在 `zz_hf162d_handheld_fix.dat` 中打包了修补版 `scripts\glochkzf.int`（将偏移 `346` 的 `eax_available` 改为跳转至 `478` 直接执行 `set_global_script_repeat(0)` 安全退出）。
2. **【P0 严重不兼容 Mod】（已在 `mods_order_handheld.txt` 中默认禁用）**：
   - `InventoryFilter.dat` (`gl_invenfilter.int`)：硬编码 x86 `fallout2.exe` 地址调用 `read_int`（`0x59E96C`, `0x59E948`）、`call_offset_v0/v3`（`0x476394`, `0x470650`）以及 CE 未实现的 `get_current_inven_size`。
   - `F2MechanicsMiniRework.dat`（`gl_aimedmisses`, `gl_medtoolsmod`, `gl_partyskillbooksmod`, `gl_sneak_detection`, `gl_statsrecalculation`, `gl_stealing_mod`, `gl_yzsecondaryattackmod`, `gl_zregpoismod`, `gl_ztraits_plus`）：大量使用 `read_byte/int/string`、`write_int`、`call_offset_v0..v4`、`HOOK_SNEAK (39)`、`HOOK_TARGETOBJECT (42)`、`HOOK_ROLLCHECK (46)`、`HOOK_ADJUSTPOISON (44)`、`set_fake_perk_npc`、`has_fake_perk_npc`、`interface_overlay`、`set_spray_settings`。
3. **【P1 局部功能风险】（已通过 `.ini` 开关隔离）**：
   - `fo2tweaks.dat`：`improved_grenades=1` 对应的 `gl_g_grenades_anywhere.int` 使用 `HOOK_TARGETOBJECT (42)` 与 `HOOK_ONEXPLOSION (36)`（CE 不支持 `🚫`）→ 已在修补版 `mods\fo2tweaks.ini` 中设为 `improved_grenades=0`；其余不兼容模块（`gigolo_limit=0`, `min_light_level=0`, `run_speed=0`）原包已默认关闭。
   - `sfall.dat` → `gl_partycontrol.int`：含 `read_byte`、`set_dude_obj`、`HOOK_SETGLOBALVAR (29)`，在 `mods\sfall-mods.ini` 中 `Mode=0` 时保持安全不激活。
   - `rpu.dat` → `gl_k_goris_derobing.int` / `gl_k_walking_speed.int`：调用 `fs_seek`/`fs_read_short`/`fs_write_short`（CE 未实现，实测仅跳过动画加速并打印 `low frame count`，不崩溃）。

### AUD-07：`.ini` / `.cfg` 编码、BOM 与语法校验（29 个文件）

- **UTF-8 编码问题（8 个文件）**：`ddraw.ini`（HF162A & HF162D）、`F2MechanicsMiniRework.ini`、`fo2tweaks.ini`、`party_orders.ini`、`rpu.ini`、`upu.ini`、`sfall-mods.ini` 均为 UTF-8（无 BOM，但中文注释/节名在 GBK 解析下异常）。均已转换或重编码为纯净 **GBK（无 BOM）**。
- **节头语法错误**：`mods\sfall-mods.ini` 第 1 行 `[Highlighting]  [高亮显示]` 与第 46 行 `[CombatControl]  [战斗控制]` 缺少 `;` 注释符！导致 CE 解析 `mods\sfall-mods.ini|Highlighting|` 时可能匹配失败。已修复为 `[Highlighting] ; [高亮显示]` 与 `[CombatControl] ; [战斗控制]`，并将 `Highlighting\Key=0`（避免与 `fo2tweaks` 高亮冲突）。

### AUD-08：`maps.txt` 与 `elevators.ini` 校验

- `data\data\maps.txt`：共 173 张地图（ID `0..172`），无重复 ID，纯 ASCII。仅 5 个原版/RPU 占位空条目（`v15entb.map`, `ncrex.map`, `bhrndmnt.map`, `07desert.map`, `epamain.map`）无对应 `.map` 文件（正常历史占位）。
- `mods\elevators.ini`：纯 ASCII，全部 `ID1..ID4` 均在 `0..172` 合法范围内，0 处错误。

---

## 三、修复包内容与部署注意事项

### 3.1 产物清单与 DAT2 自检结果

1. **`releases/zz_hf162d_handheld_fix.dat`**（494,839 字节，共 **74 个条目**）：
   - 66 个清洗/补全并统一为纯净 GBK 编码的 `.msg` 文件（含 `ecdogmet.msg`，全部通过 `parse_msg_file` 校验，**post_errors = 0**）；
   - 7 个修复/转码的 `.ini` 配置文件（`ddraw.ini`、`mods\npcarmor.ini`、`mods\sfall-mods.ini`、`mods\fo2tweaks.ini`、`mods\rpu.ini`、`mods\upu.ini`、`mods\party_orders.ini`），同时已导出物理文件至 `releases/handheld_overlay/`，且引擎 `sfall_ini.cc`/`sfall_config.cc` 已补齐 VFS 回退读取；
   - 1 个关键启动防闪退脚本补丁（`scripts\glochkzf.int`）。
   - **DAT2 二分查找与解压自检**：`OK: 74 entries strictly sorted & verified via db.cc binary search + zlib`（反斜杠路径、无前导斜杠、严格按 `path.lower().encode('ascii')` 升序排列）。
2. **`releases/mods_order_handheld.txt`**：
   - 调整 `talking_heads_audio.dat` 置于 `talking_heads.dat` 之前；
   - 启用 `WM_CHS_v0.5.dat`、`DOGMET.dat`、`Z_UP_video.dat`、`D_car.dat`；
   - 注释禁用 `InventoryFilter.dat`、`F2MechanicsMiniRework.dat`、`sound_new.dat` 等；
   - 将 `zz_hf162d_handheld_fix.dat` 置底作为最高优先级 `.dat` 补丁。

### 3.2 打包/集成阶段必读注意事项（残留散文件优先级陷阱）

> [!IMPORTANT]
> Fallout 2 / CE 的 VFS 优先级为 **`data/` 散文件 > `mods_order.txt` 底部 `.dat`**！

因此集成与真机部署时需遵循以下 3 点（已内置于 [deploy_to_handheld.ps1](../tools/deploy_to_handheld.ps1)）：
1. **散文件覆盖问题**：原整合包 `data\text\CHS\` 下存在 `dialog\VCCasidy.msg`、`dialog\ectrappr.msg`、`game\map.msg`、`game\scrname.msg` 四个散文件。`deploy_to_handheld.ps1` 部署时会自动清理这 4 个旧散文件，防止屏蔽 `.dat` 内的修复。
2. **磁盘 `.ini` 读取**：`deploy_to_handheld.ps1` 会将 `releases/handheld_overlay/` 下的 `ddraw.ini` 与 6 个 `mods\*.ini` 同步推送为物理磁盘文件；同时引擎侧也加入了 VFS 回退读取作为双保险。
3. **中文字体配置**：CE 已内置 `MiSans-Medium.ttf` 与 `MiSansLatin` 字体（`ce.dat/fonts/cjk/font.ini`），无需手动配置外部 `NotoSansSC.ttf`。
