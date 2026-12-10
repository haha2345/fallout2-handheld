# AGENTS.md

This is the repository root of **`haha2345/fallout2-handheld`** (Fallout 2 Handheld for HF 1.6.2D). Subtree-specific C++/Android engine rules and test commands live in [`engine/AGENTS.md`](engine/AGENTS.md); read both before modifying code or publishing releases.

## Core Repository Layout

- [`README.md`](README.md): Project overview, user installation/build guide, and feature summary.
- [`CHANGELOG.md`](CHANGELOG.md): Canonical per-version release history and handheld feature screenshot archive.
- [`VERSION`](VERSION) & [`engine/VERSION`](engine/VERSION): Single source of truth for semantic version `MAJOR.MINOR.PATCH` (must stay identical).
- [`.github/workflows/`](.github/workflows/): Root CI (`ci.yml`) and Release (`android-release.yml`) workflows.
- [`docs/`](docs/): Build/test reports, mod audits, strategy guide, and real-device screenshot archives (`docs/screenshots/v<MAJOR.MINOR.PATCH>/`).
- [`engine/`](engine/): C++20/C++17 engine sources, SDL2/Android Java launcher, tests, and bundled `ce.dat` assets.
- [`tools/`](tools/): `build_apk.ps1`, `verify_release.py`, `deploy_to_handheld.ps1`, `audit_hf162d.py`, `analyze_binaries.py`.
- [`releases/`](releases/): Tracked `mods_order_handheld.txt` and `handheld_overlay/`; built `.apk`, `.apk.sha256`, and `zz_hf162d_handheld_fix.dat` outputs are gitignored.

## Safety & Repository Hygiene

- This repository is public. Never commit, print, or archive keystores (`engine/.android-signing/`), passwords, tokens, GitHub Actions secrets, personal device logs, or raw screenshots containing personal notifications/information.
- Never use `git add .` or `git add -A`; inspect `git status`, `git diff --check`, and secret scans, then stage explicit paths.
- Run Git commands from this repository root. Never force-push `main` or overwrite/delete published tags and releases without explicit user approval.

## Mandatory Release & Documentation Workflow (Every Version)

Whenever completing and publishing a version update:

1. **Sync version**: Increment `PATCH` (or `MINOR`/`MAJOR` when directed) identically in [`VERSION`](VERSION) and [`engine/VERSION`](engine/VERSION) following strict `vMAJOR.MINOR.PATCH`, and run `python -B tools/verify_release.py --require-sha256` after building.
2. **Capture & inspect release screenshots**: Capture real handheld/device screenshots showcasing the new/fixed features of that version, inspect every PNG visually to ensure clean UI and zero private/system overlays, and store them under `docs/screenshots/v<MAJOR.MINOR.PATCH>/`.
3. **Update release changelog with embedded screenshots**: Add a dedicated version section in [`CHANGELOG.md`](CHANGELOG.md) summarizing all changes/fixes and embedding the archived `docs/screenshots/v<MAJOR.MINOR.PATCH>/` screenshots (plus update [`docs/BUILD_AND_TEST_REPORT.md`](docs/BUILD_AND_TEST_REPORT.md) verification state). Avoid hardcoding a post-commit APK's exact byte size or SHA-256 inside tracked Markdown before the release build commit is tagged; publish exact APK size, SHA-256, and `.apk.sha256` sidecar on GitHub Releases.
4. **Publish cleanly**: Tag the release commit (`vMAJOR.MINOR.PATCH`), rebuild/verify the final release APK matching that commit, and upload both `Fallout2-Handheld-HF162D-v<ver>-arm64.apk` and `Fallout2-Handheld-HF162D-v<ver>-arm64.apk.sha256` to GitHub Releases.
