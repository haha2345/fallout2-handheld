#!/usr/bin/env python3
"""Offline release verifier for Fallout 2 HF 1.6.2D Android Handheld Port.

Verifies without a physical Android device:
  1. APK v1/v2/v3 signature via Android SDK apksigner.
  2. ARM64 ELF64 native shared libraries (libfallout2-ce.so, libfallout2-import.so).
  3. Bundled MiSans assets inside assets/ce.dat/fonts/cjk/ and absence of NotoSans*.
  4. All ce.msg localization IDs across english/chinese/cht (bidirectional
     parity, duplicate-ID detection, and 100% glyph coverage in
     MiSans-Medium.ttf via pure-Python TrueType cmap parsing), plus the bundled
     19-chapter UTF-8 walkthrough (handheld_guide.txt).
  5. Integrity of zz_hf162d_handheld_fix.dat (db.cc case-insensitive ASCII sort,
     zlib decompression, verified startup-exit jump patch at offset 340..348 in
     glochkzf.int, mods_order_handheld.txt load ordering including P0 mods, and
     physical GBK .ini + UTF-8 handheld_guide.txt overlay in
     releases/handheld_overlay/).
"""

from __future__ import annotations

import argparse
import glob
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import zipfile
import zlib
from pathlib import Path
from typing import Dict, Iterable, List, Set, Tuple


MSG_LINE_RE = re.compile(r"\{(\d+)\}\{([^}]*)\}\{(.*?)\}", re.DOTALL)
MSG_COMMENT_LINE_RE = re.compile(r"(?m)^[ \t]*#.*$")
CERT_SHA256_RE = re.compile(r"(?im)^\s*Signer #1 certificate SHA-256 digest:\s*([0-9a-f:]+)\s*$")
DEFAULT_RELEASE_CERT_SHA256 = "0e3357823d42154fefe38c08df8671cfd50c76d6e8c3079f04cd3d2f93cb226e"
GLOCHKZF_PATCHED_BYTES = bytes.fromhex("c001000001de8004")
# Legacy compatibility allowlist for pre-alignment APKs where english/game/ce.msg lacked
# Yes/No IDs {1180, 1181}. Fully aligned APKs (673 IDs across english/chinese/cht, 0 diff)
# also pass cleanly with an empty allowlist delta.
KNOWN_CJK_ONLY_CE_MSG_IDS = frozenset({1180, 1181})


def parse_ttf_cmap(font_bytes: bytes) -> Set[int]:
    """Extracts all supported Unicode codepoints from a TTF/OTF font binary."""
    sfnt_version, num_tables = struct.unpack_from(">IH", font_bytes, 0)
    if sfnt_version not in (0x00010000, 0x4F54544F):  # TrueType or OTTO
        raise ValueError(f"Unsupported font sfnt header: 0x{sfnt_version:08x}")

    cmap_offset = None
    for i in range(num_tables):
        off = 12 + i * 16
        tag, _chk, tbl_off, _tbl_len = struct.unpack_from(">4sIII", font_bytes, off)
        if tag == b"cmap":
            cmap_offset = tbl_off
            break
    if cmap_offset is None:
        raise ValueError("Font missing 'cmap' table")

    _version, num_subtables = struct.unpack_from(">HH", font_bytes, cmap_offset)
    codepoints: Set[int] = set()

    for i in range(num_subtables):
        platform_id, encoding_id, rel_off = struct.unpack_from(
            ">HHI", font_bytes, cmap_offset + 4 + i * 8
        )
        # Prefer Unicode BMP/Full (0,*) or Windows Unicode BMP/UCS-4 (3,1)/(3,10)
        if not ((platform_id == 0) or (platform_id == 3 and encoding_id in (1, 10))):
            continue

        sub_off = cmap_offset + rel_off
        fmt = struct.unpack_from(">H", font_bytes, sub_off)[0]

        if fmt == 4:
            seg_count_x2 = struct.unpack_from(">H", font_bytes, sub_off + 6)[0]
            seg_count = seg_count_x2 // 2
            end_codes_off = sub_off + 14
            start_codes_off = end_codes_off + seg_count_x2 + 2
            id_delta_off = start_codes_off + seg_count_x2
            id_range_off = id_delta_off + seg_count_x2

            for s in range(seg_count):
                end_c = struct.unpack_from(">H", font_bytes, end_codes_off + s * 2)[0]
                start_c = struct.unpack_from(">H", font_bytes, start_codes_off + s * 2)[0]
                delta = struct.unpack_from(">h", font_bytes, id_delta_off + s * 2)[0]
                range_val = struct.unpack_from(">H", font_bytes, id_range_off + s * 2)[0]
                if start_c == 0xFFFF and end_c == 0xFFFF:
                    continue
                for cp in range(start_c, end_c + 1):
                    if range_val == 0:
                        glyph_id = (cp + delta) & 0xFFFF
                    else:
                        idx_off = id_range_off + s * 2 + range_val + 2 * (cp - start_c)
                        glyph_val = struct.unpack_from(">H", font_bytes, idx_off)[0]
                        glyph_id = (glyph_val + delta) & 0xFFFF if glyph_val != 0 else 0
                    if glyph_id != 0:
                        codepoints.add(cp)

        elif fmt == 12:
            num_groups = struct.unpack_from(">I", font_bytes, sub_off + 12)[0]
            groups_off = sub_off + 16
            for g in range(num_groups):
                start_c, end_c, start_gid = struct.unpack_from(
                    ">III", font_bytes, groups_off + g * 12
                )
                for cp in range(start_c, end_c + 1):
                    if (start_gid + (cp - start_c)) != 0:
                        codepoints.add(cp)

    return codepoints


def parse_msg_entries(raw_bytes: bytes, encoding: str, label: str = "ce.msg") -> Dict[int, str]:
    """Parses Fallout 2 .msg text bytes using exact runtime encoding, skipping '#' comments."""
    text = raw_bytes.decode(encoding, errors="strict")
    uncommented = MSG_COMMENT_LINE_RE.sub("", text)
    entries: Dict[int, str] = {}
    duplicates: List[int] = []
    for m in MSG_LINE_RE.finditer(uncommented):
        msg_id = int(m.group(1))
        if msg_id in entries:
            duplicates.append(msg_id)
        entries[msg_id] = m.group(3)
    if duplicates:
        raise AssertionError(f"{label} contains duplicate message IDs: {sorted(set(duplicates))[:10]}")
    return entries


def _build_tools_version_key(path_str: str) -> Tuple[int, ...]:
    parent_name = Path(path_str).parent.name
    nums = [int(part) for part in re.findall(r"\d+", parent_name)]
    return tuple(nums)


def _normalize_sha256(digest: str) -> str:
    return re.sub(r"[:\s]", "", digest).lower()


def extract_signer_sha256(sig_out: str) -> str:
    m = CERT_SHA256_RE.search(sig_out)
    if not m:
        raise AssertionError("apksigner output did not include 'Signer #1 certificate SHA-256 digest'")
    return _normalize_sha256(m.group(1))


def check_apk_signature(apk_path: Path, sdk_dir: Path | None) -> str:
    """Runs apksigner verify --min-sdk-version 24 --verbose --print-certs against the APK."""
    sdk_roots: List[Path] = []
    if sdk_dir is not None:
        sdk_roots.append(sdk_dir)
    for env_key in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        env_sdk = os.environ.get(env_key)
        if env_sdk:
            sdk_roots.append(Path(env_sdk))
    if os.name == "nt":
        local_appdata = os.environ.get("LOCALAPPDATA")
        if local_appdata:
            sdk_roots.append(Path(local_appdata) / "Android" / "Sdk")

    candidates: List[str] = []
    seen_roots: Set[Path] = set()
    for root in sdk_roots:
        try:
            resolved = root.resolve()
        except OSError:
            resolved = root
        if resolved in seen_roots:
            continue
        seen_roots.add(resolved)
        bt_dir = resolved / "build-tools"
        if bt_dir.is_dir():
            matched = glob.glob(str(bt_dir / "*" / "apksigner*"))
            matched.sort(key=_build_tools_version_key, reverse=True)
            candidates.extend(matched)

    for cmd_name in (("apksigner.bat", "apksigner.exe", "apksigner") if os.name == "nt" else ("apksigner",)):
        found = shutil.which(cmd_name)
        if found:
            candidates.append(found)

    apksigner = None
    for c in candidates:
        if not os.path.isfile(c):
            continue
        if os.name == "nt":
            if c.lower().endswith((".bat", ".exe")):
                apksigner = c
                break
        else:
            if not c.lower().endswith((".bat", ".exe")) and os.access(c, os.X_OK):
                apksigner = c
                break
    if apksigner is None:
        raise FileNotFoundError(
            "Could not find executable apksigner under --sdk-dir, ANDROID_HOME, "
            "ANDROID_SDK_ROOT, LOCALAPPDATA\\Android\\Sdk, or PATH"
        )

    proc = subprocess.run(
        [apksigner, "verify", "--min-sdk-version", "24", "--verbose", "--print-certs", str(apk_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"apksigner failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}")
    return proc.stdout.strip()


def find_sdk_build_tool(tool_name: str, sdk_dir: Path | None) -> str | None:
    """Finds an executable Android SDK build-tool (e.g. aapt2, apksigner)."""
    sdk_roots: List[Path] = []
    if sdk_dir is not None:
        sdk_roots.append(sdk_dir)
    for env_key in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        env_sdk = os.environ.get(env_key)
        if env_sdk:
            sdk_roots.append(Path(env_sdk))
    if os.name == "nt":
        local_appdata = os.environ.get("LOCALAPPDATA")
        if local_appdata:
            sdk_roots.append(Path(local_appdata) / "Android" / "Sdk")

    candidates: List[str] = []
    seen_roots: Set[Path] = set()
    for root in sdk_roots:
        try:
            resolved = root.resolve()
        except OSError:
            resolved = root
        if resolved in seen_roots:
            continue
        seen_roots.add(resolved)
        bt_dir = resolved / "build-tools"
        if bt_dir.is_dir():
            matched = glob.glob(str(bt_dir / "*" / f"{tool_name}*"))
            matched.sort(key=_build_tools_version_key, reverse=True)
            candidates.extend(matched)

    cmd_names = (f"{tool_name}.bat", f"{tool_name}.exe", tool_name) if os.name == "nt" else (tool_name,)
    for cmd_name in cmd_names:
        found = shutil.which(cmd_name)
        if found:
            candidates.append(found)

    for c in candidates:
        if not os.path.isfile(c):
            continue
        if os.name == "nt":
            if c.lower().endswith((".bat", ".exe")):
                return c
        else:
            if not c.lower().endswith((".bat", ".exe")) and os.access(c, os.X_OK):
                return c
    return None


def verify_apk_badging(apk_path: Path, app_version: str, allow_debug: bool, sdk_dir: Path | None) -> None:
    """Verifies APK manifest package name, versionCode, versionName, and debuggable flag via aapt2."""
    aapt2 = find_sdk_build_tool("aapt2", sdk_dir)
    if aapt2 is None:
        raise FileNotFoundError("Could not find executable aapt2 under Android SDK build-tools or PATH")
    proc = subprocess.run(
        [aapt2, "dump", "badging", str(apk_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"aapt2 dump badging failed ({proc.returncode}):\n{proc.stdout}\n{proc.stderr}")
    out = proc.stdout
    pkg_match = re.search(r"package: name='([^']+)' versionCode='(\d+)' versionName='([^']+)'", out)
    if not pkg_match:
        raise AssertionError(f"Could not parse package header from aapt2 dump badging:\n{out[:300]}")
    pkg_name, ver_code_str, ver_name = pkg_match.groups()
    expected_pkg = "io.github.imbaner.fallout2ce.debug" if allow_debug else "io.github.imbaner.fallout2ce"
    if not allow_debug and pkg_name != expected_pkg:
        raise AssertionError(f"Unexpected release package name: got {pkg_name!r}, expected {expected_pkg!r}")
    if ver_name != app_version:
        raise AssertionError(f"APK versionName mismatch: got {ver_name!r}, expected {app_version!r}")
    major, minor, patch = (int(x) for x in app_version.split("."))
    expected_code = 10000000 + major * 100000 + minor * 1000 + patch
    if int(ver_code_str) != expected_code:
        raise AssertionError(f"APK versionCode mismatch: got {ver_code_str}, expected {expected_code}")
    if not allow_debug and "application-debuggable" in out:
        raise AssertionError("Release APK unexpectedly has android:debuggable='true'")
    print(f"[PASS] APK Manifest badging verified: package={pkg_name}, versionName={ver_name}, versionCode={ver_code_str}")


def verify_apk_sha256_sidecar(apk_path: Path, require_sidecar: bool) -> str | None:
    """Verifies sibling <apk>.sha256 sidecar if present (or fails when required)."""
    sidecar = Path(f"{apk_path}.sha256")
    if not sidecar.is_file():
        if require_sidecar:
            raise AssertionError(f"Missing APK SHA-256 sidecar file: {sidecar}")
        return None
    lines = [ln.strip() for ln in sidecar.read_text(encoding="ascii").splitlines() if ln.strip()]
    if not lines:
        raise AssertionError(f"Empty APK SHA-256 sidecar file: {sidecar}")
    m = re.match(r"^([0-9a-fA-F]{64})\s+\*?(.+)$", lines[0])
    if not m:
        raise AssertionError(f"Malformed APK SHA-256 sidecar entry in {sidecar}: {lines[0]!r}")
    recorded_hash = m.group(1).lower()
    recorded_name = m.group(2).strip()
    if recorded_name != apk_path.name:
        raise AssertionError(
            f"APK SHA-256 sidecar filename mismatch: sidecar has {recorded_name!r}, APK is {apk_path.name!r}"
        )
    actual_hash = hashlib.sha256(apk_path.read_bytes()).hexdigest().lower()
    if actual_hash != recorded_hash:
        raise AssertionError(
            f"APK SHA-256 mismatch against {sidecar.name}: actual={actual_hash}, recorded={recorded_hash}"
        )
    return actual_hash


def verify_elf64_aarch64(elf_bytes: bytes, label: str) -> None:
    """Confirms an ELF binary is little-endian 64-bit AArch64 (EM_AARCH64 = 183)."""
    if len(elf_bytes) < 64:
        raise AssertionError(f"{label}: too small ({len(elf_bytes)} bytes)")
    if elf_bytes[:4] != b"\x7fELF":
        raise AssertionError(f"{label}: missing ELF magic")
    ei_class = elf_bytes[4]
    ei_data = elf_bytes[5]
    e_machine = struct.unpack_from("<H", elf_bytes, 18)[0]
    if ei_class != 2 or ei_data != 1 or e_machine != 183:
        raise AssertionError(
            f"{label}: expected ELF64 LE AArch64 (class=2,data=1,mach=183), "
            f"got class={ei_class}, data={ei_data}, mach={e_machine}"
        )


def read_dat2_entries(dat_path: Path) -> List[Tuple[str, int, int, int, bytes]]:
    """Reads and validates all entries from a Fallout 2 DAT2 archive."""
    data = dat_path.read_bytes()
    if len(data) < 12:
        raise AssertionError(f"{dat_path}: too small")
    tree_size, file_size = struct.unpack_from("<II", data, len(data) - 8)
    if file_size != len(data):
        raise AssertionError(f"{dat_path}: size mismatch header={file_size} actual={len(data)}")

    tree_start = len(data) - 8 - tree_size
    entry_count = struct.unpack_from("<I", data, tree_start)[0]
    pos = tree_start + 4

    # Confirm strict db.cc ASCII case-insensitive order (compat_stricmp behavior).
    prev_key = None
    entries: List[Tuple[str, int, int, int, bytes]] = []
    for _ in range(entry_count):
        name_len = struct.unpack_from("<I", data, pos)[0]
        pos += 4
        name = data[pos : pos + name_len].decode("ascii", errors="strict")
        pos += name_len
        flags, unpacked_size, packed_size, data_offset = struct.unpack_from("<BIII", data, pos)
        pos += 13

        lower_key = name.lower()
        if prev_key is not None and lower_key <= prev_key:
            raise AssertionError(
                f"{dat_path}: DAT directory not strictly sorted for db.cc binary search: "
                f"'{prev_key}' before '{lower_key}'"
            )
        prev_key = lower_key

        if flags == 1:
            payload = zlib.decompress(data[data_offset : data_offset + packed_size])
        elif flags == 0:
            payload = data[data_offset : data_offset + unpacked_size]
        else:
            raise AssertionError(f"{dat_path}: unknown entry flags {flags} on {name}")

        if len(payload) != unpacked_size:
            raise AssertionError(
                f"{dat_path}: unpacked size mismatch for {name}: {len(payload)} != {unpacked_size}"
            )
        entries.append((name, flags, unpacked_size, packed_size, payload))

    return entries


def iter_ini_active_lines(ini_txt: str) -> Iterable[str]:
    """Yields trimmed non-empty, non-comment INI lines (skipping ';' and '#' comment lines)."""
    for raw_ln in ini_txt.splitlines():
        ln = raw_ln.strip()
        if not ln or ln.startswith((";", "#")):
            continue
        yield ln


def parse_ini_kv_pairs(ini_txt: str) -> List[Tuple[str, str]]:
    """Extracts active (key, value) pairs from INI text, ignoring ';'/'#' comments."""
    pairs: List[Tuple[str, str]] = []
    for ln in iter_ini_active_lines(ini_txt):
        if ln.startswith("[") or "=" not in ln:
            continue
        k, v = ln.split("=", 1)
        v_clean = re.split(r"[;#]", v, maxsplit=1)[0].strip()
        pairs.append((k.strip(), v_clean))
    return pairs


def read_project_version(root_dir: Path) -> str:
    ver_file = root_dir / "VERSION"
    if not ver_file.is_file():
        raise AssertionError(f"Missing root VERSION file: {ver_file}")
    ver = ver_file.read_text(encoding="utf-8").strip()
    if not re.match(r"^[0-9]+\.[0-9]+\.[0-9]+$", ver):
        raise AssertionError(f"Invalid VERSION format (expected MAJOR.MINOR.PATCH): {ver!r}")
    engine_ver_file = root_dir / "engine" / "VERSION"
    if not engine_ver_file.is_file():
        raise AssertionError(f"Missing engine VERSION file: {engine_ver_file}")
    eng_ver = engine_ver_file.read_text(encoding="utf-8").strip()
    if eng_ver != ver:
        raise AssertionError(f"VERSION mismatch: root={ver!r} vs engine={eng_ver!r}")
    return ver


def main() -> int:
    root_dir = Path(__file__).resolve().parents[1]
    app_version = read_project_version(root_dir)
    parser = argparse.ArgumentParser(description="Verify built ARM64 Release APK & DAT fix pack.")
    parser.add_argument(
        "--apk",
        type=Path,
        default=root_dir / "releases" / f"Fallout2-Handheld-HF162D-v{app_version}-arm64.apk",
    )
    parser.add_argument(
        "--fix-dat",
        type=Path,
        default=Path(__file__).resolve().parents[1] / "releases" / "zz_hf162d_handheld_fix.dat",
    )
    parser.add_argument(
        "--mods-order",
        type=Path,
        default=Path(__file__).resolve().parents[1] / "releases" / "mods_order_handheld.txt",
    )
    parser.add_argument(
        "--overlay-dir",
        type=Path,
        default=None,
        help="Path to handheld_overlay directory (defaults to <fix-dat parent>/handheld_overlay)",
    )
    parser.add_argument("--sdk-dir", type=Path, default=None)
    parser.add_argument(
        "--expected-cert-sha256",
        default=None,
        help=(
            "Expected Signer #1 certificate SHA-256 hex digest "
            f"(defaults to release cert {DEFAULT_RELEASE_CERT_SHA256}; pass '' or --skip-cert-pin to skip)"
        ),
    )
    parser.add_argument(
        "--skip-cert-pin",
        action="store_true",
        help="Explicitly skip Signer #1 certificate SHA-256 fingerprint pinning",
    )
    parser.add_argument(
        "--require-sha256",
        action="store_true",
        help="Require sibling <apk>.sha256 sidecar file to exist and match",
    )
    parser.add_argument(
        "--allow-debug-cert",
        action="store_true",
        help="Allow CN=Android Debug signer certificate (for local debug/phone builds only)",
    )
    parser.add_argument(
        "--skip-git-hash",
        action="store_true",
        help="Skip verifying that libfallout2-ce.so embeds the current git HEAD short hash",
    )
    args = parser.parse_args()

    if not args.apk.is_file():
        print(f"[FAIL] Missing APK: {args.apk}", file=sys.stderr)
        return 1

    # 1. APK signature, certificate SHA-256 pin & sidecar checksum
    sig_out = check_apk_signature(args.apk, args.sdk_dir)
    if not args.allow_debug_cert and "CN=Android Debug" in sig_out:
        raise AssertionError(
            "Release APK is signed with a temporary 'CN=Android Debug' certificate. "
            "Configure a persistent release keystore in engine/.android-signing/release-keystore.properties "
            "(or pass --allow-debug-cert for local debug builds)."
        )
    actual_cert_sha256 = extract_signer_sha256(sig_out)
    pinned_cert: str | None
    if args.skip_cert_pin or args.expected_cert_sha256 == "":
        pinned_cert = None
    elif args.expected_cert_sha256 is not None:
        pinned_cert = _normalize_sha256(args.expected_cert_sha256)
    elif args.allow_debug_cert:
        pinned_cert = None
    else:
        pinned_cert = DEFAULT_RELEASE_CERT_SHA256

    if pinned_cert is not None:
        if not re.fullmatch(r"[0-9a-f]{64}", pinned_cert):
            raise AssertionError(f"Invalid --expected-cert-sha256 digest: {args.expected_cert_sha256!r}")
        if actual_cert_sha256 != pinned_cert:
            raise AssertionError(
                f"APK Signer #1 certificate SHA-256 mismatch: got {actual_cert_sha256}, expected {pinned_cert}"
            )

    sig_lines = [
        ln
        for ln in sig_out.splitlines()
        if ln.strip() == "Verifies"
        or "Verified using" in ln
        or "Signer #1 certificate DN:" in ln
        or "Signer #1 certificate SHA-256 digest:" in ln
    ]
    print("[PASS] APK Signature Verified (min-sdk 24):")
    for ln in sig_lines:
        print(f"       {ln.strip()}")
    if pinned_cert is not None:
        print(f"[PASS] Signer #1 certificate SHA-256 pin matched: {actual_cert_sha256}")

    sidecar_hash = verify_apk_sha256_sidecar(args.apk, args.require_sha256)
    if sidecar_hash is not None:
        print(f"[PASS] APK SHA-256 sidecar verified: {sidecar_hash}")

    verify_apk_badging(args.apk, app_version, args.allow_debug_cert, args.sdk_dir)

    head_short_hash: str | None = None
    if not args.skip_git_hash:
        git_proc = subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=str(Path(__file__).resolve().parents[1]),
            capture_output=True,
            text=True,
            check=False,
        )
        if git_proc.returncode == 0 and git_proc.stdout.strip():
            head_short_hash = git_proc.stdout.strip()

    with zipfile.ZipFile(args.apk, "r") as zf:
        names = set(zf.namelist())

        # 2. Native ARM64 .so binaries, embedded app version & git HEAD hash
        for so_name in ("lib/arm64-v8a/libfallout2-ce.so", "lib/arm64-v8a/libfallout2-import.so"):
            if so_name not in names:
                raise AssertionError(f"APK missing native library: {so_name}")
            so_bytes = zf.read(so_name)
            verify_elf64_aarch64(so_bytes, so_name)
            if so_name.endswith("libfallout2-ce.so"):
                if app_version.encode("ascii") not in so_bytes:
                    raise AssertionError(f"{so_name} does not contain embedded FALLOUT_APP_VERSION {app_version!r}")
                if head_short_hash is not None and head_short_hash.encode("ascii") not in so_bytes:
                    raise AssertionError(
                        f"{so_name} does not contain current git HEAD hash {head_short_hash!r} "
                        "(stale generated/platform/git_version.h? Rebuild APK or pass --skip-git-hash)"
                    )
            print(f"[PASS] ELF64 AArch64 verified: {so_name} ({len(so_bytes):,} bytes)")
        hash_note = f", HEAD={head_short_hash}" if head_short_hash else ""
        print(f"[PASS] Project version verified: v{app_version}{hash_note} (VERSION synced & embedded in libfallout2-ce.so)")

        # 2b. Full assets/ce.dat parity against source tree engine/files/ce.dat
        src_ce_dat = Path(__file__).resolve().parents[1] / "engine" / "files" / "ce.dat"
        if src_ce_dat.is_dir():
            expected_ce_assets = {
                "assets/ce.dat/" + p.relative_to(src_ce_dat).as_posix()
                for p in src_ce_dat.rglob("*")
                if p.is_file()
            }
            actual_ce_assets = {n for n in names if n.startswith("assets/ce.dat/") and not n.endswith("/")}
            missing_ce = sorted(expected_ce_assets - actual_ce_assets)
            if missing_ce:
                raise AssertionError(f"APK assets/ce.dat missing {len(missing_ce)} source file(s): {missing_ce[:10]}")
            empty_ce = [n for n in sorted(expected_ce_assets) if zf.getinfo(n).file_size == 0]
            if empty_ce:
                raise AssertionError(f"APK assets/ce.dat contains 0-byte file(s): {empty_ce[:10]}")
            print(f"[PASS] Full assets/ce.dat parity verified: {len(expected_ce_assets)}/{len(expected_ce_assets)} files non-empty")

        # 3. Font assets & zero NotoSans*
        required_cjk_assets = [
            "assets/ce.dat/fonts/cjk/MiSans-Medium.ttf",
            "assets/ce.dat/fonts/cjk/MiSansLatin-Medium.ttf",
            "assets/ce.dat/fonts/cjk/MiSansLatin-Demibold.ttf",
            "assets/ce.dat/fonts/cjk/MiSans-LICENSE.txt",
            "assets/ce.dat/fonts/cjk/font.ini",
        ]
        for asset in required_cjk_assets:
            if asset not in names:
                raise AssertionError(f"APK missing bundled asset: {asset}")

        noto_entries = [n for n in names if "notosans" in n.lower()]
        if noto_entries:
            raise AssertionError(f"APK still contains NotoSans assets: {noto_entries}")

        misans_bytes = zf.read("assets/ce.dat/fonts/cjk/MiSans-Medium.ttf")
        supported_cps = parse_ttf_cmap(misans_bytes)
        latin_bytes = zf.read("assets/ce.dat/fonts/cjk/MiSansLatin-Medium.ttf")
        latin_cps = parse_ttf_cmap(latin_bytes)
        demibold_bytes = zf.read("assets/ce.dat/fonts/cjk/MiSansLatin-Demibold.ttf")
        demibold_cps = parse_ttf_cmap(demibold_bytes)
        print(
            f"[PASS] Bundled CJK fonts verified: MiSans-Medium={len(supported_cps)} glyphs, "
            f"MiSansLatin-Medium={len(latin_cps)} glyphs, MiSansLatin-Demibold={len(demibold_cps)} glyphs, 0 NotoSans* files"
        )

        # 4. ce.msg encoding, full bidirectional/duplicate-ID parity, and 100% glyph coverage
        lang_encodings = {
            "english": "cp1252",
            "chinese": "gb18030",
            "cht": "cp950",
        }
        parsed_msgs: Dict[str, Dict[int, str]] = {}
        for lang, enc in lang_encodings.items():
            msg_path = f"assets/ce.dat/text/{lang}/game/ce.msg"
            if msg_path not in names:
                raise AssertionError(f"APK missing {msg_path}")
            parsed_msgs[lang] = parse_msg_entries(zf.read(msg_path), enc, label=msg_path)

        eng_ids = set(parsed_msgs["english"])
        chs_ids = set(parsed_msgs["chinese"])
        cht_ids = set(parsed_msgs["cht"])
        if chs_ids != cht_ids:
            raise AssertionError(
                f"chinese/cht ce.msg ID mismatch: chs-only={sorted(chs_ids - cht_ids)[:10]}, "
                f"cht-only={sorted(cht_ids - chs_ids)[:10]}"
            )
        for lang, lang_ids in (("chinese", chs_ids), ("cht", cht_ids)):
            missing_ids = sorted(eng_ids - lang_ids)
            if missing_ids:
                raise AssertionError(f"{lang}/game/ce.msg missing IDs present in english: {missing_ids[:20]}")
            unexpected_extra = sorted((lang_ids - eng_ids) - KNOWN_CJK_ONLY_CE_MSG_IDS)
            if unexpected_extra:
                raise AssertionError(
                    f"{lang}/game/ce.msg has unexpected extra IDs missing from english: {unexpected_extra[:20]}"
                )

        eng_handheld_ids = {i for i in eng_ids if i >= 1300}
        known_extra = sorted((chs_ids - eng_ids) & KNOWN_CJK_ONLY_CE_MSG_IDS)

        missing_glyphs: List[Tuple[str, int, str]] = []
        for lang in ("chinese", "cht"):
            for msg_id, txt in parsed_msgs[lang].items():
                for ch in txt:
                    cp = ord(ch)
                    if cp < 0x20:
                        continue
                    if cp not in supported_cps:
                        missing_glyphs.append((lang, msg_id, ch))

        if missing_glyphs:
            raise AssertionError(f"Missing MiSans glyphs in ce.msg: {missing_glyphs[:10]}")
        extra_note = f", CJK-only allowlisted IDs={known_extra}" if known_extra else ""
        print(
            f"[PASS] ce.msg verified across english/chinese/cht "
            f"({len(eng_ids)} aligned IDs incl. {len(eng_handheld_ids)} >=1300{extra_note}, 0 duplicates, 0 missing glyphs)"
        )

        guide_asset = "assets/ce.dat/text/chinese/game/handheld_guide.txt"
        if guide_asset not in names:
            raise AssertionError(f"APK missing bundled walkthrough: {guide_asset}")
        guide_txt = zf.read(guide_asset).decode("utf-8")
        guide_chapters = [ln for ln in guide_txt.splitlines() if ln.startswith("# ")]
        if len(guide_chapters) < 19:
            raise AssertionError(f"Bundled walkthrough has too few chapters: {len(guide_chapters)}")
        guide_missing = [ch for ch in guide_txt if ord(ch) >= 0x20 and ord(ch) not in supported_cps]
        if guide_missing:
            raise AssertionError(f"Bundled walkthrough has missing MiSans glyphs: {guide_missing[:10]}")
        guide_norm = guide_txt.replace("\r\n", "\n")
        print(
            f"[PASS] Bundled walkthrough verified: {len(guide_chapters)} chapters, "
            f"{len(guide_norm):,} chars (LF-normalized), 0 missing glyphs"
        )

    # 5. DAT fix pack & mods_order verification
    if not args.fix_dat.is_file():
        raise AssertionError(f"Missing DAT fix pack: {args.fix_dat}")
    dat_entries = read_dat2_entries(args.fix_dat)
    entry_map = {name.lower(): payload for name, _f, _u, _p, payload in dat_entries}

    glochkzf = entry_map.get("scripts\\glochkzf.int")
    if glochkzf is None:
        raise AssertionError("Fix DAT missing scripts\\glochkzf.int")
    # audit_hf162d.py patches offset 346..348 from eax_available (0x81a3) to unconditional jmp (0x8004)
    # to offset 478 (0x01de), bypassing the call_offset_v2 + sfall_func0("signal_close_game") startup-exit branch.
    if len(glochkzf) < 348 or glochkzf[340:348] != GLOCHKZF_PATCHED_BYTES:
        actual_patch = glochkzf[340:348].hex() if len(glochkzf) >= 348 else f"<len={len(glochkzf)}>"
        raise AssertionError(
            "scripts\\glochkzf.int missing startup-exit jump patch at [340:348]: "
            f"expected {GLOCHKZF_PATCHED_BYTES.hex()}, got {actual_patch}"
        )

    dat_missing_glyphs: List[Tuple[str, str]] = []
    checked_dat_msgs = 0
    for name, _f, _u, _p, payload in dat_entries:
        nl = name.lower()
        if nl.endswith(".msg") and ("\\chs\\" in nl or "\\chinese\\" in nl):
            checked_dat_msgs += 1
            txt = payload.decode("gb18030", errors="strict")
            for ch in txt:
                cp = ord(ch)
                if cp >= 0x20 and cp not in supported_cps:
                    dat_missing_glyphs.append((name, ch))
    if checked_dat_msgs == 0:
        raise AssertionError("Fix DAT contained 0 Chinese (.msg under text\\chs\\ or text\\chinese\\) files to verify")
    if dat_missing_glyphs:
        raise AssertionError(f"Missing MiSans glyphs in fix DAT .msg: {dat_missing_glyphs[:10]}")

    if not args.mods_order.is_file():
        raise AssertionError(f"Missing mods_order file: {args.mods_order}")
    order_lines = [
        ln.strip().lower()
        for ln in args.mods_order.read_text(encoding="utf-8").splitlines()
        if ln.strip() and not ln.strip().startswith("#") and not ln.strip().startswith(";")
    ]
    if not order_lines:
        raise AssertionError(f"mods_order file contains no active mods: {args.mods_order}")
    for req_th in ("talking_heads_audio.dat", "talking_heads.dat"):
        if req_th not in order_lines:
            raise AssertionError(f"mods_order_handheld.txt missing required Talking Heads entry: {req_th}")
    if order_lines.index("talking_heads_audio.dat") >= order_lines.index("talking_heads.dat"):
        raise AssertionError("mods_order_handheld.txt must load talking_heads.dat AFTER talking_heads_audio.dat")
    for required_p0 in ("wm_chs_v0.5.dat", "dogmet.dat", "z_up_video.dat", "d_car.dat"):
        if required_p0 not in order_lines:
            raise AssertionError(f"mods_order_handheld.txt missing enabled P0 mod: {required_p0}")
    if order_lines[-1] != "zz_hf162d_handheld_fix.dat":
        raise AssertionError(f"mods_order_handheld.txt must load zz_hf162d_handheld_fix.dat last, got {order_lines[-1]}")

    # 6. Physical GBK INI & UTF-8 walkthrough overlay verification
    overlay_dir = args.overlay_dir if args.overlay_dir is not None else (args.fix_dat.parent / "handheld_overlay")
    expected_inis = [
        "ddraw.ini",
        "mods/npcarmor.ini",
        "mods/sfall-mods.ini",
        "mods/fo2tweaks.ini",
        "mods/rpu.ini",
        "mods/upu.ini",
        "mods/party_orders.ini",
    ]
    for rel in expected_inis:
        p = overlay_dir / rel
        if not p.is_file():
            raise AssertionError(f"Missing physical INI overlay file: {p}")
        raw_ini = p.read_bytes()
        if raw_ini.startswith(b"\xef\xbb\xbf"):
            raise AssertionError(f"Overlay INI has UTF-8 BOM: {p}")
        ini_txt = raw_ini.decode("gbk", errors="strict")
        active_lines = list(iter_ini_active_lines(ini_txt))
        kv_pairs = parse_ini_kv_pairs(ini_txt)
        if rel == "mods/npcarmor.ini":
            has_broken_fid = any(v == "16777372" for _k, v in kv_pairs)
            has_fixed_mk3 = any(k.lower() == "combatmk3" and v == "16777376" for k, v in kv_pairs)
            if has_broken_fid or not has_fixed_mk3:
                raise AssertionError("Overlay npcarmor.ini missing active HFCABL(16777372)->hfcmbtb(16777376) fix")
        elif rel == "mods/fo2tweaks.ini":
            ig_vals = [v for k, v in kv_pairs if k.lower() == "improved_grenades"]
            if not ig_vals or any(v != "0" for v in ig_vals):
                raise AssertionError("Overlay fo2tweaks.ini must set active improved_grenades=0")
        elif rel == "mods/sfall-mods.ini":
            has_hl_hdr = any(re.match(r"^\[Highlighting\]\s*(?:$|;)", ln) for ln in active_lines)
            has_cc_hdr = any(re.match(r"^\[CombatControl\]\s*(?:$|;)", ln) for ln in active_lines)
            if not has_hl_hdr or not has_cc_hdr:
                raise AssertionError("Overlay sfall-mods.ini missing valid '[Highlighting]'/'[CombatControl]' headers")

    overlay_guide = overlay_dir / "handheld_guide.txt"
    if not overlay_guide.is_file():
        raise AssertionError(f"Missing overlay walkthrough file: {overlay_guide}")
    raw_overlay_guide = overlay_guide.read_bytes()
    if raw_overlay_guide.startswith(b"\xef\xbb\xbf"):
        raise AssertionError(f"Overlay walkthrough has UTF-8 BOM: {overlay_guide}")
    overlay_guide_txt = raw_overlay_guide.decode("utf-8", errors="strict")
    overlay_chapters = [ln for ln in overlay_guide_txt.splitlines() if ln.startswith("# ")]
    if len(overlay_chapters) < 19:
        raise AssertionError(f"Overlay walkthrough has fewer than 19 chapters: {len(overlay_chapters)}")
    overlay_missing = [ch for ch in overlay_guide_txt if ord(ch) >= 0x20 and ord(ch) not in supported_cps]
    if overlay_missing:
        raise AssertionError(f"Overlay walkthrough has missing MiSans glyphs: {overlay_missing[:10]}")
    if overlay_guide_txt.replace("\r\n", "\n") != guide_norm:
        raise AssertionError(
            f"Overlay walkthrough {overlay_guide} does not match bundled {guide_asset} (ignoring CRLF/LF)"
        )

    print(
        f"[PASS] DAT fix pack verified: {len(dat_entries)} sorted entries, zlib OK, "
        f"glochkzf.int jump patch [340:348]={GLOCHKZF_PATCHED_BYTES.hex()} OK, "
        f"{checked_dat_msgs} CHS .msg verified (0 missing MiSans glyphs), mods_order valid (incl. P0 mods)"
    )
    print(
        f"[PASS] Physical overlay verified: {len(expected_inis)} GBK INIs + "
        f"handheld_guide.txt ({len(overlay_chapters)} chapters, synced with ce.dat) in {overlay_dir}"
    )
    print(f"[PASS] Release APK size: {args.apk.stat().st_size:,} bytes ({args.apk.stat().st_size / (1024 * 1024):.2f} MiB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
