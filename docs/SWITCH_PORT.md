# Nintendo Switch (NX) Port

This adds a Nintendo Switch homebrew target (`.nro` / `.nso`) to the handheld engine using devkitA64, libnx and the official devkitPro SDL2 portlibs. The touch UI, touch HUD, virtual sticks, MiSans Chinese UI and game logic are unchanged.

## What changes

| Path | Purpose |
|---|---|
| `engine/cmake/toolchain/switch.cmake` | devkitA64 toolchain (keeps C++ exceptions/RTTI, adds `-D_GNU_SOURCE`) |
| `engine/CMakeLists.txt` | `SWITCH` build: portlibs SDL2/zlib, EGL/GLES2 link set, NACP → NSO → NRO packaging, excludes desktop tools |
| `engine/src/platform/switch/switch_platform.*` | Mounts SD (`sdmc:`) and `chdir`s into `sdmc:/switch/fallout2-handheld` |
| `engine/src/win32.cc`, `engine/src/svga.cc` | `opengles2` renderer, screen keyboard hint, device-aspect 480-line logical resolution, fullscreen |
| `engine/src/touch.h`, `engine/src/settings.h`, `engine/src/game_config_migration.cc` | Switch shares handheld touch-only defaults (MUI, touch HUD); native Nintendo button layout by default |
| `engine/src/error_report.cc`, `engine/src/action_log.cc` | Static NRO (no `dlfcn`) and libnx signal limits (`SA_SIGINFO` unavailable): keep `std::terminate` hook and write session logs to SD |
| `engine/src/file_find.*`, `engine/src/save_storage.cc`, `engine/src/tile.cc` | newlib/POSIX compatibility (`DT_UNKNOWN` fallback via `stat()`, `O_DIRECTORY`/`O_CLOEXEC` guards) |
| `engine/src/mainmenu.cc`, `engine/src/mui_main_menu.cc`, `engine/src/mui_preferences.cc` | Switch root-menu anti-quit on Esc/Back; gamepad B back support in preferences loop |
| `.github/workflows/switch-build.yml` | GitHub Actions build on official `devkitpro/devkita64` container |
| `engine/os/switch/` | NRO icon and install guide |

## Build (GitHub Actions)

The `Switch (NX) build` workflow runs on pushes/PRs to `main` (touching `engine/**` or `releases/**`) and via manual `workflow_dispatch`. It cross-compiles inside `devkitpro/devkita64:latest` and uploads artifact `fallout2-handheld-switch`:

- `fallout2-ce.nro`, `fallout2-ce.nso` — homebrew binaries;
- `README-switch.txt` — installation guide;
- `SD-Overlay/switch/...` — ready-to-extract SD tree containing `switch/fallout2-ce.nro` and `switch/fallout2-handheld/` project overlay (`ce.dat/`, `ddraw.ini`, `handheld_guide.txt`, `mods/mods_order.txt`, `mods/*.ini`). Contains **only project files** — no game data, no keys and no NSP.

## SD card layout

1. Place `fallout2-ce.nro` at `sdmc:/switch/fallout2-ce.nro`.
2. Put your legally owned Fallout 2 / HF 1.6.2D folder contents (including `master.dat`, `critter.dat`, `data/`) directly into `sdmc:/switch/fallout2-handheld/` so `sdmc:/switch/fallout2-handheld/master.dat` exists (do not leave an extra nested folder like `Fallout 2/`).
3. Overlay the `SD-Overlay/` contents onto the SD card root. For HF 1.6.2D mod packs, also copy `zz_hf162d_handheld_fix.dat` (generated via `python tools/audit_hf162d.py --game-dir "<HF folder>" --build-fix-only`) into `mods/`; omit that HF-only pack for plain vanilla game data.

## Launch (verified on real Switch hardware)

- **Recommended NSP forwarder**: generate a standard forwarder with TooTallNate's generator at <https://nsp-forwarder.n8.io/?advanced> with target path `sdmc:/switch/fallout2-ce.nro` and install via DBI. Updating the engine only requires replacing `sdmc:/switch/fallout2-ce.nro` on SD.
- **Title Takeover**: hold **R** while launching a retail game to enter full-memory hbmenu, then run `sdmc:/switch/fallout2-ce.nro`. Avoid Album applet mode (smaller memory pool).

## Controls and known limitations

- **Native Nintendo face layout by default on Switch**: `abxy_swap = true` and `button_style = 1` default on `__SWITCH__` because SDL2's Switch controller driver maps by Xbox position. Physical **A** confirms/attacks, physical **B** backs out, matching `[A]`/`[B]` prompt labels. Existing `fallout2.cfg` values override defaults (toggle "Swap A/B & X/Y (Switch Layout)" in Settings if upgrading an old config).
- **Root-menu anti-quit and exit cleanup**: Esc/Back on the root title menu does not quit the game on Switch (explicit Exit lives in the More drawer). Exit does not explicitly unmount the SD device in `atexit` (libnx unmounts on process exit; explicit unmount could deadlock). Session logs are written to `sdmc:/switch/fallout2-handheld/logs/session_latest.log`.
- Text input uses SDL2's built-in **ASCII-only** screen keyboard (no Chinese character names via keyboard yet). Haptics are not enabled. Signal-level crash handlers are unavailable on static libnx NRO; `std::terminate` reports and session logs go to `sdmc:/switch/fallout2-handheld/logs/`.
