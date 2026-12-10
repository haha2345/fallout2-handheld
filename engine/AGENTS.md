# AGENTS.md

## Scope

This file applies to the `engine/` C++/Android engine subtree of the unified
`haha2345/fallout2-handheld` monorepo (Fallout 2 Handheld for HF 1.6.2D). Read
the root [`../README.md`](../README.md) and [`docs/README.md`](docs/README.md)
before changing code or documentation.

The following local paths are not tracked source directories:

- `dist/`, `out/`, and `../audit_work/` contain disposable local build/audit
  outputs and must not be committed.
- `fallout2ce-dualscreen-chs/`, when present locally outside this monorepo, is
  a separate Git repository with its own branch, history and release process.

Never delete, move, reformat or bulk-add ignored local directories unless the
user explicitly asks for it. Run Git commands from the repository root
(`haha2345/fallout2-handheld`).

## Required Context

Before implementation:

1. Read [`../README.md`](../README.md), [`docs/README.md`](docs/README.md),
   [`docs/PROJECT_MAP.md`](docs/PROJECT_MAP.md) and the documentation relevant
   to the platform being changed.
2. Inspect `git status` and preserve unrelated changes.

For non-trivial behavior changes, follow the project's systematic-debugging
and test-driven-development rules. Do not treat a green build as proof that a
device-only symptom is fixed.

## Safety And Environment

- This GitHub repository is public. Never commit local absolute paths,
  usernames, personal screenshots, device logs, game archives, save data,
  keystores, passwords, tokens, decoded GitHub Actions secrets, personal AI
  configuration, chat transcripts or model preferences.
- Sanitize diagnostic evidence before adding it to tracked documentation.
- Run the secret/private-data scan and review every staged path before pushing.
- Developers may build Android APKs locally via `../tools/build_apk.ps1` when
  JDK 17 and Android SDK/NDK `27.3.13750724` are already installed, or use
  GitHub Actions (`.github/workflows/android-release.yml` at repo root). Agents
  must not install an Android SDK, NDK, emulator or Android Studio on the local
  machine unless the user explicitly asks.
- Do not commit, print, log or archive `.android-signing/`, keystores,
  passwords, tokens or decoded GitHub Actions secrets.
- Do not use `git add .` or `git add -A`. Stage explicit paths after checking
  the diff and secret scan.
- Do not rewrite or force-push `main`, move a published tag, or delete a
  Release without explicit approval.
- Preserve third-party licenses and the upstream Sustainable Use License.

## Repository Map

- `src/`: C++ engine, touch/handheld UI, gamepad input, CJK support, save/LAN
  transfer, offline diagnostics and test support.
- `files/`: source resources packed into the generated `ce.dat` (including
  bundled `MiSans-Medium.ttf` / `MiSansLatin-*.ttf` and `handheld_guide.txt`).
- `os/android/`: Android launcher, Java code, Gradle and native wrapper.
- `os/web/`: browser build, launcher, storage, save transfer and web tests.
- `os/ios/`, `os/macos/`, `os/windows/`: platform metadata and packaging.
- `tests/`: C++ unit/regression tests (19 CMake `ce_unit_tests`) and JVM tests.
- `../.github/`: repository-root GitHub Actions workflows (`ci.yml`,
  `android-release.yml`) and `PULL_REQUEST_TEMPLATE.md`.
- `../tools/`: build, deploy, audit and offline release verification scripts.
- `../releases/`: tracked `mods_order_handheld.txt` and `handheld_overlay/`
  (built `.apk` / `.dat` artifacts are gitignored).
- `docs/`: engine architecture, development, release, diagnosis and feature notes.
- `extras/chs/`: optional external Chinese font configuration.
- `.android-signing/`: ignored local signing material. Never commit it.

Detailed ownership and data flow are in `docs/PROJECT_MAP.md` and
`docs/ARCHITECTURE.md`.

## Build And Test

Do not build every platform for a focused change. Run the smallest relevant
checks, then the full available suite for the affected boundary.

Full CMake unit test suite (19 tests under `ce_unit_tests`, including
`message_dbcs_test`, `lan_save_transfer_test`, and all 5 CJK/language tests):

```sh
cmake -S . -B out/build/linux-asan -G Ninja -DFALLOUT_DIAGNOSTICS=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build out/build/linux-asan --target ce_unit_tests -j
ctest --test-dir out/build/linux-asan --output-on-failure
python3 tests/script_serialization_test.py
```

Standalone fast CJK/language tests (without CMake):

```sh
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

Java regression tests require JDK 17. Android, web and desktop commands are in
`docs/DEVELOPMENT.md`.

## Android Release Rules

- Release versions and tags follow strict **`vMAJOR.MINOR.PATCH`** (increment
  `PATCH` on every release, e.g. `v1.1.0` -> `v1.1.1`; no `-mobile.N-chs.N` or
  `-handheld.N` suffixes). Both `../VERSION` and `engine/VERSION` must match.
- Every version update MUST add a release notes section in root `../CHANGELOG.md`
  and archive visually verified real-device feature screenshots under
  `../docs/screenshots/v<MAJOR.MINOR.PATCH>/` linked inside `../CHANGELOG.md`
  (see root `../AGENTS.md` for the mandatory release documentation workflow).
- Release assets are `Fallout2-Handheld-HF162D-v<ver>-arm64.apk` and its LF
  `.sha256` sidecar, published to `haha2345/fallout2-handheld`.
- The persistent signing key is stored in repository secrets
  `ANDROID_RELEASE_KEYSTORE_FILE_BASE64` and
  `ANDROID_RELEASE_KEYSTORE_PROPERTIES_FILE_BASE64`.
- The current release certificate SHA-256 fingerprint (`CN=Fallout 2 Handheld`)
  is `0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e`.
- A release is complete only after the root workflow
  `.github/workflows/android-release.yml` (or local `../tools/build_apk.ps1` +
  `python -B ../tools/verify_release.py --require-sha256`) passes
  `assembleRelease`, `apksigner verify --min-sdk-version 24`, certificate
  fingerprint pinning, and asset upload.
- If release automation changed after the target tag was created, dispatch the
  current `main` workflow with that tag as its input. Re-running an old run
  uses the old workflow definition.

Full procedure: `docs/RELEASING.md`.

## CJK And Device Verification

Chinese language detection must preserve existing path spelling while
accepting aliases such as `chinese`, `chs`, `cht`, `traditional-chinese`,
`zh-Hans` and `zh-Hant`. Treat `TEXT` and `data/Text` case-insensitively.
Never force English when a game or config is absent.

An APK passing CI does not prove Chinese glyph rendering, Traditional archive
import, or Android installation on the user's device. Until a real-device test
is reported, describe the result as a candidate. Request the minimum evidence
listed in `docs/android-cjk-diagnosis.md`.

## Documentation

Keep one source of truth per topic:

- Monorepo overview & user guide: `../README.md`
- Release changelog & screenshots: `../CHANGELOG.md`
- Root repo release policy: `../AGENTS.md`
- Engine project index: `docs/README.md`
- File ownership and data flow: `docs/PROJECT_MAP.md`
- Runtime architecture: `docs/ARCHITECTURE.md`
- Builds and tests: `docs/DEVELOPMENT.md`
- Signing and publishing: `docs/RELEASING.md`
- Current verified state: `docs/STATUS.md`
- Device diagnosis: `docs/android-cjk-diagnosis.md`

Do not duplicate full command lists across many files; link to the canonical
section instead.
