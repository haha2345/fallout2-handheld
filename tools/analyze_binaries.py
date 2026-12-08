#!/usr/bin/env python3
"""
Track A: Static PE/ELF Binary Analyzer for HF162D & Fallout2-CE Mobile
Inspects PE (ddraw.dll, fallout2font.dll, f2_res.dll) and ELF64 (libfallout2-ce.so):
- Headers, sections, imports, exports, version info
- Font loading, encoding (GBK/Big5/UTF-8), sfall hooks & opcodes strings
"""
import os
import re
import struct
import json
from pathlib import Path

BASE = Path(__file__).resolve().parents[1]
AUDIT = BASE / "audit_work"

PE_FILES = {
    "ddraw_hf162d": AUDIT / "hf162d_patch" / "HF" / "ddraw.dll",
    "ddraw_hf162a": AUDIT / "hf162a_extract" / "Fallout 2" / "ddraw.dll",
    "fallout2font": AUDIT / "hf162a_extract" / "Fallout 2" / "fallout2font.dll",
    "f2_res": AUDIT / "hf162a_extract" / "Fallout 2" / "f2_res.dll",
}
ELF_FILES = {
    "libfallout2_ce": AUDIT / "apk_extract" / "lib" / "arm64-v8a" / "libfallout2-ce.so",
}

def read_cstr(data: bytes, offset: int, max_len: int = 256) -> str:
    if offset < 0 or offset >= len(data):
        return ""
    end = data.find(b"\x00", offset, min(len(data), offset + max_len))
    if end == -1:
        end = min(len(data), offset + max_len)
    return data[offset:end].decode("ascii", errors="replace")

def parse_pe(path: Path) -> dict:
    data = path.read_bytes()
    if data[:2] != b"MZ":
        return {"error": "Not MZ"}
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if data[e_lfanew:e_lfanew+4] != b"PE\x00\x00":
        return {"error": "Not PE"}
    machine, num_sections, timestamp, _, _, opt_size, chars = struct.unpack_from("<HHIIIHH", data, e_lfanew + 4)
    opt_off = e_lfanew + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    is_pe32plus = (magic == 0x20B)
    if is_pe32plus:
        image_base = struct.unpack_from("<Q", data, opt_off + 24)[0]
        num_rva = struct.unpack_from("<I", data, opt_off + 108)[0]
        dd_off = opt_off + 112
    else:
        image_base = struct.unpack_from("<I", data, opt_off + 28)[0]
        num_rva = struct.unpack_from("<I", data, opt_off + 92)[0]
        dd_off = opt_off + 96
    data_dirs = []
    for i in range(min(num_rva, 16)):
        rva, sz = struct.unpack_from("<II", data, dd_off + i * 8)
        data_dirs.append((rva, sz))

    sec_off = opt_off + opt_size
    sections = []
    for i in range(num_sections):
        s_name = data[sec_off + i*40 : sec_off + i*40 + 8].rstrip(b"\x00").decode("ascii", errors="replace")
        vsize, va, rsize, rptr, _, _, _, _, schars = struct.unpack_from("<IIIIIIHHI", data, sec_off + i*40 + 8)
        sections.append({
            "name": s_name, "va": va, "vsize": vsize, "raw_ptr": rptr, "raw_size": rsize, "chars": hex(schars)
        })

    def rva_to_off(rva: int) -> int:
        for s in sections:
            span = max(s["vsize"], s["raw_size"])
            if s["va"] <= rva < s["va"] + span:
                off = s["raw_ptr"] + (rva - s["va"])
                if off < len(data):
                    return off
        return -1

    # Exports
    exports = []
    export_dll_name = ""
    if len(data_dirs) > 0 and data_dirs[0][0] != 0:
        exp_off = rva_to_off(data_dirs[0][0])
        if exp_off != -1:
            _, _, _, _, name_rva, base, num_funcs, num_names, addr_funcs, addr_names, addr_ords = struct.unpack_from("<IIHHIIIIIII", data, exp_off)
            export_dll_name = read_cstr(data, rva_to_off(name_rva))
            names_off = rva_to_off(addr_names)
            ords_off = rva_to_off(addr_ords)
            funcs_off = rva_to_off(addr_funcs)
            name_map = {}
            if names_off != -1 and ords_off != -1:
                for i in range(num_names):
                    nrva = struct.unpack_from("<I", data, names_off + i*4)[0]
                    ord_idx = struct.unpack_from("<H", data, ords_off + i*2)[0]
                    name_map[ord_idx] = read_cstr(data, rva_to_off(nrva))
            for idx in range(num_funcs):
                frva = struct.unpack_from("<I", data, funcs_off + idx*4)[0] if funcs_off != -1 else 0
                exports.append({
                    "ordinal": base + idx,
                    "name": name_map.get(idx, f"ord_{base+idx}"),
                    "rva": hex(frva),
                })

    # Imports
    imports = {}
    if len(data_dirs) > 1 and data_dirs[1][0] != 0:
        imp_off = rva_to_off(data_dirs[1][0])
        if imp_off != -1:
            idx = 0
            while True:
                oft, ts, fc, name_rva, ft = struct.unpack_from("<IIIII", data, imp_off + idx * 20)
                if name_rva == 0 and ft == 0:
                    break
                dll_name = read_cstr(data, rva_to_off(name_rva))
                funcs = []
                thunk_rva = oft if oft != 0 else ft
                toff = rva_to_off(thunk_rva)
                if toff != -1:
                    tidx = 0
                    while True:
                        if is_pe32plus:
                            val = struct.unpack_from("<Q", data, toff + tidx * 8)[0]
                            ord_flag = 1 << 63
                        else:
                            val = struct.unpack_from("<I", data, toff + tidx * 4)[0]
                            ord_flag = 1 << 31
                        if val == 0:
                            break
                        if val & ord_flag:
                            funcs.append(f"ORD#{val & 0xFFFF}")
                        else:
                            hoff = rva_to_off(val & 0x7FFFFFFF)
                            if hoff != -1:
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
        "sfall", "ddraw", "font", "gbk", "big5", "936", "950", "codepage", "cp936",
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
        "size": len(data),
        "machine": hex(machine),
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
    if data[:4] != b"\x7fELF":
        return {"error": "Not ELF"}
    ei_class = data[4]
    e_machine = struct.unpack_from("<H", data, 18)[0]
    e_shoff = struct.unpack_from("<Q", data, 40)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 58)

    shdrs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_addralign, sh_entsize = struct.unpack_from(
            "<IIQQQQIIQQ", data, off
        )
        shdrs.append({
            "name_off": sh_name, "type": sh_type, "flags": sh_flags, "addr": sh_addr,
            "offset": sh_offset, "size": sh_size, "link": sh_link, "entsize": sh_entsize
        })
    shstr_off = shdrs[e_shstrndx]["offset"]
    for s in shdrs:
        s["name"] = read_cstr(data, shstr_off + s["name_off"])

    needed_libs = []
    exported_syms = []
    for s in shdrs:
        if s["name"] == ".dynamic" and s["entsize"] >= 16:
            # Find dynstr
            dynstr_sec = shdrs[s["link"]] if s["link"] < len(shdrs) else None
            if dynstr_sec:
                for i in range(s["size"] // 16):
                    d_tag, d_val = struct.unpack_from("<qQ", data, s["offset"] + i * 16)
                    if d_tag == 1: # DT_NEEDED
                        needed_libs.append(read_cstr(data, dynstr_sec["offset"] + d_val))
        if s["name"] == ".dynsym" and s["entsize"] >= 24:
            dynstr_sec = shdrs[s["link"]] if s["link"] < len(shdrs) else None
            if dynstr_sec:
                for i in range(s["size"] // 24):
                    st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from("<IBBHQQ", data, s["offset"] + i * 24)
                    if st_shndx != 0 and st_name != 0:
                        nm = read_cstr(data, dynstr_sec["offset"] + st_name)
                        if any(k in nm.lower() for k in ("font", "text", "sfall", "hook", "jni", "main", "gbk", "big5", "chinese", "lang", "msg", "dat")):
                            exported_syms.append(nm)

    ascii_strs = [m.group(0).decode("ascii", errors="ignore") for m in re.finditer(rb"[\x20-\x7e]{5,200}", data)]
    keywords = (
        "sfall", "font.ini", "notosans", "gbk", "big5", "chinese", "chs", "cht",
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
        "size": len(data),
        "ei_class": ei_class,
        "e_machine": hex(e_machine),
        "sections": [(s["name"], s["size"]) for s in shdrs if s["name"]],
        "dt_needed": needed_libs,
        "matching_dynsyms_count": len(exported_syms),
        "matching_dynsyms_sample": exported_syms[:100],
        "keyword_strings_count": len(hits),
        "keyword_strings": hits[:250],
    }

def main():
    report = {"pe": {}, "elf": {}}
    for k, p in PE_FILES.items():
        if p.exists():
            report["pe"][k] = parse_pe(p)
        else:
            report["pe"][k] = {"error": f"Missing {p}"}
    for k, p in ELF_FILES.items():
        if p.exists():
            report["elf"][k] = parse_elf64(p)
        else:
            report["elf"][k] = {"error": f"Missing {p}"}

    out = AUDIT / "track_a_binaries.json"
    out.write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"Wrote {out}")
    for k, v in report["pe"].items():
        if "error" in v:
            print(f"[PE {k}] ERROR: {v['error']}")
        else:
            print(f"[PE {k}] size={v['size']} exp_dll={v['export_dll_name']} exports={len(v['exports'])} imports={list(v['imports'].keys())} hits={v['interesting_ascii_count']}")
    for k, v in report["elf"].items():
        if "error" in v:
            print(f"[ELF {k}] ERROR: {v['error']}")
        else:
            print(f"[ELF {k}] size={v['size']} needed={v['dt_needed']} dynsyms={v['matching_dynsyms_count']} hits={v['keyword_strings_count']}")

if __name__ == "__main__":
    main()
