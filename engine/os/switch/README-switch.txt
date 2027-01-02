Fallout 2 Handheld for Nintendo Switch —— 安装与使用说明
====================================================

本构建产物只含开源引擎（.nro/.nso）与项目侧配置/字体资产覆盖层，不含任何《辐射 2》游戏本体文件、不含密钥。

1. 引擎与项目覆盖层（解压 SD-Overlay 到 SD 根目录）
-------------------------------------------------
  - 把本包里的 fallout2-ce.nro（若改名请改回）放到 SD 卡的  sdmc:/switch/fallout2-ce.nro 。
  - 若下载的是 SD-Overlay 目录/压缩包：直接解压到 SD 卡根目录，即可写入：
      sdmc:/switch/fallout2-ce.nro
      sdmc:/switch/fallout2-handheld/ce.dat/        （MiSans 中文字体与掌机中文 UI 资产，必须保留）
      sdmc:/switch/fallout2-handheld/ddraw.ini
      sdmc:/switch/fallout2-handheld/handheld_guide.txt
      sdmc:/switch/fallout2-handheld/mods/mods_order.txt
      sdmc:/switch/fallout2-handheld/mods/*.ini

2. 放游戏本体数据（先放游戏，再覆盖上面的项目包）
-----------------------------------------------
  - 在 SD 卡建立  sdmc:/switch/fallout2-handheld/ ，把你合法拥有的游戏目录【里面】的文件直接放进去
    （正确：sdmc:/switch/fallout2-handheld/master.dat；不要多套一层变成 .../Fallout 2/master.dat）。
  - 支持原版游戏数据与 HF 1.6.2D 整合目录。若使用 HF 1.6.2D，可用
      python3 tools/audit_hf162d.py --game-dir "<你的 HF 目录>" --build-fix-only
    生成 releases/zz_hf162d_handheld_fix.dat 放到游戏目录 mods/ 下（纯原版游戏目录不要放这个 HF 修复包）。
  - 整合包文件多，建议用读卡器在电脑上拷贝，比 Switch 端解压 zip 快得多。

3. 启动方式（已实机验证）
------------------------
  - 推荐 NSP 前端：在 TooTallNate 官方生成器 https://nsp-forwarder.n8.io/?advanced 中把目标 NRO 路径设为
    sdmc:/switch/fallout2-ce.nro 生成标准 NSP，用 DBI 安装到 HOME 菜单。以后升级引擎只需替换 SD 上的
    sdmc:/switch/fallout2-ce.nro，不用重装 NSP。
  - 或 Title Takeover：按住 R 启动一个商业游戏进入全内存 hbmenu，再运行 fallout2-ce.nro。
  - 不建议从相册 applet 模式运行（可用内存较小）。

4. 手柄与触控（Switch 原生键位）
--------------------------------
  - Switch 版默认开启「Swap A/B & X/Y」（abxy_swap=1）与 Switch 提示图标：物理 A = 确认/攻击，物理 B = 返回/取消，X/Y 与图标一致。
  - 若 SD 上旧的 fallout2.cfg 里已有 abxy_swap=0，请在「掌机与 Mod 控制中心 → 操控手柄」把「互换 A/B 与 X/Y（Switch Layout）」打开一次（或把配置改成 abxy_swap=1、button_style=1）。
  - 主菜单根层级按返回不会直接退出游戏；退出请用主菜单「更多」里的显式退出按钮。正常退出请走游戏内退出菜单。

5. 已知限制与日志
----------------
  - 屏幕键盘为英文 ASCII 布局（暂不能直接输入中文角色名）；震动暂不可用。
  - 会话日志：sdmc:/switch/fallout2-handheld/logs/session_latest.log
  - std::terminate 异常日志：同目录 logs/crash_latest.log（静态 NRO 无信号级崩溃捕获，硬崩时该文件可能不存在）。

许可：引擎遵循 Sustainable Use License 1.0；ce.dat 内 MiSans 字体遵循 SIL OFL。游戏与 Mod 素材版权归各自权利人。
