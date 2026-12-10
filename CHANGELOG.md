# 版本更新记录（Changelog）

本项目版本与 Git 标签严格遵循 **`vMAJOR.MINOR.PATCH`**（每次发布递增 `PATCH`，[VERSION](VERSION) 与 [engine/VERSION](engine/VERSION) 保持完全同步）。每次版本更新均在此归档更新明细与对应版本的实机功能截图，最终安装包体积、SHA-256 校验和与 `.apk.sha256` 侧车文件统一发布于 [GitHub Releases](https://github.com/haha2345/fallout2-handheld/releases)。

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
