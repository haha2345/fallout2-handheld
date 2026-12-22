#!/usr/bin/env python3
"""
Wave 1A - HF 1.6.2D Multi-Mod Reverse & Bug Auditor + Fix DAT Builder
Implements:
- Fallout 2 DAT2 reader & writer (strict case-insensitive ASCII sort + binary-search self-test)
- Starlite .int bytecode parser, disassembler & sfall/GVAR/MSG analyzer
- AUD-01 .. AUD-08 cross-mod audit suite for HF 1.6.2D + RPU + Companion Expansion
- Builds releases/zz_hf162d_handheld_fix.dat and mods_order_handheld.txt
"""

import argparse
import hashlib
import json
import os
import re
import struct
import sys
import zlib
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

PORT = Path(__file__).resolve().parents[1]
AUDIT_WORK = PORT / "audit_work"
HF162A_DIR = AUDIT_WORK / "hf162a_extract" / "Fallout 2"
HF162D_DIR = AUDIT_WORK / "hf162d_patch" / "HF"
HF162A_LIST = AUDIT_WORK / "hf162a_list.txt"
RELEASES_DIR = PORT / "releases"
OVERLAY_DIR = RELEASES_DIR / "handheld_overlay"

HANDHELD_ACTIVE_MODS: List[str] = [
    "cassidy_head.dat",
    "cassidy_voice_joey_bracken_hq.dat",
    "f2_res.dat",
    "npc_armor.dat",
    "party_orders.dat",
    "party_orders_chs.dat",
    "rpu.dat",
    "rpu_chinese_simplified.dat",
    "rpu_enhanced_worldmap.dat",
    "WM_CHS_v0.5.dat",
    "rpu_extended_flamer.dat",
    "rpu_improved_mysterious_stranger.dat",
    "rpu_rifle_animations.dat",
    "rpu_wakizashi_animations.dat",
    "talking_heads_audio.dat",
    "talking_heads.dat",
    "talking_heads_that_rpu_map_update_patch.dat",
    "audio_chs.dat",
    "DOGMET.dat",
    "Miria_V1.dat",
    "fo2tweaks.dat",
    "Z_UP_video.dat",
    "colorful_skilldex.dat",
    "sound_pipboy.dat",
    "x_rpu_companion_expansion.dat",
    "x_rpu_companion_expansion_v50_hotfix.dat",
    "D_car.dat",
]

HANDHELD_DISABLED_MODS: List[str] = [
    "InventoryFilter.dat",
    "F2MechanicsMiniRework.dat",
    "EPA12.dat",
    "TW_4.0.dat",
    "Perk_up.dat",
    "loadout.dat",
    "sound_new.dat",
    "A_car.dat",
    "B_car.dat",
    "C_car.dat",
]

# Sfall opcode map (0x8156 .. 0x8281) verified from HF162D ddraw.dll & ce.dat scripts
SFALL_OPCODES: Dict[int, str] = {
    0x8156: "read_byte",
    0x8157: "read_short",
    0x8158: "read_int",
    0x8159: "read_string",
    0x815A: "set_pc_base_stat",
    0x815B: "set_pc_extra_stat",
    0x815C: "get_pc_base_stat",
    0x815D: "get_pc_extra_stat",
    0x815E: "set_critter_base_stat",
    0x815F: "set_critter_extra_stat",
    0x8160: "get_critter_base_stat",
    0x8161: "get_critter_extra_stat",
    0x8162: "tap_key",
    0x8163: "get_year",
    0x8164: "game_loaded",
    0x8165: "graphics_funcs_available",
    0x8166: "load_shader",
    0x8167: "free_shader",
    0x8168: "activate_shader",
    0x8169: "deactivate_shader",
    0x816A: "set_global_script_repeat",
    0x816B: "input_funcs_available",
    0x816C: "key_pressed",
    0x816D: "set_shader_int",
    0x816E: "set_shader_float",
    0x816F: "set_shader_vector",
    0x8170: "in_world_map",
    0x8171: "force_encounter",
    0x8172: "set_world_map_pos",
    0x8173: "get_world_map_x_pos",
    0x8174: "get_world_map_y_pos",
    0x8175: "set_dm_model",
    0x8176: "set_df_model",
    0x8177: "set_movie_path",
    0x8178: "set_perk_image",
    0x8179: "set_perk_ranks",
    0x817A: "set_perk_level",
    0x817B: "set_perk_stat",
    0x817C: "set_perk_stat_mag",
    0x817D: "set_perk_skill1",
    0x817E: "set_perk_skill1_mag",
    0x817F: "set_perk_type",
    0x8180: "set_perk_skill2",
    0x8181: "set_perk_skill2_mag",
    0x8182: "set_perk_str",
    0x8183: "set_perk_per",
    0x8184: "set_perk_end",
    0x8185: "set_perk_chr",
    0x8186: "set_perk_int",
    0x8187: "set_perk_agl",
    0x8188: "set_perk_lck",
    0x8189: "set_perk_name",
    0x818A: "set_perk_desc",
    0x818B: "set_pipboy_available",
    0x818C: "get_kill_counter",
    0x818D: "mod_kill_counter",
    0x818E: "get_perk_owed",
    0x818F: "set_perk_owed",
    0x8190: "get_perk_available",
    0x8191: "get_critter_current_ap",
    0x8192: "set_critter_current_ap",
    0x8193: "active_hand",
    0x8194: "toggle_active_hand",
    0x8195: "set_weapon_knockback",
    0x8196: "set_target_knockback",
    0x8197: "set_attacker_knockback",
    0x8198: "remove_weapon_knockback",
    0x8199: "remove_target_knockback",
    0x819A: "remove_attacker_knockback",
    0x819B: "set_global_script_type",
    0x819C: "available_global_script_types",
    0x819D: "set_sfall_global",
    0x819E: "get_sfall_global_int",
    0x819F: "get_sfall_global_float",
    0x81A0: "set_pickpocket_max",
    0x81A1: "set_hit_chance_max",
    0x81A2: "set_skill_max",
    0x81A3: "eax_available",
    0x81A4: "set_eax_environment",
    0x81A5: "inc_npc_level",
    0x81A6: "get_viewport_x",
    0x81A7: "get_viewport_y",
    0x81A8: "set_viewport_x",
    0x81A9: "set_viewport_y",
    0x81AA: "set_xp_mod",
    0x81AB: "set_perk_level_mod",
    0x81AC: "get_ini_setting",
    0x81AD: "get_shader_version",
    0x81AE: "set_shader_mode",
    0x81AF: "get_game_mode",
    0x81B0: "force_graphics_refresh",
    0x81B1: "get_shader_texture",
    0x81B2: "set_shader_texture",
    0x81B3: "get_uptime",
    0x81B4: "set_stat_max",
    0x81B5: "set_stat_min",
    0x81B6: "set_car_current_town",
    0x81B7: "set_pc_stat_max",
    0x81B8: "set_pc_stat_min",
    0x81B9: "set_npc_stat_max",
    0x81BA: "set_npc_stat_min",
    0x81BB: "set_fake_perk",
    0x81BC: "set_fake_trait",
    0x81BD: "set_selectable_perk",
    0x81BE: "set_perkbox_title",
    0x81BF: "hide_real_perks",
    0x81C0: "show_real_perks",
    0x81C1: "has_fake_perk",
    0x81C2: "has_fake_trait",
    0x81C3: "perk_add_mode",
    0x81C4: "clear_selectable_perks",
    0x81C5: "set_critter_hit_chance_mod",
    0x81C6: "set_base_hit_chance_mod",
    0x81C7: "set_critter_skill_mod",
    0x81C8: "set_base_skill_mod",
    0x81C9: "set_critter_pickpocket_mod",
    0x81CA: "set_base_pickpocket_mod",
    0x81CB: "set_pyromaniac_mod",
    0x81CC: "apply_heaveho_fix",
    0x81CD: "set_swiftlearner_mod",
    0x81CE: "set_hp_per_level_mod",
    0x81CF: "write_byte",
    0x81D0: "write_short",
    0x81D1: "write_int",
    0x81D2: "call_offset_v0",
    0x81D3: "call_offset_v1",
    0x81D4: "call_offset_v2",
    0x81D5: "call_offset_v3",
    0x81D6: "call_offset_v4",
    0x81D7: "call_offset_r0",
    0x81D8: "call_offset_r1",
    0x81D9: "call_offset_r2",
    0x81DA: "call_offset_r3",
    0x81DB: "call_offset_r4",
    0x81DC: "show_iface_tag",
    0x81DD: "hide_iface_tag",
    0x81DE: "is_iface_tag_active",
    0x81DF: "get_bodypart_hit_modifier",
    0x81E0: "set_bodypart_hit_modifier",
    0x81E1: "set_critical_table",
    0x81E2: "get_critical_table",
    0x81E3: "reset_critical_table",
    0x81E4: "get_sfall_arg",
    0x81E5: "set_sfall_return",
    0x81E6: "set_unspent_ap_bonus",
    0x81E7: "get_unspent_ap_bonus",
    0x81E8: "set_unspent_ap_perk_bonus",
    0x81E9: "get_unspent_ap_perk_bonus",
    0x81EA: "init_hook",
    0x81EB: "get_ini_string",
    0x81EC: "sqrt",
    0x81ED: "abs",
    0x81EE: "sin",
    0x81EF: "cos",
    0x81F0: "tan",
    0x81F1: "arctan",
    0x81F2: "set_palette",
    0x81F3: "remove_script",
    0x81F4: "set_script",
    0x81F5: "get_script",
    0x81F6: "nb_create_char",
    0x81F7: "fs_create",
    0x81F8: "fs_copy",
    0x81F9: "fs_find",
    0x81FA: "fs_write_byte",
    0x81FB: "fs_write_short",
    0x81FC: "fs_write_int",
    0x81FD: "fs_write_float",
    0x81FE: "fs_write_string",
    0x81FF: "fs_delete",
    0x8200: "fs_size",
    0x8201: "fs_pos",
    0x8202: "fs_seek",
    0x8203: "fs_resize",
    0x8204: "get_proto_data",
    0x8205: "set_proto_data",
    0x8206: "set_self",
    0x8207: "register_hook",
    0x8208: "fs_write_bstring",
    0x8209: "fs_read_byte",
    0x820A: "fs_read_short",
    0x820B: "fs_read_int",
    0x820C: "fs_read_float",
    0x820D: "list_begin",
    0x820E: "list_next",
    0x820F: "list_end",
    0x8210: "sfall_ver_major",
    0x8211: "sfall_ver_minor",
    0x8212: "sfall_ver_build",
    0x8213: "hero_select_win",
    0x8214: "set_hero_race",
    0x8215: "set_hero_style",
    0x8216: "set_critter_burst_disable",
    0x8217: "get_weapon_ammo_pid",
    0x8218: "set_weapon_ammo_pid",
    0x8219: "get_weapon_ammo_count",
    0x821A: "set_weapon_ammo_count",
    0x821B: "write_string",
    0x821C: "get_mouse_x",
    0x821D: "get_mouse_y",
    0x821E: "get_mouse_buttons",
    0x821F: "get_window_under_mouse",
    0x8220: "get_screen_width",
    0x8221: "get_screen_height",
    0x8222: "stop_game",
    0x8223: "resume_game",
    0x8224: "create_message_window",
    0x8225: "remove_trait",
    0x8226: "get_light_level",
    0x8227: "refresh_pc_art",
    0x8228: "get_attack_type",
    0x8229: "force_encounter_with_flags",
    0x822A: "set_map_time_multi",
    0x822B: "play_sfall_sound",
    0x822C: "stop_sfall_sound",
    0x822D: "create_array",
    0x822E: "set_array",
    0x822F: "get_array",
    0x8230: "free_array",
    0x8231: "len_array",
    0x8232: "resize_array",
    0x8233: "temp_array",
    0x8234: "fix_array",
    0x8235: "string_split",
    0x8236: "list_as_array",
    0x8237: "atoi",
    0x8238: "atof",
    0x8239: "scan_array",
    0x823A: "get_tile_fid",
    0x823B: "modified_ini",
    0x823C: "get_sfall_args",
    0x823D: "set_sfall_arg",
    0x823E: "force_aimed_shots",
    0x823F: "disable_aimed_shots",
    0x8240: "mark_movie_played",
    0x8241: "get_npc_level",
    0x8242: "set_critter_skill_points",
    0x8243: "get_critter_skill_points",
    0x8244: "set_available_skill_points",
    0x8245: "get_available_skill_points",
    0x8246: "mod_skill_points_per_level",
    0x8247: "set_perk_freq",
    0x8248: "get_last_target",
    0x8249: "get_last_attacker",
    0x824A: "block_combat",
    0x824B: "tile_under_cursor",
    0x824C: "gdialog_get_barter_mod",
    0x824D: "set_inven_ap_cost",
    0x824E: "substr",
    0x824F: "strlen",
    0x8250: "sprintf",
    0x8251: "charcode",
    0x8253: "typeof",
    0x8254: "save_array",
    0x8255: "load_array",
    0x8256: "array_key",
    0x8257: "arrayexpr",
    0x825A: "reg_anim_destroy",
    0x825B: "reg_anim_animate_and_hide",
    0x825C: "reg_anim_combat_check",
    0x825D: "reg_anim_light",
    0x825E: "reg_anim_change_fid",
    0x825F: "reg_anim_take_out",
    0x8260: "reg_anim_turn_towards",
    0x8261: "metarule2_explosions",
    0x8262: "register_hook_proc",
    0x8263: "power",
    0x8264: "log",
    0x8265: "exponent",
    0x8266: "ceil",
    0x8267: "round",
    0x826B: "message_str_game",
    0x826C: "sneak_success",
    0x826D: "tile_light",
    0x826E: "obj_blocking_line",
    0x826F: "obj_blocking_tile",
    0x8270: "tile_get_objs",
    0x8271: "party_member_list",
    0x8272: "path_find_to",
    0x8273: "create_spatial",
    0x8274: "art_exists",
    0x8275: "obj_is_carrying_obj",
    0x8276: "sfall_func0",
    0x8277: "sfall_func1",
    0x8278: "sfall_func2",
    0x8279: "sfall_func3",
    0x827A: "sfall_func4",
    0x827B: "sfall_func5",
    0x827C: "sfall_func6",
    0x827D: "register_hook_proc_spec",
    0x827E: "reg_anim_callback",
    0x827F: "div",
    0x8280: "sfall_func7",
    0x8281: "sfall_func8",
}

HOOK_NAMES: Dict[int, str] = {
    0: "HOOK_TOHIT",
    1: "HOOK_AFTERHITROLL",
    2: "HOOK_CALCAPCOST",
    3: "HOOK_DEATHANIM1",
    4: "HOOK_DEATHANIM2",
    5: "HOOK_COMBATDAMAGE",
    6: "HOOK_ONDEATH",
    7: "HOOK_FINDTARGET",
    8: "HOOK_USEOBJON",
    9: "HOOK_REMOVEINVENOBJ",
    10: "HOOK_BARTERPRICE",
    11: "HOOK_MOVECOST",
    12: "HOOK_HEXMOVEBLOCKING",
    13: "HOOK_HEXAIBLOCKING",
    14: "HOOK_HEXSHOOTBLOCKING",
    15: "HOOK_HEXSIGHTBLOCKING",
    16: "HOOK_ITEMDAMAGE",
    17: "HOOK_AMMOCOST",
    18: "HOOK_USEOBJ",
    19: "HOOK_KEYPRESS",
    20: "HOOK_MOUSECLICK",
    21: "HOOK_USESKILL",
    22: "HOOK_STEAL",
    23: "HOOK_WITHINPERCEPTION",
    24: "HOOK_INVENTORYMOVE",
    25: "HOOK_INVENWIELD",
    26: "HOOK_ADJUSTFID",
    27: "HOOK_COMBATTURN",
    28: "HOOK_CARTRAVEL",
    29: "HOOK_SETGLOBALVAR",
    30: "HOOK_RESTTIMER",
    31: "HOOK_GAMEMODECHANGE",
    32: "HOOK_USEANIMOBJ",
    33: "HOOK_EXPLOSIVETIMER",
    34: "HOOK_DESCRIPTIONOBJ",
    35: "HOOK_USESKILLON",
    36: "HOOK_ONEXPLOSION",
    37: "HOOK_SUBCOMBATDAMAGE",
    38: "HOOK_SETLIGHTING",
    39: "HOOK_SNEAK",
    40: "HOOK_STDPROCEDURE",
    41: "HOOK_STDPROCEDURE_END",
    42: "HOOK_TARGETOBJECT",
    43: "HOOK_ENCOUNTER",
    44: "HOOK_ADJUSTPOISON",
    45: "HOOK_ADJUSTRADS",
    46: "HOOK_ROLLCHECK",
    47: "HOOK_BESTWEAPON",
    48: "HOOK_CANUSEWEAPON",
    49: "HOOK_BUILDSFXWEAPON",
}

# Compatibility classification from engine/SFALL_COMPATIBILITY.md
CE_UNSUPPORTED_OPCODES: Set[str] = {
    "read_byte", "read_short", "read_int", "read_string",
    "write_byte", "write_short", "write_int", "write_string",
    "call_offset_v0", "call_offset_v1", "call_offset_v2", "call_offset_v3", "call_offset_v4",
    "call_offset_r0", "call_offset_r1", "call_offset_r2", "call_offset_r3", "call_offset_r4",
    "load_shader", "free_shader", "activate_shader", "deactivate_shader",
    "set_shader_int", "set_shader_float", "set_shader_vector", "set_shader_mode",
    "get_shader_version", "get_shader_texture", "set_shader_texture",
    "set_weapon_knockback", "set_target_knockback", "set_attacker_knockback",
    "remove_weapon_knockback", "remove_target_knockback", "remove_attacker_knockback",
    "fs_create", "fs_write_byte", "fs_write_short", "fs_write_int", "fs_write_float",
    "fs_write_string", "fs_write_bstring", "fs_read_byte", "fs_read_short",
    "fs_read_int", "fs_read_float", "fs_size", "fs_pos", "fs_seek", "fs_resize",
    "set_fake_perk_npc", "set_fake_trait_npc", "set_selectable_perk_npc",
    "has_fake_perk_npc", "has_fake_trait_npc",
    "available_global_script_types", "block_combat", "get_last_target", "get_last_attacker",
    "set_spray_settings", "interface_print", "interface_overlay",
    "get_current_inven_size", "lock_is_jammed", "unjam_lock", "set_unjam_locks_time",
    "modified_ini", "set_dude_obj", "stop_game", "resume_game",
    "get_viewport_x", "get_viewport_y", "set_viewport_x", "set_viewport_y",
    "get_metarule_table", "item_make_explosive", "set_critter_skill_mod",
    "set_base_skill_mod", "init_hook", "input_funcs_available", "nb_create_char",
    "set_eax_environment", "force_graphics_refresh", "set_palette",
    "set_pickpocket_max", "set_hit_chance_max", "set_xp_mod",
    "set_critter_hit_chance_mod", "set_base_hit_chance_mod", "set_hp_per_level_mod",
    "set_base_pickpocket_mod", "set_critter_pickpocket_mod", "set_drugs_data",
    "get_kill_counter", "mod_kill_counter", "set_pipboy_available",
    "get_can_rest_on_map", "set_can_rest_on_map", "set_worldmap_heal_time",
    "exec_map_update_scripts", "get_map_enter_position", "set_map_enter_position",
    "has_fake_perk", "set_fake_perk", "has_fake_trait", "set_fake_trait",
    "set_selectable_perk", "set_perkbox_title", "hide_real_perks", "show_real_perks",
    "perk_add_mode", "clear_selectable_perks", "add_trait", "remove_trait",
    "set_pyromaniac_mod", "apply_heaveho_fix", "set_swiftlearner_mod",
    "intface_is_hidden", "intface_hide", "intface_show", "set_quest_failure_value",
    "get_string_pointer", "set_dm_model", "set_df_model",
}

CE_UNSUPPORTED_HOOKS: Set[int] = {
    3,   # HOOK_DEATHANIM1
    7,   # HOOK_FINDTARGET
    12,  # HOOK_HEXMOVEBLOCKING
    13,  # HOOK_HEXAIBLOCKING
    14,  # HOOK_HEXSHOOTBLOCKING
    15,  # HOOK_HEXSIGHTBLOCKING
    28,  # HOOK_CARTRAVEL
    29,  # HOOK_SETGLOBALVAR
    36,  # HOOK_ONEXPLOSION
    37,  # HOOK_SUBCOMBATDAMAGE
    38,  # HOOK_SETLIGHTING
    39,  # HOOK_SNEAK
    42,  # HOOK_TARGETOBJECT
    44,  # HOOK_ADJUSTPOISON
    46,  # HOOK_ROLLCHECK
    47,  # HOOK_BESTWEAPON
    49,  # HOOK_BUILDSFXWEAPON
}


@dataclass
class DatEntry:
    path: str
    compressed: bool
    real_size: int
    packed_size: int
    offset: int


class DatArchive:
    def __init__(self, path: Path):
        self.path = path
        self.entries: Dict[str, DatEntry] = {}
        self._load_index()

    def _load_index(self) -> None:
        with open(self.path, "rb") as f:
            f.seek(-8, os.SEEK_END)
            tree_size, file_size = struct.unpack("<II", f.read(8))
            f.seek(file_size - tree_size - 8)
            count = struct.unpack("<I", f.read(4))[0]
            for _ in range(count):
                nlen = struct.unpack("<I", f.read(4))[0]
                raw_name = f.read(nlen).decode("ascii", errors="replace").replace("/", "\\")
                comp, real_sz, pack_sz, off = struct.unpack("<BIII", f.read(13))
                self.entries[raw_name.lower()] = DatEntry(
                    path=raw_name,
                    compressed=(comp == 1),
                    real_size=real_sz,
                    packed_size=pack_sz,
                    offset=off,
                )

    def read_file(self, vfs_path_lower: str) -> bytes:
        ent = self.entries[vfs_path_lower]
        with open(self.path, "rb") as f:
            f.seek(ent.offset)
            raw = f.read(ent.packed_size if ent.compressed else ent.real_size)
        if ent.compressed:
            return zlib.decompress(raw)
        return raw


def write_dat2(out_path: Path, files: Dict[str, bytes]) -> None:
    """
    Write a standard Fallout 2 zlib DAT2 archive.
    - Backslash path separators, no leading backslash
    - Entries MUST be sorted strictly ascending by path.lower().encode('ascii')
      because Fallout 2 db.cc uses case-insensitive binary search!
    """
    normalized: List[Tuple[bytes, str, bytes]] = []
    seen_lower: Set[str] = set()
    for rel_path, payload in files.items():
        clean = rel_path.replace("/", "\\").lstrip("\\")
        key = clean.lower()
        if key in seen_lower:
            raise ValueError(f"Duplicate VFS path (case-insensitive): {clean}")
        seen_lower.add(key)
        normalized.append((key.encode("ascii"), clean, payload))

    normalized.sort(key=lambda x: x[0])

    out_path.parent.mkdir(parents=True, exist_ok=True)
    tree_entries = bytearray()
    with open(out_path, "wb") as f:
        for _, clean, payload in normalized:
            offset = f.tell()
            real_sz = len(payload)
            comp_payload = zlib.compress(payload, level=9)
            if len(comp_payload) < real_sz:
                comp_flag = 1
                stored = comp_payload
            else:
                comp_flag = 0
                stored = payload
            f.write(stored)
            name_bytes = clean.encode("ascii")
            tree_entries += struct.pack("<I", len(name_bytes))
            tree_entries += name_bytes
            tree_entries += struct.pack("<BIII", comp_flag, real_sz, len(stored), offset)

        tree_body = struct.pack("<I", len(normalized)) + bytes(tree_entries)
        tree_size = len(tree_body)
        f.write(tree_body)
        total_file_size = f.tell() + 8
        f.write(struct.pack("<II", tree_size, total_file_size))


def verify_dat2_binary_search(dat_path: Path) -> Tuple[bool, str]:
    """
    Self-check mimicking Fallout 2 db.cc:
    1) Verify strictly ascending ASCII case-insensitive sort order
    2) Verify binary search finds every single entry
    3) Verify zlib.decompress & exact byte length on every entry
    """
    with open(dat_path, "rb") as f:
        actual_size = dat_path.stat().st_size
        f.seek(-8, os.SEEK_END)
        tree_size, file_size = struct.unpack("<II", f.read(8))
        if file_size != actual_size:
            return False, f"Footer file_size={file_size} != actual={actual_size}"
        f.seek(file_size - tree_size - 8)
        count = struct.unpack("<I", f.read(4))[0]
        records: List[Tuple[str, int, int, int, int]] = []
        for _ in range(count):
            nlen = struct.unpack("<I", f.read(4))[0]
            name = f.read(nlen).decode("ascii")
            if "/" in name or name.startswith("\\"):
                return False, f"Invalid path separator/leading slash: {name}"
            comp, real_sz, pack_sz, off = struct.unpack("<BIII", f.read(13))
            records.append((name, comp, real_sz, pack_sz, off))

        keys = [r[0].lower().encode("ascii") for r in records]
        for i in range(1, len(keys)):
            if keys[i - 1] >= keys[i]:
                return False, f"Sort order violation at {i}: {keys[i-1]!r} >= {keys[i]!r}"

        for target_idx, (name, comp, real_sz, pack_sz, off) in enumerate(records):
            target = name.lower().encode("ascii")
            lo, hi = 0, len(keys) - 1
            found = -1
            while lo <= hi:
                mid = (lo + hi) // 2
                if keys[mid] == target:
                    found = mid
                    break
                elif keys[mid] < target:
                    lo = mid + 1
                else:
                    hi = mid - 1
            if found != target_idx:
                return False, f"Binary search failed for {name}: got {found}, expected {target_idx}"
            f.seek(off)
            raw = f.read(pack_sz if comp == 1 else real_sz)
            data = zlib.decompress(raw) if comp == 1 else raw
            if len(data) != real_sz:
                return False, f"Size mismatch for {name}: {len(data)} != {real_sz}"
    return True, f"OK: {count} entries strictly sorted & verified via db.cc binary search + zlib"


class VfsLayer:
    def __init__(self, name: str, kind: str, source_path: Path, dat: Optional[DatArchive] = None, folder_files: Optional[Dict[str, Path]] = None):
        self.name = name
        self.kind = kind
        self.source_path = source_path
        self.dat = dat
        self.folder_files = folder_files or {}

    def list_keys(self) -> Set[str]:
        if self.dat:
            return set(self.dat.entries.keys())
        return set(self.folder_files.keys())

    def read_bytes(self, key: str) -> bytes:
        if self.dat:
            return self.dat.read_file(key)
        return self.folder_files[key].read_bytes()

    def orig_path(self, key: str) -> str:
        if self.dat:
            return self.dat.entries[key].path
        return key


def scan_folder_files(base_dir: Path) -> Dict[str, Path]:
    out: Dict[str, Path] = {}
    if not base_dir.exists():
        return out
    for root, _, files in os.walk(base_dir):
        for fn in files:
            p = Path(root) / fn
            rel = str(p.relative_to(base_dir)).replace("/", "\\")
            out[rel.lower()] = p
    return out


def resolve_source_file(rel: str) -> Path:
    if HF162D_DIR != HF162A_DIR:
        p_d = HF162D_DIR / rel
        if p_d.exists():
            return p_d
    return HF162A_DIR / rel


def build_vfs_layers() -> Tuple[List[VfsLayer], List[VfsLayer], Dict[str, object]]:
    layers: List[VfsLayer] = []
    split_dirs = HF162D_DIR != HF162A_DIR

    for base_dat in ["master.dat", "critter.dat", "sfall.dat"]:
        p = resolve_source_file(base_dat)
        if p.exists():
            tag = " [HF162D]" if (split_dirs and p.parent == HF162D_DIR) else ""
            layers.append(VfsLayer(base_dat + tag, "dat", p, dat=DatArchive(p)))

    active_mod_names: List[str] = list(HANDHELD_ACTIVE_MODS)
    disabled_mod_names: List[str] = list(HANDHELD_DISABLED_MODS)

    def make_mod_layer(mod_name: str) -> Optional[VfsLayer]:
        p = resolve_source_file(f"mods/{mod_name}")
        tag = " [HF162D]" if (split_dirs and p == HF162D_DIR / "mods" / mod_name) else ""
        if not p.exists():
            return None
        if p.is_dir():
            return VfsLayer(mod_name + tag, "dir", p, folder_files=scan_folder_files(p))
        return VfsLayer(mod_name + tag, "dat", p, dat=DatArchive(p))

    for m in active_mod_names:
        lyr = make_mod_layer(m)
        if lyr:
            layers.append(lyr)

    disabled_layers: List[VfsLayer] = []
    for m in disabled_mod_names:
        lyr = make_mod_layer(m)
        if lyr:
            disabled_layers.append(lyr)

    loose_map = scan_folder_files(HF162A_DIR / "data")
    if split_dirs:
        loose_d = scan_folder_files(HF162D_DIR / "data")
        loose_map.update(loose_d)
    layers.append(VfsLayer("data/ (loose + HF162D)", "dir", HF162A_DIR / "data", folder_files=loose_map))

    meta = {"active_mods": active_mod_names, "disabled_mods": disabled_mod_names}
    return layers, disabled_layers, meta


@dataclass
class IntAnalysis:
    size: int
    sha256: str
    proc_count: int
    procs: List[str]
    idents: List[str]
    strings: List[str]
    opcodes: List[int]
    sfall_opcodes: Dict[str, int]
    sfall_funcs: List[str]
    hooks_registered: List[Tuple[int, str, str]]
    metarules: List[Tuple[int, Optional[int]]]
    global_vars_read: Set[int]
    global_vars_written: Set[int]
    map_vars_read: Set[int]
    map_vars_written: Set[int]
    msg_refs: List[Tuple[Optional[int], int]]
    tokens_preview: List[str]
    parse_error: Optional[str] = None


def parse_int_bytecode(data: bytes) -> IntAnalysis:
    sha = hashlib.sha256(data).hexdigest()[:16]
    if len(data) < 46:
        return IntAnalysis(len(data), sha, 0, [], [], [], [], {}, [], [], [], set(), set(), set(), set(), [], [], "Too small")
    try:
        proc_count = struct.unpack_from(">I", data, 42)[0]
        ioff = 46 + proc_count * 24
        if ioff + 4 > len(data):
            return IntAnalysis(len(data), sha, proc_count, [], [], [], [], {}, [], [], [], set(), set(), set(), set(), [], [], "Invalid proc_count")
        ilen = struct.unpack_from(">I", data, ioff)[0]
        soff = ioff + 4 + ilen + 4
        if soff + 4 > len(data):
            return IntAnalysis(len(data), sha, proc_count, [], [], [], [], {}, [], [], [], set(), set(), set(), set(), [], [], "Invalid ident_len")
        slen = struct.unpack_from(">I", data, soff)[0]
        code_off = soff + 4 if slen == 0xFFFFFFFF else soff + 4 + slen + 4
        if code_off > len(data):
            return IntAnalysis(len(data), sha, proc_count, [], [], [], [], {}, [], [], [], set(), set(), set(), set(), [], [], "Invalid str_len")

        procs: List[str] = []
        for i in range(proc_count):
            noff = struct.unpack_from(">I", data, 46 + i * 24)[0]
            if ioff + noff < soff - 4:
                end = data.find(b"\x00", ioff + noff, soff - 4)
                nm = data[ioff + noff : end].decode("ascii", errors="replace") if end != -1 else f"proc_{i}"
            else:
                nm = f"proc_{i}"
            procs.append(nm)

        idents: List[str] = []
        ip = ioff + 4
        iend = ioff + 4 + ilen
        while ip + 2 <= iend:
            elen = struct.unpack_from(">H", data, ip)[0]
            ip += 2
            if elen == 0 or ip + elen > iend:
                break
            idents.append(data[ip : ip + elen].rstrip(b"\x00").decode("ascii", errors="replace"))
            ip += elen

        strings: List[str] = []
        if slen != 0xFFFFFFFF:
            sp = soff + 4
            send = soff + 4 + slen
            while sp + 2 <= send:
                elen = struct.unpack_from(">H", data, sp)[0]
                sp += 2
                if elen == 0 or sp + elen > send:
                    break
                strings.append(data[sp : sp + elen].rstrip(b"\x00").decode("gb18030", errors="replace"))
                sp += elen

        def read_str_at(idx: int) -> str:
            if slen != 0xFFFFFFFF and 0 <= soff + idx < soff + 4 + slen:
                end = data.find(b"\x00", soff + idx, soff + 4 + slen)
                if end != -1:
                    return data[soff + idx : end].decode("gb18030", errors="replace")
            if 0 <= ioff + idx < ioff + 4 + ilen:
                end = data.find(b"\x00", ioff + idx, ioff + 4 + ilen)
                if end != -1:
                    return data[ioff + idx : end].decode("ascii", errors="replace")
            return f"<str:{idx}>"

        stack: List[Tuple[str, object]] = []
        opcodes: List[int] = []
        sfall_opcodes: Dict[str, int] = defaultdict(int)
        sfall_funcs: List[str] = []
        hooks_registered: List[Tuple[int, str, str]] = []
        metarules: List[Tuple[int, Optional[int]]] = []
        g_read: Set[int] = set()
        g_write: Set[int] = set()
        m_read: Set[int] = set()
        m_write: Set[int] = set()
        msg_refs: List[Tuple[Optional[int], int]] = []
        tokens_preview: List[str] = []

        pos = code_off
        while pos + 2 <= len(data):
            op = struct.unpack_from(">H", data, pos)[0]
            pos += 2
            opcodes.append(op)
            if op in (0xC001, 0xA001):
                if pos + 4 > len(data):
                    break
                val = struct.unpack_from(">i", data, pos)[0]
                pos += 4
                stack.append(("int", val))
                if len(tokens_preview) < 120:
                    tokens_preview.append(f"{op:04x}({val})")
            elif op == 0x9001:
                if pos + 4 > len(data):
                    break
                val = struct.unpack_from(">I", data, pos)[0]
                pos += 4
                s = read_str_at(val)
                stack.append(("str", s))
                if len(tokens_preview) < 120:
                    tokens_preview.append(f"str({s!r})")
            else:
                if len(tokens_preview) < 120:
                    nm = SFALL_OPCODES.get(op, f"{op:04x}")
                    tokens_preview.append(nm)

                if op == 0x80C5:  # global_var(idx)
                    if stack and stack[-1][0] == "int":
                        g_read.add(int(stack[-1][1]))
                    stack = stack[:-1] + [("unk", None)]
                elif op == 0x80C6:  # set_global_var(idx, val)
                    if len(stack) >= 2 and stack[-2][0] == "int":
                        g_write.add(int(stack[-2][1]))
                    stack = stack[:-2]
                elif op == 0x80C3:  # map_var(idx)
                    if stack and stack[-1][0] == "int":
                        m_read.add(int(stack[-1][1]))
                    stack = stack[:-1] + [("unk", None)]
                elif op == 0x80C4:  # set_map_var(idx, val)
                    if len(stack) >= 2 and stack[-2][0] == "int":
                        m_write.add(int(stack[-2][1]))
                    stack = stack[:-2]
                elif op == 0x80FC:  # message_str(list_num, msg_num)
                    if len(stack) >= 2 and stack[-1][0] == "int" and stack[-2][0] == "int":
                        sid = int(stack[-2][1])
                        mid = int(stack[-1][1])
                        msg_refs.append((sid, mid))
                    stack = stack[:-2] + [("unk", None)]
                elif op == 0x811E:  # gsay_reply(list_num, msg)
                    if len(stack) >= 2 and stack[-1][0] == "int" and stack[-2][0] == "int":
                        msg_refs.append((int(stack[-2][1]), int(stack[-1][1])))
                    stack = stack[:-2]
                elif op == 0x811F:  # gsay_option(list_num, msg, proc, reaction)
                    if len(stack) >= 4 and stack[-3][0] == "int" and stack[-4][0] == "int":
                        msg_refs.append((int(stack[-4][1]), int(stack[-3][1])))
                    stack = stack[:-4]
                elif op == 0x8120:  # gsay_message(list_num, msg, reaction)
                    if len(stack) >= 3 and stack[-2][0] == "int" and stack[-3][0] == "int":
                        msg_refs.append((int(stack[-3][1]), int(stack[-2][1])))
                    stack = stack[:-3]
                elif op == 0x8121:  # giq_option(iq, list_num, msg, proc, reaction)
                    if len(stack) >= 5 and stack[-3][0] == "int" and stack[-4][0] == "int":
                        msg_refs.append((int(stack[-4][1]), int(stack[-3][1])))
                    stack = stack[:-5]
                elif op in (0x810B, 0x80E1):
                    arg0 = None
                    if op == 0x810B and len(stack) >= 2 and stack[-2][0] == "int":
                        arg0 = int(stack[-2][1])
                    elif op == 0x80E1 and len(stack) >= 4 and stack[-4][0] == "int":
                        arg0 = int(stack[-4][1])
                    metarules.append((op, arg0))
                    stack.append(("unk", None))
                elif op >= 0x8156:
                    op_name = SFALL_OPCODES.get(op, f"sfall_0x{op:04x}")
                    sfall_opcodes[op_name] += 1
                    if op_name.startswith("sfall_func"):
                        argc = int(op_name[-1])
                        found_fn = None
                        for item_kind, item_val in reversed(stack[-(argc + 2):]):
                            if item_kind == "str" and item_val and not str(item_val).startswith("<"):
                                found_fn = str(item_val)
                                break
                        if found_fn:
                            sfall_funcs.append(found_fn)
                    elif op_name in ("register_hook", "register_hook_proc", "register_hook_proc_spec"):
                        hid = None
                        if op_name == "register_hook" and stack and stack[-1][0] == "int":
                            hid = int(stack[-1][1])
                        elif len(stack) >= 2 and stack[-2][0] == "int":
                            hid = int(stack[-2][1])
                        elif stack and stack[-1][0] == "int":
                            hid = int(stack[-1][1])
                        if hid is not None:
                            hooks_registered.append((hid, HOOK_NAMES.get(hid, f"HOOK_{hid}"), op_name))
                    stack.append(("unk", None))
                elif op in (0x8004, 0x8005, 0x8013, 0x8015, 0x802B, 0x802F, 0x8030, 0x8031):
                    stack.clear()
                else:
                    if len(stack) > 64:
                        stack = stack[-32:]

        return IntAnalysis(
            size=len(data),
            sha256=sha,
            proc_count=proc_count,
            procs=procs,
            idents=idents,
            strings=strings,
            opcodes=opcodes,
            sfall_opcodes=dict(sfall_opcodes),
            sfall_funcs=sfall_funcs,
            hooks_registered=hooks_registered,
            metarules=metarules,
            global_vars_read=g_read,
            global_vars_written=g_write,
            map_vars_read=m_read,
            map_vars_written=m_write,
            msg_refs=msg_refs,
            tokens_preview=tokens_preview,
        )
    except Exception as exc:
        return IntAnalysis(len(data), sha, 0, [], [], [], [], {}, [], [], [], set(), set(), set(), set(), [], [], repr(exc))


def parse_gam(data: bytes) -> Dict[str, object]:
    text = data.decode("gb18030", errors="replace")
    vars_list: List[Tuple[int, str, str]] = []
    name = ""
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith("//") or s.startswith(";"):
            continue
        if s.startswith("GAME_GLOBAL_VARS:") or s.startswith("MAP_GLOBAL_VARS:"):
            name = s
            continue
        m = re.match(r"^([A-Za-z0-9_]+)\s*:=\s*(-?\d+)\s*;\s*(?://(.*))?$", s)
        if m:
            vars_list.append((int(m.group(2)), m.group(1), (m.group(3) or "").strip()))
    return {"header": name, "count": len(vars_list), "vars": vars_list}


def detect_encoding_and_decode(raw: bytes) -> Tuple[str, str, List[str]]:
    issues: List[str] = []
    if raw.startswith(b"\xef\xbb\xbf"):
        issues.append("UTF8_BOM")
        try:
            return "utf-8-sig", raw.decode("utf-8-sig"), issues
        except UnicodeDecodeError:
            pass
    if raw.startswith((b"\xff\xfe", b"\xfe\xff")):
        issues.append("UTF16_BOM")
        return "utf-16", raw.decode("utf-16", errors="replace"), issues

    try:
        return "ascii", raw.decode("ascii"), issues
    except UnicodeDecodeError:
        pass

    utf8_ok = False
    gbk_ok = False
    try:
        u_txt = raw.decode("utf-8")
        utf8_ok = True
    except UnicodeDecodeError:
        u_txt = ""
    try:
        g_txt = raw.decode("gbk")
        gbk_ok = True
    except UnicodeDecodeError:
        g_txt = ""

    def cjk_score(s: str) -> int:
        score = 0
        for ch in s:
            o = ord(ch)
            if 0x4E00 <= o <= 0x9FA5:
                score += 2
            elif ch in "，。！？；：“”‘’（）【】《》、…—":
                score += 2
            elif o > 0x7F:
                score -= 1
        return score

    if utf8_ok and not gbk_ok:
        issues.append("UTF8_NON_GBK")
        return "utf-8", u_txt, issues
    if gbk_ok and not utf8_ok:
        if "锘" in g_txt or "锛" in g_txt or "鍙" in g_txt or "銆" in g_txt:
            issues.append("POSSIBLE_UTF8_AS_GBK_MOJIBAKE")
        return "gbk", g_txt, issues
    if utf8_ok and gbk_ok:
        if cjk_score(u_txt) > cjk_score(g_txt) + 5:
            issues.append("UTF8_DETECTED_INSTEAD_OF_GBK")
            return "utf-8", u_txt, issues
        return "gbk", g_txt, issues

    dec = raw.decode("gb18030", errors="replace")
    if "\ufffd" in dec:
        issues.append(f"DECODE_ERRORS({dec.count(chr(0xfffd))})")
    return "gb18030-mixed", dec, issues


def parse_msg_file(text: str) -> Tuple[Dict[int, Tuple[str, str]], List[str]]:
    errors: List[str] = []
    entries: Dict[int, Tuple[str, str]] = {}
    i = 0
    n = len(text)
    fields: List[Tuple[int, str]] = []
    line_no = 1
    while i < n:
        ch = text[i]
        if ch == "\n":
            line_no += 1
            i += 1
            continue
        if ch in " \t\r":
            i += 1
            continue
        if ch == "#":
            nl = text.find("\n", i)
            i = n if nl == -1 else nl
            continue
        if ch == "{":
            start_line = line_no
            j = text.find("}", i + 1)
            if j == -1:
                errors.append(f"L{start_line}: Unclosed '{{'")
                break
            inner = text[i + 1 : j]
            if "{" in inner:
                errors.append(f"L{start_line}: Nested '{{' inside brace: {inner[:40]!r}")
            line_no += inner.count("\n")
            fields.append((start_line, inner))
            i = j + 1
            continue
        nl = text.find("\n", i)
        chunk = text[i : (n if nl == -1 else nl)].strip()
        if chunk:
            errors.append(f"L{line_no}: Stray text outside braces: {chunk[:50]!r}")
        i = n if nl == -1 else nl

    if len(fields) % 3 != 0:
        errors.append(f"Brace count not multiple of 3: {len(fields)} fields (last at L{fields[-1][0] if fields else 0})")

    for k in range(0, len(fields) - 2, 3):
        l1, fid_s = fields[k]
        _, audio_s = fields[k + 1]
        _, msg_s = fields[k + 2]
        fid_clean = fid_s.strip()
        try:
            fid = int(fid_clean)
        except ValueError:
            errors.append(f"L{l1}: Non-integer msg ID {fid_s!r}")
            continue
        if fid in entries:
            errors.append(f"L{l1}: Duplicate msg ID {fid}")
        entries[fid] = (audio_s.strip(), msg_s)
        if "。]" in msg_s or "]。" in msg_s:
            errors.append(f"L{l1} ID={fid}: Leftover '。]' or ']。'")
    return entries, errors


def build_speech_index(layers: List[VfsLayer]) -> Tuple[Set[str], Dict[str, str]]:
    speech_map: Dict[str, str] = {}
    if HF162A_LIST.exists():
        for line in HF162A_LIST.read_text(encoding="utf-8-sig", errors="replace").splitlines():
            if line.startswith("Fallout 2/data/sound/Speech/") and not line.endswith("/"):
                rel = line[len("Fallout 2/data/"):].replace("/", "\\")
                speech_map[rel.lower()] = rel
    for lyr in layers:
        for k in lyr.list_keys():
            if k.startswith("sound\\speech\\"):
                speech_map[k] = lyr.orig_path(k)
    return set(speech_map.keys()), speech_map


def run_audit() -> dict:
    layers, disabled_layers, meta = build_vfs_layers()
    vfs_winners: Dict[str, Tuple[int, VfsLayer]] = {}
    vfs_history: Dict[str, List[Tuple[int, VfsLayer]]] = defaultdict(list)
    for idx, lyr in enumerate(layers):
        for k in lyr.list_keys():
            vfs_history[k].append((idx, lyr))
            vfs_winners[k] = (idx, lyr)

    report: Dict[str, object] = {
        "layers": [{"idx": i, "name": l.name, "kind": l.kind, "files": len(l.list_keys())} for i, l in enumerate(layers)],
        "disabled_layers": [{"name": l.name, "files": len(l.list_keys())} for l in disabled_layers],
    }

    # AUD-01: Script (.int) override conflicts
    int_keys = sorted(k for k in vfs_winners if k.startswith("scripts\\") and k.endswith(".int"))
    aud01_overrides = []
    parsed_winners: Dict[str, Tuple[VfsLayer, IntAnalysis]] = {}

    for k in int_keys:
        _, win_lyr = vfs_winners[k]
        win_bytes = win_lyr.read_bytes(k)
        win_parsed = parse_int_bytecode(win_bytes)
        parsed_winners[k] = (win_lyr, win_parsed)

        hist = vfs_history[k]
        if len(hist) > 1:
            _, prev_lyr = hist[-2]
            prev_bytes = prev_lyr.read_bytes(k)
            if win_bytes != prev_bytes:
                prev_parsed = parse_int_bytecode(prev_bytes)
                procs_added = sorted(set(win_parsed.procs) - set(prev_parsed.procs))
                procs_removed = sorted(set(prev_parsed.procs) - set(win_parsed.procs))
                strs_added = sorted(set(win_parsed.strings) - set(prev_parsed.strings))
                strs_removed = sorted(set(prev_parsed.strings) - set(win_parsed.strings))
                sfall_added = sorted(set(win_parsed.sfall_opcodes) - set(prev_parsed.sfall_opcodes))
                gvars_added = sorted((win_parsed.global_vars_read | win_parsed.global_vars_written) - (prev_parsed.global_vars_read | prev_parsed.global_vars_written))
                aud01_overrides.append({
                    "script": k,
                    "stack": [l.name for _, l in hist],
                    "winner": win_lyr.name,
                    "overridden": prev_lyr.name,
                    "win_size": win_parsed.size,
                    "prev_size": prev_parsed.size,
                    "win_procs": win_parsed.proc_count,
                    "prev_procs": prev_parsed.proc_count,
                    "procs_added": procs_added[:20],
                    "procs_removed": procs_removed[:20],
                    "strs_added_count": len(strs_added),
                    "strs_added_sample": [s for s in strs_added if s][:15],
                    "strs_removed_count": len(strs_removed),
                    "strs_removed_sample": [s for s in strs_removed if s][:15],
                    "sfall_ops_added": sfall_added,
                    "gvars_added": gvars_added,
                })

    report["AUD-01"] = {
        "total_winning_int": len(int_keys),
        "total_overridden_int": sum(1 for k in int_keys if len(vfs_history[k]) > 1),
        "non_identical_overrides": len(aud01_overrides),
        "overrides": aud01_overrides,
    }

    # AUD-02: GVAR / MVAR & VAULT13.GAM alignment
    gam_layers = []
    if "data\\vault13.gam" in vfs_history:
        for _, lyr in vfs_history["data\\vault13.gam"]:
            g = parse_gam(lyr.read_bytes("data\\vault13.gam"))
            gam_layers.append({"layer": lyr.name, "header": g["header"], "count": g["count"], "vars": g["vars"]})
    win_gam_count = gam_layers[-1]["count"] if gam_layers else 0

    gvar_users: Dict[int, List[str]] = defaultdict(list)
    oob_gvars = []
    for k, (lyr, pa) in parsed_winners.items():
        used = pa.global_vars_read | pa.global_vars_written
        for gv in used:
            gvar_users[gv].append(f"{k} ({lyr.name})")
            if gv < 0 or gv >= win_gam_count:
                oob_gvars.append({"script": k, "layer": lyr.name, "gvar": gv, "max_vault13": win_gam_count})

    map_gam_keys = sorted(k for k in vfs_winners if k.startswith("maps\\") and k.endswith(".gam"))
    mvar_conflicts = []
    for mk in map_gam_keys:
        _, lyr = vfs_winners[mk]
        mg = parse_gam(lyr.read_bytes(mk))
        if len(vfs_history[mk]) > 1:
            base_mg = parse_gam(vfs_history[mk][0][1].read_bytes(mk))
            if mg["count"] != base_mg["count"]:
                mvar_conflicts.append({
                    "map_gam": mk,
                    "layers": [l.name for _, l in vfs_history[mk]],
                    "base_count": base_mg["count"],
                    "winner_count": mg["count"],
                })

    report["AUD-02"] = {
        "vault13_gam_layers": [{"layer": x["layer"], "count": x["count"]} for x in gam_layers],
        "winning_gvar_count": win_gam_count,
        "oob_gvar_refs": oob_gvars,
        "map_gam_count": len(map_gam_keys),
        "mvar_count_changes_across_mods": mvar_conflicts,
    }

    # AUD-03: .msg syntax, leftover 。]/]。, encoding (GBK vs UTF-8), script refs
    msg_keys = sorted(k for k in vfs_winners if k.endswith(".msg"))
    msg_issues = []
    encoding_summary = defaultdict(int)
    parsed_msgs: Dict[str, Dict[int, Tuple[str, str]]] = {}

    for k in msg_keys:
        _, lyr = vfs_winners[k]
        raw = lyr.read_bytes(k)
        enc, txt, enc_issues = detect_encoding_and_decode(raw)
        encoding_summary[enc] += 1
        entries, m_errs = parse_msg_file(txt)
        parsed_msgs[k] = entries
        if enc_issues or m_errs:
            msg_issues.append({
                "path": k,
                "orig_path": lyr.orig_path(k),
                "layer": lyr.name,
                "encoding": enc,
                "enc_issues": enc_issues,
                "msg_errors_count": len(m_errs),
                "msg_errors_sample": m_errs[:15],
            })

    scripts_lst_key = "scripts\\scripts.lst"
    script_idx_to_name: Dict[int, str] = {}
    if scripts_lst_key in vfs_winners:
        _, s_lyr = vfs_winners[scripts_lst_key]
        sl_txt = s_lyr.read_bytes(scripts_lst_key).decode("ascii", errors="replace")
        for idx, line in enumerate(sl_txt.splitlines(), start=1):
            nm = line.split(";")[0].strip().split()[0] if line.split(";")[0].strip() else ""
            if nm.lower().endswith(".int"):
                script_idx_to_name[idx] = nm[:-4].lower()

    active_stems: Set[str] = set(script_idx_to_name.values())
    missing_chs_only_refs = []
    missing_both_refs = []
    for k, (lyr, pa) in parsed_winners.items():
        if not pa.msg_refs:
            continue
        stem = Path(k).stem.lower()
        if stem not in active_stems and not stem.startswith("gl_"):
            continue
        for sid, mid in pa.msg_refs:
            if mid <= 0 or mid >= 100000:
                continue
            target_base = stem if sid == -1 else script_idx_to_name.get(sid)
            if not target_base:
                continue
            chs_key = f"text\\chs\\dialog\\{target_base}.msg"
            eng_key = f"text\\english\\dialog\\{target_base}.msg"
            in_chs = chs_key in parsed_msgs and mid in parsed_msgs[chs_key]
            in_eng = eng_key in parsed_msgs and mid in parsed_msgs[eng_key]
            if not in_chs and in_eng:
                missing_chs_only_refs.append({
                    "script": k,
                    "layer": lyr.name,
                    "target_msg": target_base + ".msg",
                    "script_id": sid,
                    "msg_id": mid,
                })
            elif not in_chs and not in_eng:
                missing_both_refs.append({
                    "script": k,
                    "layer": lyr.name,
                    "target_msg": target_base + ".msg",
                    "script_id": sid,
                    "msg_id": mid,
                })

    chs_missing_ids = []
    for k in sorted(parsed_msgs):
        if k.startswith("text\\chs\\"):
            eng_k = "text\\english\\" + k[len("text\\chs\\"):]
            if eng_k in parsed_msgs:
                missing = sorted(set(parsed_msgs[eng_k].keys()) - set(parsed_msgs[k].keys()))
                if missing:
                    chs_missing_ids.append({
                        "file": k,
                        "layer": vfs_winners[k][1].name,
                        "missing_count": len(missing),
                        "missing_sample": missing[:20],
                    })

    report["AUD-03"] = {
        "total_winning_msg": len(msg_keys),
        "encoding_summary": dict(encoding_summary),
        "files_with_issues_count": len(msg_issues),
        "files_with_issues": msg_issues,
        "chs_missing_english_ids_count": len(chs_missing_ids),
        "chs_missing_english_ids_top": sorted(chs_missing_ids, key=lambda x: -x["missing_count"])[:30],
        "script_missing_chs_only_refs_count": len(missing_chs_only_refs),
        "script_missing_chs_only_refs": missing_chs_only_refs,
        "script_missing_msg_refs_count": len(missing_both_refs),
        "script_missing_msg_refs_sample": missing_both_refs[:50],
    }

    # AUD-04: Audio key links in .msg vs sound/Speech/
    speech_lower, speech_orig = build_speech_index(layers)
    speech_no_ext: Dict[str, List[str]] = defaultdict(list)
    for sp in speech_lower:
        sub = sp[len("sound\\speech\\"):]
        stem = sub.rsplit(".", 1)[0]
        speech_no_ext[stem].append(sp)

    audio_total = 0
    audio_missing = []
    audio_case_diffs = []
    for k in sorted(parsed_msgs):
        if not k.startswith("text\\chs\\dialog\\") and not k.startswith("text\\english\\dialog\\"):
            continue
        if k.startswith("text\\english\\dialog\\"):
            chs_equiv = "text\\chs\\dialog\\" + k[len("text\\english\\dialog\\"):]
            if chs_equiv in parsed_msgs:
                continue
        speaker_hint = Path(k).stem.lower()
        for mid, (aud, _) in parsed_msgs[k].items():
            if not aud:
                continue
            audio_total += 1
            aud_norm = aud.replace("/", "\\").lower()
            candidates = []
            if "\\" in aud_norm:
                base = aud_norm.rsplit(".", 1)[0] if "." in aud_norm else aud_norm
                candidates.append(base)
            else:
                base = aud_norm.rsplit(".", 1)[0] if "." in aud_norm else aud_norm
                candidates.append(f"{speaker_hint}\\{base}")
                for sp_stem in speech_no_ext:
                    if sp_stem.endswith("\\" + base):
                        candidates.append(sp_stem)
            matched_paths = []
            for c in candidates:
                if c in speech_no_ext:
                    matched_paths.extend(speech_no_ext[c])
            if not matched_paths:
                audio_missing.append({"msg": k, "layer": vfs_winners[k][1].name, "id": mid, "audio": aud})
            else:
                has_acm = any(mp.endswith((".acm", ".wav", ".ogg")) for mp in matched_paths)
                if not has_acm:
                    audio_missing.append({"msg": k, "layer": vfs_winners[k][1].name, "id": mid, "audio": aud, "note": "only .txt/.lip, no .acm"})
                else:
                    origs = [speech_orig[mp] for mp in matched_paths]
                    if all(aud not in o for o in origs):
                        audio_case_diffs.append({"msg": k, "id": mid, "audio": aud, "actual": origs[0]})

    report["AUD-04"] = {
        "speech_files_indexed": len(speech_lower),
        "audio_refs_checked": audio_total,
        "missing_audio_count": len(audio_missing),
        "missing_audio_sample": audio_missing[:60],
        "case_mismatch_count": len(audio_case_diffs),
        "case_mismatch_sample": audio_case_diffs[:40],
    }

    # AUD-05: npcarmor.ini FID / art/critters / proto/critters existence
    critters_lst: List[str] = []
    if "art\\critters\\critters.lst" in vfs_winners:
        _, cl_lyr = vfs_winners["art\\critters\\critters.lst"]
        critters_lst = [ln.strip().split(",")[0].strip() for ln in cl_lyr.read_bytes("art\\critters\\critters.lst").decode("ascii", "replace").splitlines()]

    critter_art_prefixes: Set[str] = set()
    for k in vfs_winners:
        if k.startswith("art\\critters\\") and k.endswith((".frm", ".fr0", ".fr1", ".fr2", ".fr3", ".fr4", ".fr5")):
            fn = Path(k).stem.lower()
            if len(fn) >= 6:
                critter_art_prefixes.add(fn[:-2])
                critter_art_prefixes.add(fn[:-1])

    npcarmor_path = resolve_source_file("mods/npcarmor.ini")
    npcarmor_checks = []
    if npcarmor_path.exists():
        sec = None
        sections: Dict[str, Dict[str, str]] = {}
        for ln in npcarmor_path.read_text(encoding="gb18030", errors="replace").splitlines():
            s = ln.split(";")[0].strip()
            if not s:
                continue
            if s.startswith("[") and s.endswith("]"):
                sec = s[1:-1].strip()
                sections[sec] = {}
            elif "=" in s and sec is not None:
                kk, vv = s.split("=", 1)
                sections[sec][kk.strip()] = vv.strip()

        for sec, kv in sections.items():
            if sec in ("ArmorTypes", "Default"):
                continue
            pid_s = kv.get("PID", "")
            pid_ok = False
            pro_key = ""
            if pid_s.isdigit():
                pid_num = int(pid_s) & 0xFFFFFF
                pro_key = f"proto\\critters\\{pid_num:08d}.pro"
                pid_ok = pro_key in vfs_winners
            fid_checks = []
            for ak, av in kv.items():
                if ak in ("PID", "WeaponAnims"):
                    continue
                if av.isdigit():
                    fid_idx = int(av) & 0x0FFF
                    art_name = critters_lst[fid_idx].lower() if 0 <= fid_idx < len(critters_lst) else None
                    frm_found = False
                    if art_name:
                        for suf in ("aa.frm", "ab.frm", "ba.frm", "aa.fr0", "ba.fr0", "fa.frm", "ma.frm"):
                            if f"art\\critters\\{art_name}{suf}" in vfs_winners:
                                frm_found = True
                                break
                        if not frm_found:
                            # check any FRM starting with art_name and single animation char
                            frm_found = any(k.startswith(f"art\\critters\\{art_name}") and k.endswith((".frm", ".fr0")) for k in vfs_winners)
                    fid_checks.append({
                        "armor": ak,
                        "fid": int(av),
                        "idx": fid_idx,
                        "art_name": art_name,
                        "frm_exists": frm_found,
                    })
            npcarmor_checks.append({
                "section": sec,
                "pid": pid_s,
                "pro_key": pro_key,
                "pid_exists": pid_ok,
                "missing_fids": [f for f in fid_checks if not f["frm_exists"]],
                "total_fids": len(fid_checks),
            })

    report["AUD-05"] = {
        "critters_lst_count": len(critters_lst),
        "npc_entries": npcarmor_checks,
    }

    # AUD-06: Sfall extended opcodes & hooks compatibility
    sfall_op_usage: Dict[str, List[str]] = defaultdict(list)
    sfall_func_usage: Dict[str, List[str]] = defaultdict(list)
    hook_usage: List[dict] = []
    p0_risks: List[dict] = []

    for k, (lyr, pa) in parsed_winners.items():
        for op_nm, cnt in pa.sfall_opcodes.items():
            sfall_op_usage[op_nm].append(f"{k} ({lyr.name})")
            if op_nm in CE_UNSUPPORTED_OPCODES:
                p0_risks.append({"script": k, "layer": lyr.name, "kind": "opcode", "name": op_nm, "count": cnt})
        for fn in set(pa.sfall_funcs):
            sfall_func_usage[fn].append(f"{k} ({lyr.name})")
            if fn in CE_UNSUPPORTED_OPCODES:
                p0_risks.append({"script": k, "layer": lyr.name, "kind": "sfall_func", "name": fn, "count": pa.sfall_funcs.count(fn)})
        for hid, hname, mode in pa.hooks_registered:
            unsupported = hid in CE_UNSUPPORTED_HOOKS
            hook_usage.append({"script": k, "layer": lyr.name, "hook_id": hid, "hook_name": hname, "mode": mode, "ce_unsupported": unsupported})
            if unsupported:
                p0_risks.append({"script": k, "layer": lyr.name, "kind": "hook", "name": f"{hname} ({hid})", "count": 1})

    report["AUD-06"] = {
        "unique_sfall_opcodes": {k: len(v) for k, v in sorted(sfall_op_usage.items())},
        "unique_sfall_funcs": {k: len(v) for k, v in sorted(sfall_func_usage.items())},
        "hooks_registered": hook_usage,
        "p0_compat_risks": p0_risks,
    }

    # AUD-07: All .ini / .cfg files
    ini_files: List[Tuple[str, Path]] = []
    ini_roots = [(HF162A_DIR, "HF162D")] if HF162D_DIR == HF162A_DIR else [(HF162A_DIR, "HF162A"), (HF162D_DIR, "HF162D")]
    for base_root, tag in ini_roots:
        for sub in ["", "mods", "mods/sfall", "translations"]:
            d = base_root / sub if sub else base_root
            if d.exists():
                for p in d.iterdir():
                    if p.is_file() and p.suffix.lower() in (".ini", ".cfg"):
                        ini_files.append((f"{tag}/" + (f"{sub}/" if sub else "") + p.name, p))
        if (base_root / "mods" / "InventoryFilter.dat").is_dir():
            for p in (base_root / "mods" / "InventoryFilter.dat").glob("*.ini"):
                ini_files.append((f"{tag}/mods/InventoryFilter.dat/{p.name}", p))

    ini_audit = []
    for label, p in sorted(ini_files):
        raw = p.read_bytes()
        enc, txt, enc_issues = detect_encoding_and_decode(raw)
        syntax_issues = []
        sections_seen: Dict[str, int] = defaultdict(int)
        for ln_no, line in enumerate(txt.splitlines(), start=1):
            s = line.strip()
            if not s or s.startswith(";") or s.startswith("#"):
                continue
            # Match engine/src/config.cc: strip inline ';' / '#' comments before section/key checks.
            code = s.split(";", 1)[0].split("#", 1)[0].strip()
            if not code:
                continue
            if code.startswith("["):
                if not code.endswith("]"):
                    syntax_issues.append(f"L{ln_no}: Malformed section header: {s!r}")
                else:
                    if code.count("[") > 1 or code.count("]") > 1:
                        syntax_issues.append(f"L{ln_no}: Multiple brackets in section header: {s!r}")
                    sections_seen[code[1:-1].strip()] += 1
            elif "=" not in code:
                syntax_issues.append(f"L{ln_no}: Non-comment line without '=': {s[:60]!r}")
        dup_secs = [k for k, c in sections_seen.items() if c > 1]
        if dup_secs:
            syntax_issues.append(f"Duplicate sections: {dup_secs}")
        ini_audit.append({"file": label, "size": len(raw), "encoding": enc, "enc_issues": enc_issues, "syntax_issues": syntax_issues})

    report["AUD-07"] = {"total_ini_cfg": len(ini_audit), "files": ini_audit}

    # AUD-08: maps.txt & elevators.ini
    maps_txt_audit = []
    if "data\\maps.txt" in vfs_history:
        for _, lyr in vfs_history["data\\maps.txt"]:
            raw = lyr.read_bytes("data\\maps.txt")
            enc, txt, e_iss = detect_encoding_and_decode(raw)
            map_ids: Dict[int, str] = {}
            missing_maps = []
            dup_ids = []
            for line in txt.splitlines():
                s = line.strip()
                m_sec = re.match(r"^\[Map\s+(\d+)\]$", s, re.IGNORECASE)
                if m_sec:
                    cur_mid = int(m_sec.group(1))
                    if cur_mid in map_ids:
                        dup_ids.append(cur_mid)
                    map_ids[cur_mid] = ""
                elif s.lower().startswith("lookup_name=") and map_ids:
                    last_id = list(map_ids.keys())[-1]
                    map_ids[last_id] = s.split("=", 1)[1].strip()
                elif s.lower().startswith("map_name=") and map_ids:
                    mname = s.split("=", 1)[1].strip().lower()
                    if not mname.endswith(".map"):
                        mname += ".map"
                    if f"maps\\{mname}" not in vfs_winners:
                        missing_maps.append(mname)
            maps_txt_audit.append({
                "layer": lyr.name,
                "encoding": enc,
                "enc_issues": e_iss,
                "map_count": len(map_ids),
                "dup_ids": dup_ids,
                "missing_map_files": missing_maps,
                "max_map_id": max(map_ids) if map_ids else -1,
            })

    elev_path = resolve_source_file("mods/elevators.ini")
    elev_issues = []
    win_max_map_id = maps_txt_audit[-1]["max_map_id"] if maps_txt_audit else 999
    if elev_path.exists():
        raw = elev_path.read_bytes()
        enc, txt, e_iss = detect_encoding_and_decode(raw)
        if e_iss:
            elev_issues.append(f"Encoding: {e_iss}")
        cur_sec = ""
        for line in txt.splitlines():
            s = line.split(";")[0].strip()
            if not s:
                continue
            if s.startswith("[") and s.endswith("]"):
                cur_sec = s[1:-1].strip()
            elif "=" in s:
                kk, vv = s.split("=", 1)
                kk, vv = kk.strip(), vv.strip()
                if kk.startswith("ID") and vv.isdigit():
                    mid = int(vv)
                    if mid > win_max_map_id:
                        elev_issues.append(f"Section [{cur_sec}] {kk}={mid} > max map_id {win_max_map_id}")

    report["AUD-08"] = {"maps_txt_layers": maps_txt_audit, "elevators_ini_issues": elev_issues}
    return report


def encode_gbk_safe(text: str, source_label: str = "") -> bytes:
    """Encode text as pure GBK without BOM, normalizing non-GBK punctuation/rare chars safely."""
    repl = {
        "\u2014": "—",
        "\u2026": "…",
        "\u00a0": " ",
        "\u2022": "·",
        "\u2212": "-",
        "\ufeff": "",
        "\x1a": "",
    }
    for k, v in repl.items():
        text = text.replace(k, v)
    out_chars = []
    replaced: List[str] = []
    for ch in text:
        try:
            ch.encode("gbk")
            out_chars.append(ch)
        except UnicodeEncodeError:
            replaced.append(ch)
            out_chars.append("?")
    if replaced:
        sample = ", ".join(f"{c!r}(U+{ord(c):04X})" for c in dict.fromkeys(replaced))
        label = source_label or "text"
        print(
            f"[WARN] encode_gbk_safe({label}): replaced {len(replaced)} non-GBK char(s) with '?': {sample}",
            file=sys.stderr,
        )
    return "".join(out_chars).encode("gbk")


def normalize_ini_crlf(text: str) -> str:
    """Normalize INI line endings to CRLF and ensure a trailing CRLF newline."""
    norm = text.replace("\r\n", "\n").replace("\r", "\n")
    if norm and not norm.endswith("\n"):
        norm += "\n"
    return norm.replace("\n", "\r\n")


def clean_msg_text(txt: str, path_lower: str, extra_append_entries: Optional[Dict[int, Tuple[str, str]]] = None) -> Tuple[str, List[str]]:
    """
    Clean a Fallout 2 .msg file:
    1) Remove DOS EOF \x1a
    2) Fix un-commented multi-line `#...{...` comment continuations
    3) Prefix `#` on stray `//` comments outside braces
    4) Fix leftover `。]` and `]。` -> `]`
    5) Fix specific broken lines (cmrhea.msg L191, cmangel.msg empty dup 338-341, epac10.msg dup 322, combatai.msg dup IDs)
    6) Append missing merged entries if provided
    """
    actions: List[str] = []
    if "\x1a" in txt:
        txt = txt.replace("\x1a", "")
        actions.append("Stripped DOS EOF '\\x1a'")
    lines = txt.splitlines()
    out_lines: List[str] = []

    in_comment_brace = False
    for idx, line in enumerate(lines, start=1):
        s = line.strip()
        if in_comment_brace:
            if not s.startswith("#"):
                line = "# " + line
                actions.append(f"L{idx}: prefixed '#' on multi-line comment continuation")
            if "}" in s:
                in_comment_brace = False
            out_lines.append(line)
            continue

        if s.startswith("#"):
            # Detect commented-out multi-line msg entry like `#{220}{}{Foo...` with no closing `}` on same line
            if s.count("{") > s.count("}"):
                in_comment_brace = True
            out_lines.append(line)
            continue

        if s.startswith("${"):
            # Typo in ccxarn.msg (`${133}{XARN11}{...` meant to be `#`)
            if s.count("{") > s.count("}"):
                in_comment_brace = True
            out_lines.append("# " + line)
            actions.append(f"L{idx}: fixed '${{' typo comment with '#'")
            continue

        if s.startswith("//"):
            out_lines.append("# " + line)
            actions.append(f"L{idx}: commented '//' line with '#'")
            continue

        # Inline `//` comment after closing `}` (e.g. map.msg `{100}{}{沙漠} // DESERT1.MAP`)
        if "}" in line and "//" in line:
            after_last_brace = line.rsplit("}", 1)[1]
            if after_last_brace.lstrip().startswith("//"):
                pre, post = line.rsplit("}", 1)
                line = pre + "} # " + post.lstrip()
                actions.append(f"L{idx}: prefixed '#' before inline '//' comment")

        # Specific line-level fixes
        if path_lower.endswith("cmrhea.msg") and "{751}{}{出发吧老兄！}" in line and "出发吧老兄！" in line.split("}", 2)[-1]:
            line = "{751}{}{出发吧老兄！}"
            actions.append(f"L{idx}: removed duplicate stray text outside braces on ID 751")

        # Leftover 。] / ]。
        if "。]" in line or "]。" in line:
            line = line.replace("。]", "]").replace("]。", "]")
            actions.append(f"L{idx}: replaced '。]' / ']。' -> ']'")

        out_lines.append(line)

    # Second pass: handle duplicate IDs in cmangel.msg, epac10.msg, combatai.msg
    if path_lower.endswith("cmangel.msg"):
        filtered = []
        for idx, line in enumerate(out_lines, start=1):
            st = line.strip()
            if st in ("{338}{}{}", "{339}{}{}", "{340}{}{}", "{341}{}{}"):
                actions.append(f"Removed empty duplicate placeholder {st}")
                continue
            filtered.append(line)
        out_lines = filtered

    if path_lower.endswith("epac10.msg"):
        filtered = []
        for line in out_lines:
            if line.strip().startswith("{322}{}{Wow man, that really sucks."):
                actions.append("Removed untranslated/mixed duplicate ID 322 in epac10.msg")
                continue
            filtered.append(line)
        out_lines = filtered

    if path_lower.endswith("combatai.msg") or path_lower.endswith("ecdogmet.msg"):
        # Keep the LAST occurrence for duplicate IDs (mod translation overrides base line).
        id_last_idx: Dict[int, int] = {}
        for i, line in enumerate(out_lines):
            st = line.strip()
            m = re.match(r"^\{(\d+)\}", st)
            if m:
                id_last_idx[int(m.group(1))] = i
        filtered = []
        for i, line in enumerate(out_lines):
            st = line.strip()
            m = re.match(r"^\{(\d+)\}", st)
            if m and id_last_idx[int(m.group(1))] != i:
                actions.append(f"Commented earlier duplicate ID {m.group(1)} in {Path(path_lower).name}")
                filtered.append("# [dup removed] " + line)
            else:
                filtered.append(line)
        out_lines = filtered

    if extra_append_entries:
        # Check which IDs are not already present
        existing_ids: Set[int] = set()
        for line in out_lines:
            m = re.match(r"^\s*\{(\d+)\}", line)
            if m:
                existing_ids.add(int(m.group(1)))
        added = []
        for mid in sorted(extra_append_entries):
            if mid not in existing_ids:
                aud, body = extra_append_entries[mid]
                out_lines.append(f"{{{mid}}}{{{aud}}}{{{body}}}")
                added.append(mid)
        if added:
            actions.append(f"Appended missing IDs: {added}")

    return "\r\n".join(out_lines) + "\r\n", actions


def build_fix_dat_and_mods_order() -> dict:
    layers, _, _ = build_vfs_layers()
    vfs_winners: Dict[str, Tuple[int, VfsLayer]] = {}
    lyr_by_name = {l.name: l for l in layers}
    for idx, lyr in enumerate(layers):
        for k in lyr.list_keys():
            vfs_winners[k] = (idx, lyr)

    rpu_chs_lyr = lyr_by_name.get("rpu_chinese_simplified.dat [HF162D]") or lyr_by_name.get("rpu_chinese_simplified.dat")
    if rpu_chs_lyr is None:
        raise FileNotFoundError(
            f"rpu_chinese_simplified.dat not found under {HF162A_DIR / 'mods'}. "
            "Pass --game-dir \"<path to HF 1.6.2D game folder>\"."
        )
    dat_payloads: Dict[str, bytes] = {}
    fix_log: List[dict] = []

    # 0. Pin RPU canonical data\quests.txt in the highest-priority handheld fix DAT
    # so stale vanilla data\quests.txt never shifts Den (1501) quest descriptions vs RPU quests.msg.
    rpu_lyr = lyr_by_name.get("rpu.dat")
    if rpu_lyr is not None and "data\\quests.txt" in rpu_lyr.list_keys():
        dat_payloads["data\\quests.txt"] = rpu_lyr.read_bytes("data\\quests.txt")
        fix_log.append({
            "file": "data\\quests.txt",
            "source_layer": rpu_lyr.name,
            "actions_sample": ["Pinned RPU canonical data\\quests.txt to prevent vanilla Den 1501 ID shift"],
        })

    # 1. Prepare extra missing entries to merge into specific CHS .msg files
    extra_msg_merges: Dict[str, Dict[int, Tuple[str, str]]] = {}

    # Restore ccxarn 900, 901 and epac10 1703 from rpu_chinese_simplified.dat
    for mk, mids in [
        ("text\\chs\\dialog\\ccxarn.msg", [900, 901]),
        ("text\\chs\\dialog\\epac10.msg", [1703]),
    ]:
        _, txt_r, _ = detect_encoding_and_decode(rpu_chs_lyr.read_bytes(mk))
        er, _ = parse_msg_file(txt_r)
        extra_msg_merges[mk] = {m: er[m] for m in mids if m in er}

    # Restore vccasidy 30300 ('[下一句]') from rpu_chinese_simplified.dat
    _, txt_vc, _ = detect_encoding_and_decode(rpu_chs_lyr.read_bytes("text\\chs\\dialog\\vccasidy.msg"))
    evc, _ = parse_msg_file(txt_vc)
    if 30300 in evc:
        extra_msg_merges["text\\chs\\dialog\\vccasidy.msg"] = {30300: evc[30300]}

    # Merge missing English fallback IDs for ncftully, bcjones, cmrhea, map.msg, scrname.msg so zero dialog Error occurs
    for mk in [
        "text\\chs\\dialog\\ncftully.msg",
        "text\\chs\\dialog\\bcjones.msg",
        "text\\chs\\dialog\\cmrhea.msg",
        "text\\chs\\game\\map.msg",
        "text\\chs\\game\\scrname.msg",
    ]:
        eng_k = "text\\english\\" + mk[len("text\\chs\\"):]
        _, t_c, _ = detect_encoding_and_decode(vfs_winners[mk][1].read_bytes(mk))
        _, t_e, _ = detect_encoding_and_decode(vfs_winners[eng_k][1].read_bytes(eng_k))
        ec, _ = parse_msg_file(t_c)
        ee, _ = parse_msg_file(t_e)
        miss = {m: ee[m] for m in sorted(set(ee) - set(ec))}
        if miss:
            extra_msg_merges[mk] = miss

    # Process all winning CHS .msg files (plus text\english\game\map.msg, scrname.msg, combatai.msg)
    target_msgs = sorted(
        k for k in vfs_winners
        if k.endswith(".msg") and (k.startswith("text\\chs\\") or k in ("text\\english\\game\\map.msg", "text\\english\\game\\scrname.msg", "text\\english\\game\\combatai.msg"))
    )

    for mk in target_msgs:
        _, lyr = vfs_winners[mk]
        raw = lyr.read_bytes(mk)
        enc, txt, enc_iss = detect_encoding_and_decode(raw)
        _, pre_errs = parse_msg_file(txt)
        extra = extra_msg_merges.get(mk)
        if pre_errs or enc_iss or extra:
            cleaned_txt, actions = clean_msg_text(txt, mk, extra_append_entries=extra)
            _, post_errs = parse_msg_file(cleaned_txt)
            # Only emit into fix DAT if we actually fixed something or encoding needed conversion
            if actions or enc_iss or extra:
                # Normalize DAT2 entry paths to lowercase (consistent with db.cc compat_stricmp lookup)
                orig_rel = lyr.orig_path(mk).replace("/", "\\").lstrip("\\").lower()
                dat_payloads[orig_rel] = encode_gbk_safe(cleaned_txt, source_label=orig_rel)
                fix_log.append({
                    "file": orig_rel,
                    "source_layer": lyr.name,
                    "pre_errors": len(pre_errs),
                    "post_errors": len(post_errs),
                    "actions_count": len(actions),
                    "actions_sample": actions[:6],
                })

    missing_inis: List[str] = []

    # 2. Fix mods/npcarmor.ini (replace missing HFCABL 16777372 with hfcmbtb 16777376)
    npcarmor_p = resolve_source_file("mods/npcarmor.ini")
    if npcarmor_p.exists():
        _, txt, _ = detect_encoding_and_decode(npcarmor_p.read_bytes())
        new_txt = txt.replace("CombatMk3=16777372", "CombatMk3=16777376 ; [HF162D-Fix] HFCABL missing, fallback to hfcmbtb")
        dat_payloads["mods\\npcarmor.ini"] = encode_gbk_safe(normalize_ini_crlf(new_txt), source_label="mods\\npcarmor.ini")
        fix_log.append({"file": "mods\\npcarmor.ini", "actions_sample": ["Replaced missing HFCABL FID 16777372 -> 16777376 (hfcmbtb) on [7],[8],[9],[10],[14]"]})
    else:
        missing_inis.append("mods/npcarmor.ini")

    # 3. Fix mods/sfall-mods.ini (fix malformed section headers + UTF-8 -> GBK + Key=0 to avoid conflict with fo2tweaks highlighting)
    sfall_mods_p = resolve_source_file("mods/sfall-mods.ini")
    if sfall_mods_p.exists():
        _, txt, _ = detect_encoding_and_decode(sfall_mods_p.read_bytes())
        txt = txt.replace("[Highlighting]  [高亮显示]", "[Highlighting] ; [高亮显示]")
        txt = txt.replace("[CombatControl]  [战斗控制]", "[CombatControl] ; [战斗控制]")
        txt = re.sub(r"^Key=42\b", "Key=0 ; [HF162D-Fix] Disabled to avoid double-highlighting conflict with fo2tweaks", txt, flags=re.MULTILINE)
        txt = re.sub(r"^OutlineColorContainers=4\b", "OutlineColorContainers=32\r\nOutlineColorContainersEmpty=4", txt, flags=re.MULTILINE)
        txt = re.sub(r"^OutlineColorCorpses=4\b", "OutlineColorCorpses=32\r\nOutlineColorCorpsesEmpty=4", txt, flags=re.MULTILINE)
        dat_payloads["mods\\sfall-mods.ini"] = encode_gbk_safe(normalize_ini_crlf(txt), source_label="mods\\sfall-mods.ini")
        fix_log.append({"file": "mods\\sfall-mods.ini", "actions_sample": ["Fixed section headers with ';'", "Converted UTF-8 -> GBK", "Set Highlighting Key=0", "Differentiated non-empty (32) vs empty (4) container/corpse outlines"]})
    else:
        missing_inis.append("mods/sfall-mods.ini")

    # 4. Fix mods/fo2tweaks.ini (disable CE-incompatible improved_grenades=0, convert UTF-8 -> GBK)
    fo2tw_p = resolve_source_file("mods/fo2tweaks.ini")
    if fo2tw_p.exists():
        _, txt, _ = detect_encoding_and_decode(fo2tw_p.read_bytes())
        txt = re.sub(r"^improved_grenades=1\b", "improved_grenades=0 ; [HF162D-Fix] Disabled HOOK_TARGETOBJECT/HOOK_ONEXPLOSION unsupported in CE", txt, flags=re.MULTILINE)
        dat_payloads["mods\\fo2tweaks.ini"] = encode_gbk_safe(normalize_ini_crlf(txt), source_label="mods\\fo2tweaks.ini")
        fix_log.append({"file": "mods\\fo2tweaks.ini", "actions_sample": ["Disabled improved_grenades=0 (CE unsupported hooks)", "Converted UTF-8 -> GBK"]})
    else:
        missing_inis.append("mods/fo2tweaks.ini")

    # 5. Convert UTF-8 INI files (ddraw.ini, rpu.ini, upu.ini, party_orders.ini) to clean GBK without BOM
    for rel, src in [
        ("ddraw.ini", resolve_source_file("ddraw.ini")),
        ("mods\\rpu.ini", resolve_source_file("mods/rpu.ini")),
        ("mods\\upu.ini", resolve_source_file("mods/upu.ini")),
        ("mods\\party_orders.ini", resolve_source_file("mods/party_orders.ini")),
    ]:
        if src.exists():
            _, txt, _ = detect_encoding_and_decode(src.read_bytes())
            dat_payloads[rel] = encode_gbk_safe(normalize_ini_crlf(txt), source_label=rel)
            fix_log.append({"file": rel, "actions_sample": ["Converted UTF-8 -> clean GBK (no BOM)"]})
        else:
            missing_inis.append(rel.replace("\\", "/"))

    if missing_inis:
        raise FileNotFoundError(
            f"Missing required HF 1.6.2D INI file(s) under {HF162A_DIR}: {', '.join(missing_inis)}"
        )

    # 6. Patch scripts\glochkzf.int (from rpu_chinese_simplified.dat) to prevent fatal startup exit on Fallout2-CE
    if "scripts\\glochkzf.int" not in rpu_chs_lyr.list_keys():
        raise RuntimeError(
            "rpu_chinese_simplified.dat is missing scripts\\glochkzf.int; "
            "cannot build CE startup-exit fix pack safely."
        )
    gk_bytes = bytearray(rpu_chs_lyr.read_bytes("scripts\\glochkzf.int"))
    unpatched_sig = bytes.fromhex("c001000001de81a3")
    patched_sig = bytes.fromhex("c001000001de8004")
    # Verify exact bytes at offset 340: c0 01 00 00 01 de 81 a3 (c001(478) + eax_available)
    if len(gk_bytes) >= 348 and gk_bytes[340:348] == unpatched_sig:
        # Replace eax_available (81 a3) with unconditional jump (80 04) to offset 478 (set_global_script_repeat(0))
        gk_bytes[346:348] = bytes.fromhex("8004")
        dat_payloads["scripts\\glochkzf.int"] = bytes(gk_bytes)
        fix_log.append({
            "file": "scripts\\glochkzf.int",
            "source_layer": rpu_chs_lyr.name,
            "actions_sample": ["Patched offset 346: eax_available (81a3) -> jmp (8004) to 478 (disables call_offset_v2/signal_close_game startup exit on CE)"],
        })
    elif len(gk_bytes) >= 348 and gk_bytes[340:348] == patched_sig:
        dat_payloads["scripts\\glochkzf.int"] = bytes(gk_bytes)
        fix_log.append({
            "file": "scripts\\glochkzf.int",
            "source_layer": rpu_chs_lyr.name,
            "actions_sample": ["Verified offset 340..348 already patched with jmp (c001000001de8004)"],
        })
    else:
        actual_sig = gk_bytes[340:348].hex() if len(gk_bytes) >= 348 else f"<len={len(gk_bytes)}>"
        raise RuntimeError(
            "scripts\\glochkzf.int bytecode signature mismatch at [340:348]: "
            f"expected {unpatched_sig.hex()} (unpatched) or {patched_sig.hex()} (patched), got {actual_sig}"
        )

    fix_dat_path = RELEASES_DIR / "zz_hf162d_handheld_fix.dat"
    write_dat2(fix_dat_path, dat_payloads)
    ok, msg = verify_dat2_binary_search(fix_dat_path)
    if not ok:
        raise RuntimeError(f"DAT2 self-check failed: {msg}")

    # Export fixed physical .ini files to releases/handheld_overlay/ so disk-only INI readers
    # (ddraw.ini, mods/*.ini) take effect on Android without relying solely on DAT VFS fallback.
    OVERLAY_DIR.mkdir(parents=True, exist_ok=True)
    (OVERLAY_DIR / "mods").mkdir(parents=True, exist_ok=True)
    exported_inis: List[str] = []
    for rel, payload in sorted(dat_payloads.items()):
        if rel.lower().endswith(".ini"):
            out_ini = OVERLAY_DIR / rel.replace("\\", "/")
            out_ini.parent.mkdir(parents=True, exist_ok=True)
            out_ini.write_bytes(payload)
            exported_inis.append(rel.replace("\\", "/"))

    # 6. Write mods_order_handheld.txt
    mods_order_lines = [
        "# HF 1.6.2D Handheld Port (Fallout2-CE Android) Mod Load Order",
        "# Generated by Wave 1A audit_hf162d.py",
        "# Bottom entries override top entries. Loose data/ overrides all .dat files.",
        "",
        "# --- Companion Heads & Voices ---",
        "cassidy_head.dat",
        "cassidy_voice_joey_bracken_hq.dat",
        "",
        "# --- Core Graphics & QoL ---",
        "f2_res.dat",
        "npc_armor.dat",
        "party_orders.dat",
        "party_orders_chs.dat",
        "",
        "# --- RPU 2.4.34 & Chinese Localization ---",
        "rpu.dat",
        "rpu_chinese_simplified.dat",
        "rpu_enhanced_worldmap.dat",
        "WM_CHS_v0.5.dat",
        "rpu_extended_flamer.dat",
        "rpu_improved_mysterious_stranger.dat",
        "rpu_rifle_animations.dat",
        "rpu_wakizashi_animations.dat",
        "",
        "# --- Talking Heads (FIXED ORDER: audio BEFORE base so 18 RPU scripts are not downgraded) ---",
        "talking_heads_audio.dat",
        "talking_heads.dat",
        "talking_heads_that_rpu_map_update_patch.dat",
        "audio_chs.dat",
        "",
        "# --- Companion & Gameplay Mods ---",
        "DOGMET.dat",
        "Miria_V1.dat",
        "fo2tweaks.dat",
        "Z_UP_video.dat",
        "colorful_skilldex.dat",
        "sound_pipboy.dat",
        "",
        "# --- Companion Expansion (Rhea / Jones / Angela) ---",
        "x_rpu_companion_expansion.dat",
        "x_rpu_companion_expansion_v50_hotfix.dat",
        "",
        "# --- Car Model Skin (D_car enabled; A/B/C are mutually exclusive alternates) ---",
        "D_car.dat",
        ";A_car.dat",
        ";B_car.dat",
        ";C_car.dat",
        "",
        "# --- Disabled on Fallout2-CE Handheld (P0 sfall/x86 memory incompatibilities or optional) ---",
        ";InventoryFilter.dat          # Disabled: uses hardcoded x86 read_int / call_offset_v* & get_current_inven_size",
        ";F2MechanicsMiniRework.dat    # Disabled: uses x86 memory read/write & HOOK_SNEAK/TARGETOBJECT/ROLLCHECK/ADJUSTPOISON",
        ";EPA12.dat",
        ";TW_4.0.dat",
        ";Perk_up.dat",
        ";loadout.dat",
        ";sound_new.dat                # Optional SFX replacement (disabled by default in HF162D; 44 new music tracks in data/sound/music are active)",
        "",
        "# --- Handheld Audit Fix Pack (Highest DAT Priority) ---",
        "zz_hf162d_handheld_fix.dat",
        "",
    ]
    mods_order_out = RELEASES_DIR / "mods_order_handheld.txt"
    mods_order_out.write_text("\n".join(mods_order_lines), encoding="ascii", newline="\n")

    return {
        "fix_dat_path": str(fix_dat_path),
        "fix_dat_size": fix_dat_path.stat().st_size,
        "fix_dat_entries": len(dat_payloads),
        "verify_msg": msg,
        "mods_order_path": str(mods_order_out),
        "exported_overlay_inis": exported_inis,
        "fix_log": fix_log,
    }


def main():
    global HF162A_DIR, HF162D_DIR
    ap = argparse.ArgumentParser(description="HF162D Multi-Mod Audit & DAT2 Builder")
    ap.add_argument(
        "--game-dir",
        type=Path,
        default=None,
        help="Path to merged HF 1.6.2D game directory (or base HF 1.6.2A directory when --patch-dir is also given)",
    )
    ap.add_argument(
        "--patch-dir",
        type=Path,
        default=None,
        help="Optional path to separate HF 1.6.2D patch folder ('HF') overlaying --game-dir",
    )
    ap.add_argument("--out", default=str(AUDIT_WORK / "audit_results.json"), help="Output JSON report path")
    ap.add_argument("--build-fix", action="store_true", help="Run audit and build zz_hf162d_handheld_fix.dat")
    ap.add_argument(
        "--build-fix-only",
        action="store_true",
        help="Directly build releases/zz_hf162d_handheld_fix.dat, mods_order_handheld.txt, and handheld_overlay/ without running full audit JSON",
    )
    args = ap.parse_args()

    if args.game_dir is not None:
        HF162A_DIR = args.game_dir.resolve()
        HF162D_DIR = args.patch_dir.resolve() if args.patch_dir is not None else HF162A_DIR
    elif args.patch_dir is not None:
        HF162D_DIR = args.patch_dir.resolve()

    if not HF162A_DIR.is_dir():
        raise SystemExit(
            f"[ERROR] Game directory not found: {HF162A_DIR}\n"
            "Pass --game-dir \"<path to your HF 1.6.2D Fallout 2 folder>\" --build-fix-only"
        )
    if args.patch_dir is not None and not HF162D_DIR.is_dir():
        raise SystemExit(f"[ERROR] Patch directory not found: {HF162D_DIR}")

    if not args.build_fix_only:
        rep = run_audit()
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(rep, indent=2, ensure_ascii=False), encoding="utf-8", newline="\n")
        print(f"Audit complete -> {out_path}")
        print(f"AUD-01: {rep['AUD-01']['total_winning_int']} .int scripts, {rep['AUD-01']['non_identical_overrides']} non-identical overrides")
        print(f"AUD-02: {rep['AUD-02']['winning_gvar_count']} GVARs, {len(rep['AUD-02']['oob_gvar_refs'])} OOB GVAR refs, {len(rep['AUD-02']['mvar_count_changes_across_mods'])} MVAR count changes")
        print(
            f"AUD-03: {rep['AUD-03']['total_winning_msg']} .msg files, enc={rep['AUD-03']['encoding_summary']}, "
            f"{rep['AUD-03']['files_with_issues_count']} files with issues, "
            f"{rep['AUD-03']['script_missing_chs_only_refs_count']} chs-only missing refs (pre-fix), "
            f"{rep['AUD-03']['script_missing_msg_refs_count']} missing-in-both script msg refs"
        )
        print(f"AUD-04: {rep['AUD-04']['audio_refs_checked']} audio refs, {rep['AUD-04']['missing_audio_count']} missing, {rep['AUD-04']['case_mismatch_count']} case diffs")
        print(f"AUD-05: {len(rep['AUD-05']['npc_entries'])} NPC armor profiles checked")
        print(f"AUD-06: {len(rep['AUD-06']['unique_sfall_opcodes'])} sfall opcodes, {len(rep['AUD-06']['unique_sfall_funcs'])} sfall_funcs, {len(rep['AUD-06']['hooks_registered'])} hooks, {len(rep['AUD-06']['p0_compat_risks'])} P0 risks")
        print(f"AUD-07: {rep['AUD-07']['total_ini_cfg']} ini/cfg files checked")
        print(f"AUD-08: {len(rep['AUD-08']['maps_txt_layers'])} maps.txt layers, {len(rep['AUD-08']['elevators_ini_issues'])} elevators.ini issues")

    if args.build_fix or args.build_fix_only:
        build_res = build_fix_dat_and_mods_order()
        if AUDIT_WORK.is_dir():
            (AUDIT_WORK / "fix_build_result.json").write_text(json.dumps(build_res, indent=2, ensure_ascii=False), encoding="utf-8", newline="\n")
        print(f"Fix DAT built: {build_res['fix_dat_path']} ({build_res['fix_dat_size']} bytes, {build_res['fix_dat_entries']} files)")
        print(f"DAT2 self-test: {build_res['verify_msg']}")
        print(f"mods_order_handheld.txt: {build_res['mods_order_path']}")


if __name__ == "__main__":
    main()
