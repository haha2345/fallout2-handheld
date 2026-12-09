#!/usr/bin/env python3
"""
Track A: Static PE/ELF Binary Analyzer for HF162D & Fallout2-CE Mobile
Inspects PE (ddraw.dll, fallout2font.dll, f2_res.dll) and ELF64 (libfallout2-ce.so):
- Headers, sections, imports, exports, version info
- Font loading, encoding (GBK/Big5/UTF-8), sfall hooks & opcodes strings
"""
from __future__ import annotations

import argparse
import json
import re
import struct
import sys
from pathlib import Path
from typing import Dict, List, Tuple

BASE = Path(__file__).resolve().parents[1]
AUDIT = BASE / "audit_work"


def default_pe_files(audit_dir: Path) -> Dict[str, Path]:
    return {
        "ddraw_hf162d": audit_dir / "hf162d_patch" / "HF" / "ddraw.dll",
        "ddraw_hf162a": audit_dir / "hf162a_extract" / "Fallout 2" / "ddraw.dll",
        "fallout2font": audit_dir / "hf162a_extract" / "Fallout 2" / "fallout2font.dll",
        "f2_res": audit_dir / "hf162a_extract" / "Fallout 2" / "f2_res.dll",
    }


def default_elf_files(audit_dir: Path) -> Dict[str, Path]:
    return {
        "libfallout2_ce": audit_dir / "apk_extract" / "lib" / "arm64-v8a" / "libfallout2-ce.so",
    }


PE_FILES = default_pe_files(AUDIT)
ELF_FILES = default_elf_files(AUDIT)


def read_cstr(data: bytes, offset: int, max_len: int = 256) -> str:
    if offset < 0 or offset >= len(data):
        return ""
    end = data.find(b"\x00", offset, min(len(data), offset + max_len))
    if end == -1:
        end = min(len(data), offset + max_len)
    return data[offset:end].decode("ascii", errors="replace")


def parse_pe(path: Path) -> dict:
    data = path.read_bytes()
    data_len = len(data)
    if data_len < 0x40 or data[:2] != b"MZ":
        return {"error": "Not MZ or truncated DOS header"}
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if e_lfanew + 24 > data_len or data[e_lfanew : e_lfanew + 4] != b"PE\x00\x00":
        return {"error": "Not PE or truncated COFF header"}
    machine, num_sections, timestamp, _, _, opt_size, chars = struct.unpack_from(
        "<HHIIIHH", data, e_lfanew + 4
    )
    opt_off = e_lfanew + 24
    if opt_size < 2 or opt_off + opt_size > data_len:
        return {"error": "Truncated PE optional header"}
    magic = struct.unpack_from("<H", data, opt_off)[0]
    if magic not in (0x10B, 0x20B):
        return {"error": f"Unsupported PE optional header magic: {hex(magic)}"}
    is_pe32plus = magic == 0x20B
    min_opt_size = 112 if is_pe32plus else 96
    if opt_size < min_opt_size or opt_off + min_opt_size > data_len:
        return {"error": "PE optional header too small for data directories"}
    if is_pe32plus:
        image_base = struct.unpack_from("<Q", data, opt_off + 24)[0]
        num_rva = struct.unpack_from("<I", data, opt_off + 108)[0]
        dd_off = opt_off + 112
    else:
        image_base = struct.unpack_from("<I", data, opt_off + 28)[0]
        num_rva = struct.unpack_from("<I", data, opt_off + 92)[0]
        dd_off = opt_off + 96

    max_dd = max(0, (opt_off + opt_size - dd_off) // 8)
    data_dirs: List[Tuple[int, int]] = []
    for i in range(min(num_rva, 16, max_dd)):
        entry_off = dd_off + i * 8
        if entry_off + 8 > data_len:
            break
        rva, sz = struct.unpack_from("<II", data, entry_off)
        data_dirs.append((rva, sz))

    sec_off = opt_off + opt_size
    if sec_off + num_sections * 40 > data_len:
        return {"error": "Truncated PE section header table"}
    sections = []
    for i in range(num_sections):
        entry_off = sec_off + i * 40
        s_name = data[entry_off : entry_off + 8].rstrip(b"\x00").decode("ascii", errors="replace")
        vsize, va, rsize, rptr, _, _, _, _, schars = struct.unpack_from(
            "<IIIIIIHHI", data, entry_off + 8
        )
        sections.append({
            "name": s_name,
            "va": va,
            "vsize": vsize,
            "raw_ptr": rptr,
            "raw_size": rsize,
            "chars": hex(schars),
        })

    def rva_to_off(rva: int) -> int:
        for s in sections:
            span = max(s["vsize"], s["raw_size"])
            if s["va"] <= rva < s["va"] + span:
                off = s["raw_ptr"] + (rva - s["va"])
                if 0 <= off < data_len:
                    return off
        return -1

    # Exports
    exports = []
    export_dll_name = ""
    if len(data_dirs) > 0 and data_dirs[0][0] != 0:
        exp_off = rva_to_off(data_dirs[0][0])
        if exp_off != -1 and exp_off + 40 <= data_len:
            (
                _,
                _,
                _,
                _,
                name_rva,
                base,
                num_funcs,
                num_names,
                addr_funcs,
                addr_names,
                addr_ords,
            ) = struct.unpack_from("<IIHHIIIIIII", data, exp_off)
            export_dll_name = read_cstr(data, rva_to_off(name_rva))
            names_off = rva_to_off(addr_names)
            ords_off = rva_to_off(addr_ords)
            funcs_off = rva_to_off(addr_funcs)
            name_map = {}
            if names_off != -1 and ords_off != -1:
                for i in range(min(num_names, 65536)):
                    if names_off + i * 4 + 4 > data_len or ords_off + i * 2 + 2 > data_len:
                        break
                    nrva = struct.unpack_from("<I", data, names_off + i * 4)[0]
                    ord_idx = struct.unpack_from("<H", data, ords_off + i * 2)[0]
                    name_map[ord_idx] = read_cstr(data, rva_to_off(nrva))
            for idx in range(min(num_funcs, 65536)):
                if funcs_off != -1 and funcs_off + idx * 4 + 4 <= data_len:
                    frva = struct.unpack_from("<I", data, funcs_off + idx * 4)[0]
                else:
                    frva = 0
                exports.append({
                    "ordinal": base + idx,
                    "name": name_map.get(idx, f"ord_{base + idx}"),
                    "rva": hex(frva),
                })

    # Imports
    imports = {}
    if len(data_dirs) > 1 and data_dirs[1][0] != 0:
        imp_off = rva_to_off(data_dirs[1][0])
        if imp_off != -1:
            idx = 0
            while imp_off + idx * 20 + 20 <= data_len:
                oft, ts, fc, name_rva, ft = struct.unpack_from("<IIIII", data, imp_off + idx * 20)
                if name_rva == 0 and ft == 0:
                    break
                dll_name = read_cstr(data, rva_to_off(name_rva))
                funcs = []
                thunk_rva = oft if oft != 0 else ft
                toff = rva_to_off(thunk_rva)
                if toff != -1:
                    tidx = 0
                    step = 8 if is_pe32plus else 4
                    ord_flag = (1 << 63) if is_pe32plus else (1 << 31)
                    fmt = "<Q" if is_pe32plus else "<I"
                    while toff + tidx * step + step <= data_len:
                        val = struct.unpack_from(fmt, data, toff + tidx * step)[0]
                        if val == 0:
                            break
                        if val & ord_flag:
                            funcs.append(f"ORD#{val & 0xFFFF}")
                        else:
                            hoff = rva_to_off(val & 0x7FFFFFFF)
                            if hoff != -1 and hoff + 2 < data_len:
                                funcs.append(read_cstr(data, hoff + 2))
                        tidx += 1
                        if tidx > 2000:
                            break
                imports[dll_name] = funcs
                idx += 1
                if idx > 200:
                    break

    # Extract interesting ASCII & UTF-16LE strings
    ascii_strs = [m.group(0).decode("ascii", errors="ignore") for m in re.finditer(rb"[\x20-\x7e]{5,180}", data)]
    utf16_strs = []
    for m in re.finditer(rb"(?:[\x20-\x7e]\x00){5,120}", data):
        try:
            utf16_strs.append(m.group(0).decode("utf-16le"))
        except Exception:
            pass

    keywords = (
        "sfall", "ddraw", "font", "misans", "gbk", "big5", "936", "950", "codepage", "cp936",
        "createfont", "gettext", "textout", "drawtext", "hook", "metarule",
        "fallout2font", "f2_res", "edg", "hires", "mods_order", "translations",
        "chs", "cht", "chinese", "unicode", "utf", "freetype", "ttf", "v4.", "4.4."
    )
    interesting_ascii = []
    seen = set()
    for s in ascii_strs:
        sl = s.lower()
        if any(k in sl for k in keywords) and s not in seen:
            seen.add(s)
            interesting_ascii.append(s)
    interesting_utf16 = []
    seen16 = set()
    for s in utf16_strs:
        sl = s.lower()
        if any(k in sl for k in keywords) and s not in seen16:
            seen16.add(s)
            interesting_utf16.append(s)

    return {
        "size": data_len,
        "machine": hex(machine),
        "image_base": hex(image_base),
        "timestamp": timestamp,
        "export_dll_name": export_dll_name,
        "sections": sections,
        "exports": exports,
        "imports": imports,
        "interesting_ascii_count": len(interesting_ascii),
        "interesting_ascii_sample": interesting_ascii[:150],
        "interesting_utf16_sample": interesting_utf16[:80],
    }


def parse_elf64(path: Path) -> dict:
    data = path.read_bytes()
    data_len = len(data)
    if data_len < 64 or data[:4] != b"\x7fELF":
        return {"error": "Not ELF or truncated ELF64 header"}
    ei_class = data[4]
    ei_data = data[5]
    if ei_class != 2:
        return {"error": f"Not ELF64 (ei_class={ei_class})"}
    if ei_data != 1:
        return {"error": f"Not little-endian ELF64 (ei_data={ei_data})"}
    e_machine = struct.unpack_from("<H", data, 18)[0]
    e_shoff = struct.unpack_from("<Q", data, 40)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 58)

    if e_shnum > 0:
        if e_shentsize < 64 or e_shoff + e_shnum * e_shentsize > data_len:
            return {"error": "Truncated or invalid ELF64 section header table"}

    shdrs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        (
            sh_name,
            sh_type,
            sh_flags,
            sh_addr,
            sh_offset,
            sh_size,
            sh_link,
            sh_info,
            sh_addralign,
            sh_entsize,
        ) = struct.unpack_from("<IIQQQQIIQQ", data, off)
        shdrs.append({
            "name_off": sh_name,
            "type": sh_type,
            "flags": sh_flags,
            "addr": sh_addr,
            "offset": sh_offset,
            "size": sh_size,
            "link": sh_link,
            "entsize": sh_entsize,
            "name": "",
        })

    if shdrs and e_shstrndx < len(shdrs):
        shstr_off = shdrs[e_shstrndx]["offset"]
        if shstr_off < data_len:
            for s in shdrs:
                s["name"] = read_cstr(data, shstr_off + s["name_off"])

    needed_libs = []
    exported_syms = []
    for s in shdrs:
        sec_off = s["offset"]
        sec_size = s["size"]
        if sec_off >= data_len:
            continue
        usable_size = min(sec_size, data_len - sec_off)
        if s["name"] == ".dynamic" and s["entsize"] >= 16:
            dynstr_sec = shdrs[s["link"]] if s["link"] < len(shdrs) else None
            if dynstr_sec and dynstr_sec["offset"] < data_len:
                step = s["entsize"]
                for i in range(usable_size // step):
                    d_tag, d_val = struct.unpack_from("<qQ", data, sec_off + i * step)
                    if d_tag == 1:  # DT_NEEDED
                        needed_libs.append(read_cstr(data, dynstr_sec["offset"] + d_val))
        if s["name"] == ".dynsym" and s["entsize"] >= 24:
            dynstr_sec = shdrs[s["link"]] if s["link"] < len(shdrs) else None
            if dynstr_sec and dynstr_sec["offset"] < data_len:
                step = s["entsize"]
                for i in range(usable_size // step):
                    st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from(
                        "<IBBHQQ", data, sec_off + i * step
                    )
                    if st_shndx != 0 and st_name != 0:
                        nm = read_cstr(data, dynstr_sec["offset"] + st_name)
                        if any(
                            k in nm.lower()
                            for k in (
                                "font", "text", "sfall", "hook", "jni", "main",
                                "gbk", "big5", "chinese", "lang", "msg", "dat"
                            )
                        ):
                            exported_syms.append(nm)

    ascii_strs = [m.group(0).decode("ascii", errors="ignore") for m in re.finditer(rb"[\x20-\x7e]{5,200}", data)]
    keywords = (
        "sfall", "font.ini", "misans", "notosans", "gbk", "big5", "chinese", "chs", "cht",
        "encoding", "maxheight", "hook_", "ce.dat", "game.cfg", "ddraw.ini",
        "mods_order", "extra_msg_file", "rest_option_msgs", "set_party_member_cc",
        "metarule", "register_hook", "text/", "falloutclassicdialog", "ptm55ft",
        "utf-8", "cp936", "cp950"
    )
    hits = []
    seen = set()
    for st in ascii_strs:
        sl = st.lower()
        if any(k in sl for k in keywords) and st not in seen:
            seen.add(st)
            hits.append(st)

    return {
        "size": data_len,
        "ei_class": ei_class,
        "e_machine": hex(e_machine),
        "sections": [(s["name"], s["size"]) for s in shdrs if s["name"]],
        "dt_needed": needed_libs,
        "matching_dynsyms_count": len(exported_syms),
        "matching_dynsyms_sample": exported_syms[:100],
        "keyword_strings_count": len(hits),
        "keyword_strings": hits[:250],
    }


def _parse_target_specs(specs: List[str]) -> Dict[str, Path]:
    targets: Dict[str, Path] = {}
    for spec in specs:
        if "=" in spec:
            name, raw_path = spec.split("=", 1)
            name = name.strip()
            p = Path(raw_path.strip())
            if not name:
                name = p.stem
        else:
            p = Path(spec.strip())
            name = p.stem
        targets[name] = p
    return targets


def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Static PE/ELF64 analyzer for HF 1.6.2D DLLs and Fallout2-CE native libraries."
    )
    parser.add_argument(
        "--audit-dir",
        type=Path,
        default=AUDIT,
        help="Base audit_work directory for default PE/ELF target paths (default: audit_work/)",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=None,
        help="Output JSON report path (default: <audit-dir>/track_a_binaries.json)",
    )
    parser.add_argument(
        "--pe",
        action="append",
        default=[],
        metavar="[NAME=]PATH",
        help="Analyze specific PE file(s); overrides default audit_work/ target list when provided",
    )
    parser.add_argument(
        "--elf",
        action="append",
        default=[],
        metavar="[NAME=]PATH",
        help="Analyze specific ELF64 file(s); overrides default audit_work/ target list when provided",
    )
    args = parser.parse_args(argv)

    if args.pe or args.elf:
        pe_files = _parse_target_specs(args.pe)
        elf_files = _parse_target_specs(args.elf)
    else:
        pe_files = default_pe_files(args.audit_dir)
        elf_files = default_elf_files(args.audit_dir)

    report = {"pe": {}, "elf": {}}
    found_count = 0
    for k, p in pe_files.items():
        if p.is_file():
            found_count += 1
            report["pe"][k] = parse_pe(p)
        else:
            report["pe"][k] = {"error": f"Missing {p}"}
    for k, p in elf_files.items():
        if p.is_file():
            found_count += 1
            report["elf"][k] = parse_elf64(p)
        else:
            report["elf"][k] = {"error": f"Missing {p}"}

    for k, v in report["pe"].items():
        if "error" in v:
            print(f"[PE {k}] ERROR: {v['error']}")
        else:
            print(
                f"[PE {k}] size={v['size']} exp_dll={v['export_dll_name']} "
                f"exports={len(v['exports'])} imports={list(v['imports'].keys())} "
                f"hits={v['interesting_ascii_count']}"
            )
    for k, v in report["elf"].items():
        if "error" in v:
            print(f"[ELF {k}] ERROR: {v['error']}")
        else:
            print(
                f"[ELF {k}] size={v['size']} needed={v['dt_needed']} "
                f"dynsyms={v['matching_dynsyms_count']} hits={v['keyword_strings_count']}"
            )

    if found_count == 0:
        print(
            "[ERROR] All target PE/ELF input files are missing; no report written.",
            file=sys.stderr,
        )
        return 1

    out = args.out if args.out is not None else (args.audit_dir / "track_a_binaries.json")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8", newline="\n")
    print(f"Wrote {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
