# AGENTS.md

## Scope

This file applies to the repository root that contains it. It is the
single-screen Chinese Android fork of Fallout 2 CE. Read `docs/README.md`
before changing code or documentation.

The following paths are not part of this Git repository:

- `dist/`, when present, contains disposable local APK/checksum copies. It is
  not a source directory and must not be committed.
- `fallout2ce-dualscreen-chs/` is a separate Git repository with its own
  branch, history, documentation and release process.

Never delete, move, reformat or bulk-add those paths unless the user
explicitly asks for it. Run Git commands inside the repository being changed,
not from the wrong checkout.

## Required Context

Before implementation:

1. Read `docs/README.md`, `docs/PROJECT_MAP.md` and the documentation relevant
   to the platform being changed.
2. Read `PROJECT_STANDARDS.md` in the parent workspace when it exists.
3. Inspect `git status` and preserve unrelated changes.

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
- Do not install an Android SDK, NDK, emulator or Android Studio on the local
  development machine unless the user explicitly asks. Use GitHub Actions for
  Android builds when the local environment is unavailable.
- Do not commit, print, log or archive `.android-signing/`, keystores,
  passwords, tokens or decoded GitHub Actions secrets.
- Do not use `git add .` or `git add -A`. Stage explicit paths after checking
  the diff and secret scan.
- Do not rewrite or force-push `main`, move a published tag, or delete a
  Release without explicit approval.
- Preserve third-party licenses and the upstream Sustainable Use License.

## Repository Map

- `src/`: C++ engine, touch UI, CJK support, save/import logic and tests support.
- `files/`: source resources packed into the generated `ce.dat`.
- `os/android/`: Android launcher, Java code, Gradle and native wrapper.
- `os/web/`: browser build, launcher, storage, save transfer and web tests.
- `os/ios/`, `os/macos/`, `os/windows/`: platform metadata and packaging.
- `tests/`: focused C++ tests and JVM-compatible test mains.
- `.github/`: PR template and optional GitHub Actions workflows when configured.
- `docs/`: architecture, development, release, diagnosis and feature notes.
- `extras/chs/`: optional external Chinese font configuration.
- `.android-signing/`: ignored local signing material. Never commit it.

Detailed ownership and data flow are in `docs/PROJECT_MAP.md` and
`docs/ARCHITECTURE.md`.

## Build And Test

Do not build every platform for a focused change. Run the smallest relevant
checks, then the full available suite for the affected boundary.

Fast CJK/language tests:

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

- Release tags match `vX.Y.Z-mobile.N-chs.N`.
- The persistent signing key is stored in repository secrets
  `ANDROID_RELEASE_KEYSTORE_FILE_BASE64` and
  `ANDROID_RELEASE_KEYSTORE_PROPERTIES_FILE_BASE64`.
- The current release certificate SHA-256 fingerprint is
  `0A:14:0D:6B:39:0F:FF:5A:31:A0:3D:AF:D8:F5:A3:81:AB:83:A1:EA:C0:E9:AF:33:32:76:29:85:88:37:CC:43`.
- A release is complete only after the workflow has run `assembleRelease`,
  `apksigner verify`, the certificate fingerprint pin, and asset upload
  successfully.
- The APK must be accompanied by its `.sha256` asset.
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
import, or Android installation on the user's device. Until the user reports a
successful real-device test, describe the result as a candidate. Request the
minimum evidence listed in `docs/android-cjk-diagnosis.md`.

## Documentation

Keep one source of truth per topic:

- Project index: `docs/README.md`
- File ownership and data flow: `docs/PROJECT_MAP.md`
- Runtime architecture: `docs/ARCHITECTURE.md`
- Builds and tests: `docs/DEVELOPMENT.md`
- Signing and publishing: `docs/RELEASING.md`
- Current verified state: `docs/STATUS.md`
- Device diagnosis: `docs/android-cjk-diagnosis.md`

Do not duplicate full command lists across many files; link to the canonical
section instead.
