cmake_minimum_required(VERSION 3.18)

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)

set(EXECUTABLE_NAME fallout2-ce)

if(APPLE)
    if(IOS)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "12" CACHE STRING "")
        set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "")
    else()
        set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
        set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "")
    endif()
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
    message(FATAL_ERROR "Missing VERSION file: ${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
endif()
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" _FALLOUT_VERSION_LINES LIMIT_COUNT 1)
string(STRIP "${_FALLOUT_VERSION_LINES}" _FALLOUT_FILE_VERSION)
if(_FALLOUT_FILE_VERSION MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)")
    set(_FALLOUT_PROJECT_VERSION "${CMAKE_MATCH_1}")
else()
    message(FATAL_ERROR "Invalid VERSION '${_FALLOUT_FILE_VERSION}': expected MAJOR.MINOR.PATCH")
endif()

project(${EXECUTABLE_NAME} VERSION ${_FALLOUT_PROJECT_VERSION})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_CXX_EXTENSIONS NO)

if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
endif()

# CE: Source paths in the binaries (`__FILE__` in asserts, debug info)
# relative to the source and build folders, not the builder's own paths.
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options(
        "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/="
        "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=")
endif()

option(FALLOUT_VENDORED "Use vendored third-party libraries" ON)
option(FALLOUT_AUDIO_OGG "Enable OGG decoding with stb_vorbis when available" ON)
# The touch recorder and the game journal always on in the touch-only build
# (the test builds); off, the config's `[debug] touch_log` / `action_log`
# decide (the release).
option(FALLOUT_DIAGNOSTICS "Touch-only build: touch recorder and game journal always on" ON)

# Nintendo Switch (cmake/toolchain/switch.cmake): SDL2/zlib come from the
# devkitPro portlibs, never built from third_party/.
if(SWITCH)
    set(FALLOUT_VENDORED OFF CACHE BOOL "Use vendored third-party libraries" FORCE)
endif()

set(FALLOUT_STB_VORBIS_DIR "" CACHE PATH "Directory containing stb_vorbis.c")

# Add option to enable AddressSanitizer before add_subdirectory(third_party/...)
# so vendored dependencies built in Debug inherit the same sanitizer flags
# without affecting -DFALLOUT_VENDORED=OFF when ENABLE_ASAN is OFF.
option(ENABLE_ASAN "Enable AddressSanitizer for debug builds" OFF)

# Define ASan flags for supported compilers (GCC, Clang, MSVC)
if(ENABLE_ASAN)
    if(CMAKE_SYSTEM_NAME MATCHES "Emscripten|Android|iOS")
        message(WARNING "AddressSanitizer is not supported on ${CMAKE_SYSTEM_NAME}. Disabling ASan.")
        set(ENABLE_ASAN OFF)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(STATUS "Enabling AddressSanitizer for debug build (GCC/Clang)")
        set(ASAN_FLAGS "-fsanitize=address -fno-omit-frame-pointer -fno-optimize-sibling-calls")
        set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} ${ASAN_FLAGS}")
        set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} ${ASAN_FLAGS}")
        set(CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG} ${ASAN_FLAGS}")
        set(CMAKE_SHARED_LINKER_FLAGS_DEBUG "${CMAKE_SHARED_LINKER_FLAGS_DEBUG} ${ASAN_FLAGS}")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
        # Check if using clang-cl or native MSVC
        if(CMAKE_CXX_COMPILER MATCHES "clang-cl")
            message(STATUS "Enabling AddressSanitizer for debug build (clang-cl)")
            set(ASAN_FLAGS "-fsanitize=address -fno-omit-frame-pointer")
            set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} ${ASAN_FLAGS}")
            set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} ${ASAN_FLAGS}")
            set(CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG} -fsanitize=address")
            set(CMAKE_SHARED_LINKER_FLAGS_DEBUG "${CMAKE_SHARED_LINKER_FLAGS_DEBUG} -fsanitize=address")
        else()
            message(STATUS "Enabling AddressSanitizer for debug build (MSVC)")
            set(ASAN_FLAGS "/fsanitize=address")
            # MSVC requires /Zi or /Z7 for debug info with ASan
            set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} ${ASAN_FLAGS} /Zi")
            set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} ${ASAN_FLAGS} /Zi")
            # No additional linker flags needed for MSVC ASan
            # Disable incremental linking as it's incompatible with ASan
            string(REPLACE "/INCREMENTAL" "/INCREMENTAL:NO" CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG}")
            string(REPLACE "/INCREMENTAL" "/INCREMENTAL:NO" CMAKE_SHARED_LINKER_FLAGS_DEBUG "${CMAKE_SHARED_LINKER_FLAGS_DEBUG}")
        endif()
    else()
        message(WARNING "AddressSanitizer is not supported with ${CMAKE_CXX_COMPILER_ID}. Disabling ASan.")
        set(ENABLE_ASAN OFF)
    endif()
endif()

# Existing debug flags for Emscripten (ensure ASan doesn't conflict)
if(CMAKE_SYSTEM_NAME MATCHES "Emscripten")
    set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -g")
    set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -g")
endif()

if(ANDROID)
    add_library(${EXECUTABLE_NAME} SHARED)
    # The touch-only build (src/touch.h) leaves the game's windows the mobile
    # UI replaced unreferenced; drop them (the NDK compiles every function
    # into its own section). Only `SDL_main` (declared exported by SDL) and
    # the three `JNIEXPORT` entry points in `src/error_report.cc`
    # (`nativeWatchState`, `nativeReportTexts`, `nativeClosing`) are called
    # from outside, so nothing else is exported to keep dead code alive.
    set_target_properties(${EXECUTABLE_NAME} PROPERTIES
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    target_link_options(${EXECUTABLE_NAME} PRIVATE "-Wl,--gc-sections")
else()
    add_executable(${EXECUTABLE_NAME} WIN32 MACOSX_BUNDLE)
endif()

# Git Info
include("cmake/gitver.cmake")

# Shared engine sources — used by both game and mapper targets.
# Excludes main.cc/main.h (game-only entry logic).
set(FALLOUT_ENGINE_SOURCES
    "src/app_update.cc"
    "src/app_update.h"
    "src/actions.cc"
    "src/actions.h"
    "src/animation_defs.h"
    "src/animation.cc"
    "src/animation.h"
    "src/art_defs.h"
    "src/art.cc"
    "src/art.h"
    "src/audio.cc"
    "src/audio.h"
    "src/audio_channels.cc"
    "src/audio_channels.h"
    "src/automap.cc"
    "src/automap.h"
    "src/autorun.cc"
    "src/autorun.h"
    "src/cache.cc"
    "src/cache.h"
    "src/ce_save_game.cc"
    "src/ce_save_game.h"
    "src/character_editor.cc"
    "src/character_editor.h"
    "src/character_selector.cc"
    "src/character_selector.h"
    "src/color.cc"
    "src/color.h"
    "src/combat_ai_defs.h"
    "src/combat_ai.cc"
    "src/combat_ai.h"
    "src/combat_defs.h"
    "src/combat.cc"
    "src/combat.h"
    "src/config.cc"
    "src/config.h"
    "src/content_config.cc"
    "src/content_config.h"
    "src/credits.cc"
    "src/credits.h"
    "src/critter.cc"
    "src/critter.h"
    "src/cycle.cc"
    "src/cycle.h"
    "src/datafile.cc"
    "src/datafile.h"
    "src/db.cc"
    "src/db.h"
    "src/dbox.cc"
    "src/dbox.h"
    "src/debug.cc"
    "src/debug.h"
    "src/dfile.cc"
    "src/dfile.h"
    "src/dialog.cc"
    "src/dialog.h"
    "src/chs_font_manager.cc"
    "src/chs_font_manager.h"
    "src/cjk_font_pack.cc"
    "src/cjk_font_pack.h"
    "src/cjk_charset.cc"
    "src/cjk_charset.h"
    "src/dictionary.cc"
    "src/dictionary.h"
    "src/dinput.cc"
    "src/dinput.h"
    "src/display_monitor.cc"
    "src/display_monitor.h"
    "src/draw.cc"
    "src/draw.h"
    "src/elevator.cc"
    "src/elevator.h"
    "src/endgame.cc"
    "src/endgame.h"
    "src/export.cc"
    "src/export.h"
    "src/file_find.cc"
    "src/file_find.h"
    "src/file_utils.cc"
    "src/file_utils.h"
    "src/font_manager.cc"
    "src/font_manager.h"
    "src/game_card.cc"
    "src/game_card.h"
    "src/game_config.cc"
    "src/game_config.h"
    "src/game_config_migration.cc"
    "src/game_config_migration.h"
    "src/game_dialog.cc"
    "src/game_dialog.h"
    "src/game_memory.cc"
    "src/game_memory.h"
    "src/game_mouse.cc"
    "src/game_mouse.h"
    "src/game_movie.cc"
    "src/game_movie.h"
    "src/game_sound.cc"
    "src/game_sound.h"
    "src/game_vars.h"
    "src/game.cc"
    "src/game.h"
    "src/game_commands.cc"
    "src/game_commands.h"
    "src/geometry.cc"
    "src/geometry.h"
    "src/graph_lib.cc"
    "src/graph_lib.h"
    "src/heap.cc"
    "src/heap.h"
    "src/hero_appearance.cc"
    "src/hero_appearance.h"
    "src/input.cc"
    "src/input.h"
    "src/interface.cc"
    "src/interface.h"
    "src/interpreter_extra.cc"
    "src/interpreter_extra.h"
    "src/interpreter_lib.cc"
    "src/interpreter_lib.h"
    "src/interpreter.cc"
    "src/interpreter.h"
    "src/inventory.cc"
    "src/inventory.h"
    "src/item.cc"
    "src/item.h"
    "src/kb.cc"
    "src/kb.h"
    "src/lan_save_transfer.cc"
    "src/lan_save_transfer.h"
    "src/light.cc"
    "src/light.h"
    "src/lips.cc"
    "src/lips.h"
    "src/loadsave.cc"
    "src/save_catalog.cc"
    "src/save_storage.cc"
    "src/save_storage.h"
    "src/save_catalog.h"
    "src/save_compatibility.cc"
    "src/save_compatibility.h"
    "src/save_composition.cc"
    "src/save_composition.h"
    "src/save_records.cc"
    "src/save_records.h"
    "src/loadsave.h"
    "src/mainmenu.cc"
    "src/mainmenu.h"
    "src/map_defs.h"
    "src/map.cc"
    "src/map.h"
    "src/map_edge.cc"
    "src/map_edge.h"
    "src/memory_defs.h"
    "src/memory_manager.cc"
    "src/memory_manager.h"
    "src/memory.cc"
    "src/memory.h"
    "src/message.cc"
    "src/message.h"
    "src/mouse_manager.cc"
    "src/mouse_manager.h"
    "src/mouse.cc"
    "src/mouse.h"
    "src/movie_effect.cc"
    "src/movie_effect.h"
    "src/movie_lib.cc"
    "src/movie_lib.h"
    "src/movie.cc"
    "src/movie.h"
    "src/nevs.cc"
    "src/nevs.h"
    "src/obj_types.h"
    "src/object.cc"
    "src/object.h"
    "src/ogg_decoder.cc"
    "src/ogg_decoder.h"
    "src/opcode_context.cc"
    "src/opcode_context.h"
    "src/options.cc"
    "src/options.h"
    "src/options_schema.cc"
    "src/options_schema.h"
    "src/options_settings_model.cc"
    "src/options_settings_model.h"
    "src/palette.cc"
    "src/palette.h"
    "src/party_member.cc"
    "src/party_member.h"
    "src/pcx.cc"
    "src/pcx.h"
    "src/perk_defs.h"
    "src/perk.cc"
    "src/perk.h"
    "src/pipboy.cc"
    "src/pipboy.h"
    "src/quest_tracker.cc"
    "src/quest_tracker.h"
    "src/proto_instance.cc"
    "src/proto_instance.h"
    "src/proto_types.h"
    "src/proto.cc"
    "src/proto.h"
    "src/queue.cc"
    "src/queue.h"
    "src/random.cc"
    "src/random.h"
    "src/reaction.cc"
    "src/reaction.h"
    "src/region.cc"
    "src/region.h"
    "src/scripts.cc"
    "src/scripts.h"
    "src/select_file_list.cc"
    "src/select_file_list.h"
    "src/skill_defs.h"
    "src/skill.cc"
    "src/skill.h"
    "src/skilldex.cc"
    "src/skilldex.h"
    "src/sound_decoder.cc"
    "src/sound_decoder.h"
    "src/sound_effects_cache.cc"
    "src/sound_effects_cache.h"
    "src/sound_effects_list.cc"
    "src/sound_effects_list.h"
    "src/sound_tempo.cc"
    "src/sound_tempo.h"
    "src/sound.cc"
    "src/sound.h"
    "src/stat_defs.h"
    "src/stat.cc"
    "src/stat.h"
    "src/string_parsers.cc"
    "src/string_parsers.h"
    "src/svga.cc"
    "src/svga.h"
    "src/text_font.cc"
    "src/text_font.h"
    "src/text_object.cc"
    "src/text_object.h"
    "src/tile.cc"
    "src/tile.h"
    "src/tile_hires_stencil.cc"
    "src/tile_hires_stencil.h"
    "src/trait_defs.h"
    "src/trait.cc"
    "src/trait.h"
    "src/version.cc"
    "src/version.h"
    "src/widget.cc"
    "src/widget.h"
    "src/win32.cc"
    "src/win32.h"
    "src/window_defs.h"
    "src/window_manager_private.cc"
    "src/window_manager_private.h"
    "src/window_manager.cc"
    "src/window_manager.h"
    "src/window.cc"
    "src/window.h"
    "src/word_wrap.cc"
    "src/word_wrap.h"
    "src/dev_autotest.cc"
    "src/dev_autotest.h"
    "src/world_view.cc"
    "src/world_view.h"
    "src/worldmap.cc"
    "src/worldmap.h"
    "src/xfile.cc"
    "src/xfile.h"
    "src/quest_guidance_logic.cc"
    "src/quest_guidance_logic.h"
    "src/quest_guidance.cc"
    "src/quest_guidance.h"
)

set(FALLOUT_PLATFORM_SOURCES
    "src/audio_engine.cc"
    "src/audio_engine.h"
    "src/autosave_ring.cc"
    "src/autosave_ring.h"
    "src/autosave_ring_policy.cc"
    "src/autosave_ring_policy.h"
    "src/cheat_controller.cc"
    "src/cheat_controller.h"
    "src/combat_tactics.cc"
    "src/combat_tactics.h"
    "src/combat_tactics_logic.cc"
    "src/combat_tactics_logic.h"
    "src/delay.cc"
    "src/delay.h"
    "src/exploration_ux.cc"
    "src/exploration_ux.h"
    "src/exploration_ux_policy.cc"
    "src/exploration_ux_policy.h"
    "src/fps_limiter.cc"
    "src/fps_limiter.h"
    "src/platform_compat.cc"
    "src/platform_compat.h"
    "src/pointer_registry.cc"
    "src/pointer_registry.h"
    "src/preferences.cc"
    "src/preferences.h"
    "src/settings.cc"
    "src/settings.h"
    "src/sfall_config.cc"
    "src/sfall_config.h"
    "src/sfall_ext.cc"
    "src/sfall_ext.h"
    "src/sfall_filesystem.cc"
    "src/sfall_filesystem.h"
    "src/sfall_global_vars.cc"
    "src/sfall_global_vars.h"
    "src/sfall_global_scripts.cc"
    "src/sfall_global_scripts.h"
    "src/sfall_ini.cc"
    "src/sfall_ini.h"
    "src/sfall_kb_helpers.cc"
    "src/sfall_kb_helpers.h"
    "src/sfall_lists.cc"
    "src/sfall_lists.h"
    "src/sfall_metarules.cc"
    "src/sfall_metarules.h"
    "src/sfall_object_name.cc"
    "src/sfall_object_name.h"
    "src/sfall_opcodes.cc"
    "src/sfall_opcodes.h"
    "src/sfall_script_hooks.cc"
    "src/script_sound.cc"
    "src/script_sound.h"
    "src/sfall_arrays.cc"
    "src/sfall_arrays.h"
    "src/sfall_animation.cc"
    "src/sfall_animation.h"
    "src/sfall_callbacks.cc"
    "src/sfall_callbacks.h"
    "src/touch.cc"
    "src/touch_controls.cc"
    "src/touch_controls.h"
    "src/touch_hud.cc"
    "src/touch_hud.h"
    "src/hud_layout.cc"
    "src/hud_layout.h"
    "src/gamepad_input.cc"
    "src/gamepad_input.h"
    "src/gamepad_math.cc"
    "src/gamepad_math.h"
    "src/mui.cc"
    "src/mui.h"
    "src/mui_focus.cc"
    "src/mui_focus.h"
    "src/mui_radial.cc"
    "src/mui_radial.h"
    "src/mui_retro_atlas.cc"
    "src/mui_retro_atlas.h"
    "src/mui_retro_atlas_data.h"
    "src/mui_disclosure.cc"
    "src/mui_disclosure.h"
    "src/mui_skin.cc"
    "src/mui_skin.h"
    "src/mui_dialog.cc"
    "src/mui_action_list.cc"
    "src/mui_automap.cc"
    "src/mui_barter.cc"
    "src/mui_called_shot.cc"
    "src/mui_character.cc"
    "src/mui_cheats.cc"
    "src/mui_cheats.h"
    "src/mui_game_dialog.cc"
    "src/mui_icons.cc"
    "src/mui_icons.h"
    "src/mui_inventory.cc"
    "src/mui_items.cc"
    "src/mui_loot.cc"
    "src/mui_map_view.cc"
    "src/mui_map_view.h"
    "src/mui_movie.cc"
    "src/mui_character_selector.cc"
    "src/mui_elevator.cc"
    "src/mui_hero_select.cc"
    "src/mui_main_menu.cc"
    "src/mui_update.cc"
    "src/mui_update.h"
    "src/mui_licenses.cc"
    "src/mui_options.cc"
    "src/mui_scenes.cc"
    "src/mui_screen_plan.cc"
    "src/mui_screen_plan.h"
    "src/mui_worldmap.cc"
    "src/mui_preferences.cc"
    "src/mui_loadsave.cc"
    "src/mui_notify.cc"
    "src/mui_pipboy.cc"
    "src/mui_notify.h"
    "src/mui_quantity.cc"
    "src/mui_use_item.cc"
    "src/perf_monitor.cc"
    "src/world_texture.cc"
    "src/world_texture.h"
    "src/map_hints.cc"
    "src/door_reaction.cc"
    "src/door_reaction.h"
    "src/door_targets.cc"
    "src/door_targets.h"
    "src/tactical_view.cc"
    "src/tactical_view.h"
    "src/game_charset.cc"
    "src/game_charset.h"
    "src/game_language.cc"
    "src/game_language.h"
    "src/ground_lines.cc"
    "src/ground_lines.h"
    "src/map_hints.h"
    "src/player_commands.cc"
    "src/player_commands.h"
    "src/perf_monitor.h"
    "src/mui_screens.h"
    "src/mui_draw.cc"
    "src/mui_draw.h"
    "src/mui_floating_text.cc"
    "src/mui_floating_text.h"
    "src/touch.h"
    "src/action_log.cc"
    "src/action_log.h"
    "src/crash_archive_policy.cc"
    "src/crash_archive_policy.h"
    "src/error_report.cc"
    "src/error_report.h"
    "src/app_version.cc"
    "src/app_version.h"
    "src/touch_log.cc"
    "src/touch_log.h"
    "src/scan_unimplemented.cc"
	"third_party/lodepng/lodepng.cpp"
)

target_sources(${EXECUTABLE_NAME} PUBLIC
    ${FALLOUT_ENGINE_SOURCES}
    "src/main.cc"
    "src/main.h"
)

target_sources(${EXECUTABLE_NAME} PUBLIC ${FALLOUT_PLATFORM_SOURCES})

target_include_directories(${EXECUTABLE_NAME} PUBLIC "third_party/lodepng")
target_include_directories(${EXECUTABLE_NAME} PRIVATE "third_party/stb")
target_include_directories(${EXECUTABLE_NAME} PRIVATE "${FALLOUT_GENERATED_INCLUDE_DIR}")

set(FALLOUT_HAVE_STB_VORBIS OFF)
if(FALLOUT_AUDIO_OGG)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb_vorbis/stb_vorbis.c")
        set(_fallout_stb_vorbis_dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb_vorbis")
    else()
        set(_fallout_stb_vorbis_dir "${FALLOUT_STB_VORBIS_DIR}")
        if(NOT _fallout_stb_vorbis_dir)
            find_path(_fallout_stb_vorbis_dir
                NAMES "stb_vorbis.c"
                DOC "Directory containing stb_vorbis.c")
        endif()
    endif()

    if(_fallout_stb_vorbis_dir AND EXISTS "${_fallout_stb_vorbis_dir}/stb_vorbis.c")
        set(FALLOUT_HAVE_STB_VORBIS ON)
        target_include_directories(${EXECUTABLE_NAME} PRIVATE "${_fallout_stb_vorbis_dir}")
    else()
        message(STATUS "OGG support disabled: stb_vorbis.c not found")
    endif()
endif()

if(FALLOUT_HAVE_STB_VORBIS)
    target_compile_definitions(${EXECUTABLE_NAME} PRIVATE HAVE_STB_VORBIS=1)
else()
    target_compile_definitions(${EXECUTABLE_NAME} PRIVATE HAVE_STB_VORBIS=0)
endif()

target_compile_definitions(${EXECUTABLE_NAME} PRIVATE FALLOUT_DIAGNOSTICS=$<BOOL:${FALLOUT_DIAGNOSTICS}>)

# The version the app shows (Android: its versionName; otherwise VERSION file).
set(FALLOUT_APP_VERSION "" CACHE STRING "Version shown in the settings' About section")
set(_FALLOUT_RESOLVED_VERSION "${FALLOUT_APP_VERSION}")
if(NOT _FALLOUT_RESOLVED_VERSION)
    set(_FALLOUT_RESOLVED_VERSION "${_FALLOUT_FILE_VERSION}")
endif()
# The web page gives the engine its version (app_version.h).
if(_FALLOUT_RESOLVED_VERSION AND NOT EMSCRIPTEN)
    target_compile_definitions(${EXECUTABLE_NAME} PRIVATE FALLOUT_APP_VERSION="${_FALLOUT_RESOLVED_VERSION}")
endif()

if(ANDROID)
    target_sources(${EXECUTABLE_NAME} PUBLIC
        "src/platform/android/paths.h"
        "src/platform/android/paths.cc"
    )
endif()

if(IOS)
    target_sources(${EXECUTABLE_NAME} PUBLIC
        "src/platform/ios/paths.h"
        "src/platform/ios/paths.mm"
        "src/platform/ios/quick_toolbar.h"
        "src/platform/ios/quick_toolbar.cc"
    )
endif()

if(SWITCH)
    target_sources(${EXECUTABLE_NAME} PUBLIC
        "src/platform/switch/switch_platform.h"
        "src/platform/switch/switch_platform.cc"
    )
    # "platform/<os>/..." includes resolve against src/ (the Android build gets
    # this from the NDK toolchain's default include path).
    target_include_directories(${EXECUTABLE_NAME} PRIVATE "src")
endif()

if(WIN32)
    target_compile_definitions(${EXECUTABLE_NAME} PUBLIC
        _CRT_SECURE_NO_WARNINGS
        _CRT_NONSTDC_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _STATIC_CPPLIB
    )
endif()

if(MINGW)
     target_compile_definitions(${EXECUTABLE_NAME} PUBLIC
        _USE_MATH_DEFINES
    )
endif()

if(WIN32)
    target_link_libraries(${EXECUTABLE_NAME}
        winmm
        ws2_32
    )
endif()

if(MSVC)
    target_link_libraries(${EXECUTABLE_NAME} 
        debug libcpmtd
        optimized libcpmt
    )
endif()

if(MINGW)
    target_link_options(${EXECUTABLE_NAME} PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
    )
endif()

if(WIN32)
    target_sources(${EXECUTABLE_NAME} PUBLIC
        "os/windows/fallout2-ce.ico"
        "os/windows/fallout2-ce.rc"
    )
endif()

if(APPLE)
    if(IOS)
        set(RESOURCES
            "os/ios/AppIcon.xcassets"
            "os/ios/LaunchScreen.storyboard"
        )

        target_sources(${EXECUTABLE_NAME} PUBLIC ${RESOURCES})
        set_source_files_properties(${RESOURCES} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

        set_target_properties(${EXECUTABLE_NAME} PROPERTIES
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/os/ios/Info.plist"
            XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.alexbatalov.fallout2-ce"
            XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        )

        set(MACOSX_BUNDLE_BUNDLE_NAME "${EXECUTABLE_NAME}")
        set(MACOSX_BUNDLE_DISPLAY_NAME "Fallout 2")
    else()
        set(RESOURCES
            "os/macos/fallout2-ce.icns"
        )

        target_link_libraries(${EXECUTABLE_NAME} "-framework CoreFoundation")

        target_sources(${EXECUTABLE_NAME} PUBLIC ${RESOURCES})
        set_source_files_properties(${RESOURCES} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

        set_target_properties(${EXECUTABLE_NAME} PROPERTIES
            OUTPUT_NAME "Fallout II Community Edition"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/os/macos/Info.plist"
            XCODE_ATTRIBUTE_EXECUTABLE_NAME "${EXECUTABLE_NAME}"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.alexbatalov.fallout2-ce"
        )

        set(MACOSX_BUNDLE_ICON_FILE "fallout2-ce.icns")
        set(MACOSX_BUNDLE_BUNDLE_NAME "Fallout II: Community Edition")
        set(MACOSX_BUNDLE_DISPLAY_NAME "Fallout II")
    endif()

    set(MACOSX_BUNDLE_GUI_IDENTIFIER "com.alexbatalov.fallout2-ce")
    set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
    set(MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
endif()

if((NOT ${CMAKE_SYSTEM_NAME} MATCHES "Emscripten"))
    if(FALLOUT_VENDORED)
        add_subdirectory("third_party/zlib")
        add_subdirectory("third_party/sdl2")
    else()
        find_package(ZLIB REQUIRED)
        find_package(SDL2 REQUIRED)
    endif()
else()
    include("os/web/web.cmake")
endif()


add_subdirectory("third_party/fpattern")
target_link_libraries(${EXECUTABLE_NAME} fpattern::fpattern)
target_link_libraries(${EXECUTABLE_NAME} fpattern_windows::fpattern_windows)

target_link_libraries(${EXECUTABLE_NAME} ${ZLIB_LIBRARIES})
target_include_directories(${EXECUTABLE_NAME} PRIVATE ${ZLIB_INCLUDE_DIRS})

target_link_libraries(${EXECUTABLE_NAME} ${SDL2_LIBRARIES})
target_link_libraries(${EXECUTABLE_NAME} ${SDL2_MAIN_LIBRARIES})
target_include_directories(${EXECUTABLE_NAME} PRIVATE ${SDL2_INCLUDE_DIRS})

if(SWITCH)
    # Static link order follows portlibs/switch/lib/pkgconfig/sdl2.pc:
    # SDL2 -> EGL (C++, mesa) -> glapi -> drm_nouveau -> libnx.
    set(_dkp "$ENV{DEVKITPRO}")
    target_include_directories(${EXECUTABLE_NAME} PRIVATE "${_dkp}/libnx/include")
    target_link_libraries(${EXECUTABLE_NAME}
        -lm
        -L"${_dkp}/libnx/lib" -lnx
        -L"${_dkp}/portlibs/switch/lib"
        -lEGL -lGLESv2 -lglapi -ldrm_nouveau
    )
    if(NOT MSVC)
        # libEGL/mesa are C++; the game links with the C++ driver anyway, but
        # keep the dependency explicit for the plain-C build of third_party.
        target_link_options(${EXECUTABLE_NAME} PRIVATE "-lstdc++")
    endif()

    # Package: NACP (title metadata) -> NSO -> NRO (homebrew executable).
    set(SWITCH_APP_TITLE "Fallout 2 Handheld" CACHE STRING "NACP title")
    set(SWITCH_APP_AUTHOR "haha2345 / fallout2-ce" CACHE STRING "NACP author")
    set(SWITCH_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/os/switch/icon.jpg" CACHE FILEPATH "NRO icon (256x256 JPEG)")

    add_custom_command(TARGET ${EXECUTABLE_NAME} POST_BUILD
        COMMAND "${_dkp}/tools/bin/nacptool" --create
            "${SWITCH_APP_TITLE}" "${SWITCH_APP_AUTHOR}" "${PROJECT_VERSION}"
            "${CMAKE_BINARY_DIR}/${EXECUTABLE_NAME}.nacp"
        COMMAND "${_dkp}/tools/bin/elf2nso" "$<TARGET_FILE:${EXECUTABLE_NAME}>"
            "${CMAKE_BINARY_DIR}/${EXECUTABLE_NAME}.nso"
        COMMAND "${_dkp}/tools/bin/elf2nro" "$<TARGET_FILE:${EXECUTABLE_NAME}>"
            "${CMAKE_BINARY_DIR}/${EXECUTABLE_NAME}.nro"
            "--nacp=${CMAKE_BINARY_DIR}/${EXECUTABLE_NAME}.nacp"
            $<$<BOOL:${SWITCH_APP_ICON}>:--icon=${SWITCH_APP_ICON}>
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/os/switch/README-switch.txt"
            "${CMAKE_BINARY_DIR}/README-switch.txt"
        VERBATIM
    )
endif()

# The game's import on Android reads the archive the player chose
# (src/import_archive.cc): .zip itself (zlib; Deflate64 through zlib's
# contrib/infback9), .7z, .rar and .tar through libarchive (liblzma for .7z).
# Its library for the app's Java side; ce-import-tool tries it on a computer
# (macOS, Linux: the vendored libarchive is configured for those).
if(FALLOUT_VENDORED AND (NOT IOS) AND (NOT WIN32) AND (NOT CMAKE_SYSTEM_NAME MATCHES "Emscripten"))
    add_subdirectory("third_party/xz")
    add_subdirectory("third_party/libarchive")

    add_library(import_archive STATIC
        "src/import_archive.cc"
        "src/import_archive.h"
        "${ZLIB_SOURCE_DIR}/contrib/infback9/infback9.c"
        "${ZLIB_SOURCE_DIR}/contrib/infback9/inftree9.c"
    )
    target_include_directories(import_archive PUBLIC "src")
    target_include_directories(import_archive PRIVATE "${ZLIB_SOURCE_DIR}/contrib/infback9" ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(import_archive PUBLIC archive_read)
    # Archives over 2 GB on 32-bit systems (pread, lseek).
    target_compile_definitions(import_archive PRIVATE _FILE_OFFSET_BITS=64)
    set_target_properties(import_archive PROPERTIES POSITION_INDEPENDENT_CODE ON)

    if(ANDROID)
        add_library(fallout2-import SHARED "src/import_archive_jni.cc" "src/save_composition.cc"
            "src/file_tree.cc" "src/file_tree_jni.cc")
        target_link_libraries(fallout2-import PRIVATE import_archive)
        # Archives and files over 2 GB on 32-bit Android (pread, lseek, stat).
        target_compile_definitions(fallout2-import PRIVATE _FILE_OFFSET_BITS=64)
        # Only the JNI functions (JNIEXPORT) are needed from outside.
        set_target_properties(fallout2-import PROPERTIES
            C_VISIBILITY_PRESET hidden
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON)
        target_link_options(fallout2-import PRIVATE "-Wl,--gc-sections")
    else()
        add_executable(ce-import-tool "tools/ce_import_tool.cc")
        target_link_libraries(ce-import-tool PRIVATE import_archive)
        if(APPLE)
            set_target_properties(ce-import-tool PROPERTIES
                XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
                XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
            )
        endif()
    endif()
endif()

if((NOT ANDROID) AND (NOT IOS) AND (NOT SWITCH) AND (NOT CMAKE_SYSTEM_NAME MATCHES "Emscripten"))
    add_executable(ce-dat-tool
        "tools/dat_tool.cc"
        "tools/dat_archive.cc"
        "tools/fo1_dat_lzss.cc"
        "src/dfile.cc"
        "src/platform_compat.cc"
    )

    if(APPLE)
        set_target_properties(ce-dat-tool PROPERTIES
            XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
            XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
        )
    endif()

    target_link_libraries(ce-dat-tool
        fpattern_windows::fpattern_windows
        ${ZLIB_LIBRARIES}
        ${SDL2_LIBRARIES}
    )
    if(WIN32)
        target_link_libraries(ce-dat-tool winmm)
    endif()
    if(MINGW)
        target_link_options(ce-dat-tool PRIVATE
            -static
            -static-libgcc
            -static-libstdc++
        )
    endif()
    target_include_directories(ce-dat-tool PRIVATE "src")
    target_include_directories(ce-dat-tool PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_include_directories(ce-dat-tool PRIVATE ${SDL2_INCLUDE_DIRS})

    add_executable(ce-frm2png
        "tools/ce_frm2png.cc"
        "src/platform_compat.cc"
        "third_party/lodepng/lodepng.cpp"
    )

    if(APPLE)
        set_target_properties(ce-frm2png PROPERTIES
            XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
            XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
        )
    endif()

    target_include_directories(ce-frm2png PRIVATE "src")
    target_include_directories(ce-frm2png PRIVATE "third_party/lodepng")
    target_include_directories(ce-frm2png PRIVATE ${SDL2_INCLUDE_DIRS})
    target_include_directories(ce-frm2png PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(ce-frm2png ${SDL2_LIBRARIES})
    target_link_libraries(ce-frm2png ${ZLIB_LIBRARIES})
    
    if(MINGW)
        target_link_options(ce-frm2png PRIVATE
            -static
            -static-libgcc
            -static-libstdc++
        )
    endif()

    if(APPLE)
        file(GLOB_RECURSE CE_DAT_INPUTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat/*")
        set(CE_DAT_RESOURCE_PATH "${CMAKE_CURRENT_BINARY_DIR}/ce.dat")

        add_custom_command(
            OUTPUT "${CE_DAT_RESOURCE_PATH}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}"
            COMMAND $<TARGET_FILE:ce-dat-tool> create "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat" "${CE_DAT_RESOURCE_PATH}"
            DEPENDS ce-dat-tool ${CE_DAT_INPUTS}
            COMMENT "Generating ce.dat for app bundle"
            VERBATIM
        )

        add_custom_target(ce-dat-resource DEPENDS "${CE_DAT_RESOURCE_PATH}")
        add_dependencies(${EXECUTABLE_NAME} ce-dat-resource)

        target_sources(${EXECUTABLE_NAME} PRIVATE "${CE_DAT_RESOURCE_PATH}")
        set_source_files_properties("${CE_DAT_RESOURCE_PATH}" PROPERTIES
            GENERATED TRUE
            MACOSX_PACKAGE_LOCATION "Resources")
    endif()
endif()

if((NOT ANDROID) AND (NOT IOS) AND (NOT SWITCH) AND (NOT CMAKE_SYSTEM_NAME MATCHES "Emscripten"))
    if(WIN32)
        add_executable(mapper-ce WIN32)
    else()
        add_executable(mapper-ce)
    endif()

    target_sources(mapper-ce PUBLIC
        ${FALLOUT_ENGINE_SOURCES}
        ${FALLOUT_PLATFORM_SOURCES}
        "src/mapper/map_edge_setup.cc"
        "src/mapper/map_edge_setup.h"
        "src/mapper/map_func.cc"
        "src/mapper/map_func.h"
        "src/mapper/mapper.cc"
        "src/mapper/mapper.h"
        "src/mapper/mp_instance.cc"
        "src/mapper/mp_instance.h"
        "src/mapper/mp_proto.cc"
        "src/mapper/mp_proto.h"
        "src/mapper/mp_scrpt.cc"
        "src/mapper/mp_scrpt.h"
        "src/mapper/mp_targt.cc"
        "src/mapper/mp_targt.h"
        "src/mapper/mp_utils.cc"
        "src/mapper/mp_utils.h"
        "src/mapper/mp_text.cc"
        "src/mapper/mp_text.h"
    )

    target_compile_definitions(mapper-ce PUBLIC FALLOUT_MAPPER)
    if(FALLOUT_HAVE_STB_VORBIS)
        target_include_directories(mapper-ce PRIVATE "${_fallout_stb_vorbis_dir}")
        target_compile_definitions(mapper-ce PRIVATE HAVE_STB_VORBIS=1)
    else()
        target_compile_definitions(mapper-ce PRIVATE HAVE_STB_VORBIS=0)
    endif()
    target_compile_definitions(mapper-ce PRIVATE FALLOUT_DIAGNOSTICS=$<BOOL:${FALLOUT_DIAGNOSTICS}>)
    if(_FALLOUT_RESOLVED_VERSION AND NOT EMSCRIPTEN)
        target_compile_definitions(mapper-ce PRIVATE FALLOUT_APP_VERSION="${_FALLOUT_RESOLVED_VERSION}")
    endif()
    target_include_directories(mapper-ce PRIVATE "${FALLOUT_GENERATED_INCLUDE_DIR}")

    if(WIN32)
        target_compile_definitions(mapper-ce PUBLIC
            _CRT_SECURE_NO_WARNINGS
            _CRT_NONSTDC_NO_WARNINGS
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            _STATIC_CPPLIB
        )

        if(MINGW)
            target_compile_definitions(mapper-ce PUBLIC
                _USE_MATH_DEFINES
            )

            target_link_options(mapper-ce PRIVATE
                -static
                -static-libgcc
                -static-libstdc++
            )
        endif()

        target_link_libraries(mapper-ce
            winmm
            ws2_32
        )
        
        if(MSVC)
            target_link_libraries(mapper-ce
                debug libcpmtd
                optimized libcpmt
            )
        endif()

        target_sources(mapper-ce PUBLIC
            "os/windows/fallout2-ce.rc"
        )
    endif()

    if(APPLE)
        target_link_libraries(mapper-ce "-framework CoreFoundation")
        set_target_properties(mapper-ce PROPERTIES
            XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
            XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
        )
    endif()

    target_include_directories(mapper-ce PUBLIC "third_party/lodepng")
    target_include_directories(mapper-ce PRIVATE "third_party/stb")
    target_include_directories(mapper-ce PRIVATE "src")
    target_include_directories(mapper-ce PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_include_directories(mapper-ce PRIVATE ${SDL2_INCLUDE_DIRS})

    target_link_libraries(mapper-ce
        fpattern::fpattern
        fpattern_windows::fpattern_windows
        ${ZLIB_LIBRARIES}
        ${SDL2_LIBRARIES}
        ${SDL2_MAIN_LIBRARIES}
    )
endif()

if(APPLE)
    if(IOS)
        install(TARGETS ${EXECUTABLE_NAME} DESTINATION "Payload")

        set(CPACK_GENERATOR "ZIP")
        set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
        set(CPACK_PACKAGE_FILE_NAME "fallout2-ce")
        set(CPACK_ARCHIVE_FILE_EXTENSION "ipa")
    else()
        install(TARGETS ${EXECUTABLE_NAME} DESTINATION .)

        set(CPACK_GENERATOR "DragNDrop")
        set(CPACK_DMG_DISABLE_APPLICATIONS_SYMLINK ON)
        set(CPACK_PACKAGE_FILE_NAME "Fallout II Community Edition")
    endif()

    include(CPack)
endif()

# CE: Tests of engine-independent parts (tests/*_test.cc), desktop POSIX
# builds: `cmake --build <build> --target <name>`, then `ctest` in <build>.
if(UNIX AND NOT ANDROID AND NOT IOS AND NOT CMAKE_SYSTEM_NAME MATCHES "Emscripten")
    enable_testing()

    function(ce_add_test name)
        add_executable(${name} EXCLUDE_FROM_ALL "tests/${name}.cc" ${ARGN})
        target_include_directories(${name} PRIVATE "src")
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    ce_add_test(save_catalog_test "src/save_catalog.cc" "src/save_records.cc" "src/save_storage.cc")
    ce_add_test(sound_tempo_test "src/sound_tempo.cc")
    ce_add_test(file_tree_test "src/file_tree.cc")
    ce_add_test(platform_compat_test "src/platform_compat.cc")
    target_include_directories(platform_compat_test PRIVATE ${ZLIB_INCLUDE_DIRS} ${SDL2_INCLUDE_DIRS})
    target_link_libraries(platform_compat_test ${ZLIB_LIBRARIES} ${SDL2_LIBRARIES})
    ce_add_test(dfile_test "src/dfile.cc" "src/platform_compat.cc")
    target_include_directories(dfile_test PRIVATE ${ZLIB_INCLUDE_DIRS} ${SDL2_INCLUDE_DIRS})
    target_link_libraries(dfile_test fpattern_windows::fpattern_windows ${ZLIB_LIBRARIES} ${SDL2_LIBRARIES})
    ce_add_test(mui_screen_plan_test "src/mui_screen_plan.cc")
    ce_add_test(autosave_ring_test "src/autosave_ring_policy.cc")
    ce_add_test(gamepad_math_test "src/gamepad_math.cc")
    ce_add_test(combat_tactics_logic_test "src/combat_tactics_logic.cc")
    ce_add_test(crash_archive_policy_test "src/crash_archive_policy.cc")
    ce_add_test(diagnostic_sanitizer_test)
    ce_add_test(exploration_ux_policy_test "src/exploration_ux_policy.cc")
    ce_add_test(cheat_controller_test "src/cheat_controller.cc")
    target_compile_definitions(cheat_controller_test PRIVATE CHEAT_CONTROLLER_LOGIC_ONLY)
    ce_add_test(sfall_global_vars_test "src/sfall_global_vars.cc")
    target_compile_options(sfall_global_vars_test PRIVATE -fsanitize=alignment -fno-sanitize-recover=alignment)
    target_link_options(sfall_global_vars_test PRIVATE -fsanitize=alignment)
    ce_add_test(sfall_filesystem_test "src/sfall_filesystem.cc")
    target_include_directories(sfall_filesystem_test PRIVATE ${SDL2_INCLUDE_DIRS})
    target_compile_options(sfall_filesystem_test PRIVATE -fsanitize=alignment -fno-sanitize-recover=alignment)
    target_link_options(sfall_filesystem_test PRIVATE -fsanitize=alignment)
    ce_add_test(sfall_db_vfs_test "src/db.cc" "src/sfall_filesystem.cc" "src/platform_compat.cc")
    target_include_directories(sfall_db_vfs_test PRIVATE ${ZLIB_INCLUDE_DIRS} ${SDL2_INCLUDE_DIRS})
    target_link_libraries(sfall_db_vfs_test PRIVATE ${ZLIB_LIBRARIES} ${SDL2_LIBRARIES})
    target_compile_options(sfall_db_vfs_test PRIVATE -fsanitize=alignment -fno-sanitize-recover=alignment)
    target_link_options(sfall_db_vfs_test PRIVATE -fsanitize=alignment)
    add_executable(message_dbcs_test EXCLUDE_FROM_ALL
        "tests/message_dbcs_test.cc"
        "src/message.cc"
        "src/cjk_charset.cc"
        "src/game_language.cc"
    )
    target_include_directories(message_dbcs_test PRIVATE "src" ${ZLIB_INCLUDE_DIRS} ${SDL2_INCLUDE_DIRS})
    target_link_libraries(message_dbcs_test PRIVATE ${ZLIB_LIBRARIES} ${SDL2_LIBRARIES})
    add_test(NAME message_dbcs_test
        COMMAND message_dbcs_test "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat")
    ce_add_test(quest_tracker_test "src/quest_tracker.cc")
    target_compile_definitions(quest_tracker_test PRIVATE QUEST_TRACKER_LOGIC_ONLY)
    ce_add_test(lan_save_transfer_test "src/lan_save_transfer.cc")
    target_compile_definitions(lan_save_transfer_test PRIVATE LAN_SAVE_TRANSFER_LOGIC_ONLY)
    target_include_directories(lan_save_transfer_test PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(lan_save_transfer_test PRIVATE ${ZLIB_LIBRARIES})
    ce_add_test(cjk_charset_test "src/cjk_charset.cc")
    add_executable(cjk_font_coverage_test EXCLUDE_FROM_ALL
        "tests/cjk_font_coverage_test.cc"
        "src/cjk_charset.cc"
    )
    target_include_directories(cjk_font_coverage_test PRIVATE "src" "third_party/stb")
    add_test(NAME cjk_font_coverage_test
        COMMAND cjk_font_coverage_test
            "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat/fonts/cjk/MiSans-Medium.ttf"
            "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat/text/cht/game/ce.msg"
            "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat/text/chinese/game/ce.msg")
    add_executable(chinese_ui_localization_test EXCLUDE_FROM_ALL
        "tests/chinese_ui_localization_test.cc"
        "src/cjk_charset.cc"
    )
    target_include_directories(chinese_ui_localization_test PRIVATE "src")
    add_test(NAME chinese_ui_localization_test
        COMMAND chinese_ui_localization_test
            "${CMAKE_CURRENT_SOURCE_DIR}/src/mui_dialog.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat/text/cht/game/ce.msg"
            "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat/text/chinese/game/ce.msg")
    ce_add_test(cjk_font_pack_test "src/cjk_font_pack.cc")
    ce_add_test(game_language_test "src/game_language.cc")
    ce_add_test(p0_regressions_test "src/gamepad_input.cc" "src/gamepad_math.cc" "src/sfall_ext.cc")
    target_compile_definitions(p0_regressions_test PRIVATE SFALL_MOD_POLICY_ONLY FALLOUT_FORCE_TOUCH_ONLY=1)
    target_include_directories(p0_regressions_test PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(p0_regressions_test PRIVATE ${SDL2_LIBRARIES})
    add_executable(handheld_invariants_property_test EXCLUDE_FROM_ALL
        "tests/handheld_invariants_property_test.cc"
        "src/quest_tracker.cc"
        "src/sfall_ext.cc"
        "src/gamepad_math.cc"
        "src/cheat_controller.cc"
    )
    target_include_directories(handheld_invariants_property_test PRIVATE "src")
    target_compile_definitions(handheld_invariants_property_test PRIVATE QUEST_TRACKER_LOGIC_ONLY SFALL_MOD_POLICY_ONLY CHEAT_CONTROLLER_LOGIC_ONLY)
    add_test(NAME handheld_invariants_property_test
        COMMAND handheld_invariants_property_test "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat")
    ce_add_test(quest_guidance_test "src/quest_guidance_logic.cc" "src/quest_guidance.cc")
    target_compile_definitions(quest_guidance_test PRIVATE QUEST_GUIDANCE_LOGIC_ONLY)
    add_executable(quest_guidance_benchmark EXCLUDE_FROM_ALL
        "tests/quest_guidance_benchmark.cc"
        "src/quest_guidance_logic.cc"
    )
    target_include_directories(quest_guidance_benchmark PRIVATE "src")
    add_test(NAME quest_guidance_benchmark
        COMMAND quest_guidance_benchmark
            --self-test
            --scenarios "${CMAKE_CURRENT_SOURCE_DIR}/tests/quest_guidance_scenarios.ini")

    add_executable(mui_retro_ui_test EXCLUDE_FROM_ALL
        "tests/mui_retro_ui_test.cc"
        "src/mui_retro_atlas.cc"
        "src/mui_disclosure.cc"
        "third_party/lodepng/lodepng.cpp"
    )
    target_include_directories(mui_retro_ui_test PRIVATE "src" "third_party/lodepng" ${SDL2_INCLUDE_DIRS})
    target_link_libraries(mui_retro_ui_test PRIVATE ${SDL2_LIBRARIES})
    target_compile_definitions(mui_retro_ui_test PRIVATE MUI_RETRO_ATLAS_LOGIC_ONLY MUI_DISCLOSURE_LOGIC_ONLY)
    add_test(NAME mui_retro_ui_test
        COMMAND mui_retro_ui_test "${CMAKE_CURRENT_SOURCE_DIR}/files/ce.dat")

    # Includes audio_engine.cc in the test TU so the mixer can be driven synchronously.
    ce_add_test(audio_engine_test)
    target_include_directories(audio_engine_test PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(audio_engine_test PRIVATE ${SDL2_LIBRARIES})
    ce_add_test(audio_seek_test "src/audio.cc")
    target_include_directories(audio_seek_test PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(audio_seek_test PRIVATE ${SDL2_LIBRARIES})
    ce_add_test(sound_stream_lock_test "src/sound.cc" "src/sound_tempo.cc")
    target_include_directories(sound_stream_lock_test PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(sound_stream_lock_test PRIVATE ${SDL2_LIBRARIES})
    ce_add_test(save_fast_policy_test)
    ce_add_test(preview_png_fast_test "third_party/lodepng/lodepng.cpp")
    target_include_directories(preview_png_fast_test PRIVATE "third_party/lodepng")

    add_custom_target(ce_unit_tests
        DEPENDS
            mui_retro_ui_test
            save_catalog_test
            sound_tempo_test
            file_tree_test
            platform_compat_test
            dfile_test
            mui_screen_plan_test
            autosave_ring_test
            gamepad_math_test
            combat_tactics_logic_test
            crash_archive_policy_test
            diagnostic_sanitizer_test
            exploration_ux_policy_test
            cheat_controller_test
            sfall_global_vars_test
            sfall_filesystem_test
            sfall_db_vfs_test
            message_dbcs_test
            quest_tracker_test
            lan_save_transfer_test
            cjk_charset_test
            cjk_font_coverage_test
            chinese_ui_localization_test
            cjk_font_pack_test
            game_language_test
            p0_regressions_test
            handheld_invariants_property_test
            quest_guidance_test
            quest_guidance_benchmark
                audio_engine_test
            audio_seek_test
            sound_stream_lock_test
                save_fast_policy_test
            preview_png_fast_test
)
endif()
