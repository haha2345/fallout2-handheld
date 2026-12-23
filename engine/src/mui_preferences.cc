#include "mui.h"
#include "mui_screens.h"

#include <stdio.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "app_update.h"
#include "app_version.h"
#include "cheat_controller.h"
#include "chs_font_manager.h"
#include "db.h"
#include "dbox.h"
#include "debug.h"
#include "dev_autotest.h"
#include "error_report.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_card.h"
#include "game_charset.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "kb.h"
#include "lan_save_transfer.h"
#include "loadsave.h"
#include "message.h"
#include "mui_cheats.h"
#include "mui_focus.h"
#include "mui_notify.h"
#include "mui_skin.h"
#include "mui_update.h"
#include "object.h"
#include "platform_compat.h"
#include "preferences.h"
#include "settings.h"
#include "sfall_ext.h"
#include "svga.h"
#include "tile.h"
#include "world_view.h"
#include "xfile.h"

#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include "platform/web/window.h"
#endif

#ifdef __ANDROID__
#include <jni.h>
#endif

namespace fallout {

namespace {

    // Texts in `game\ce.msg`.
    constexpr int kTextSectionGame = 245;
    constexpr int kTextSectionCombat = 246;
    constexpr int kTextSectionSound = 247;
    constexpr int kTextSectionDisplay = 248;
    constexpr int kTextPortBadge = 249;
    constexpr int kTextGameDifficulty = 250;
    constexpr int kTextViolenceLevel = 251;
    constexpr int kTextRunning = 252;
    constexpr int kTextSubtitles = 253;
    constexpr int kTextLanguageFilter = 254;
    constexpr int kTextTextDelay = 255;
    constexpr int kTextConvenience = 256;
    constexpr int kTextWalkWhenSneaking = 258;
    constexpr int kTextFastAmmoLoad = 259;
    constexpr int kTextPartyMembers = 260;
    constexpr int kTextPartyTradeFromMenu = 261;
    constexpr int kTextPartyLootAndBarter = 262;
    constexpr int kTextPartyMemberExtraInfo = 263;
    constexpr int kTextCombatDifficulty = 264;
    constexpr int kTextCombatSpeed = 265;
    constexpr int kTextPlayerSpeedup = 266;
    constexpr int kTextAllAnimations = 267;
    constexpr int kTextAllAnimationsNote = 268;
    constexpr int kTextCombatLooks = 269;
    constexpr int kTextCombatMessages = 270;
    constexpr int kTextCombatTaunts = 271;
    constexpr int kTextTargetHighlight = 272;
    constexpr int kTextMasterVolume = 273;
    constexpr int kTextMusicVolume = 274;
    constexpr int kTextSoundEffectsVolume = 275;
    constexpr int kTextSpeechVolume = 276;
    constexpr int kTextBrightness = 277;
    constexpr int kTextItemHighlight = 278;
    constexpr int kTextInterfaceSize = 279;
    constexpr int kTextGameTextSize = 1200;
    constexpr int kTextGameTextSizeNote = 1201;
    constexpr int kTextMapFilter = 280;
    constexpr int kTextFilterNearest = 281;
    constexpr int kTextFilterLinear = 282;
    constexpr int kTextFilterSharp = 283;
    constexpr int kTextResetAll = 284;
    constexpr int kTextApply = 285;
    constexpr int kTextResetTitle = 286;
    constexpr int kTextResetBody = 287;
    constexpr int kTextApplyTitle = 288;
    constexpr int kTextSeconds = 289;
    constexpr int kTextMainMenuContinue = 311;
    constexpr int kTextMainMenuContinueNote = 312;
    constexpr int kTextWorldmapFollow = 322;
    constexpr int kTextWorldmapFollowNote = 323;
    constexpr int kTextTacticalView = 373;
    constexpr int kTextTacticalViewNote = 374;
    constexpr int kTextWindows = 375;
    constexpr int kTextWindowsNote = 376;
    constexpr int kTextWindowsTapOutside = 377;
    constexpr int kTextWindowsTapOutsideNote = 378;
    constexpr int kTextWindowsAuto = 379;
    constexpr int kTextWindowsNever = 380;
    constexpr int kTextWindowsAlways = 381;
    constexpr int kTextLayout = 386;
    constexpr int kTextLayoutNote = 387;
    constexpr int kTextLayoutPhone = 388;
    constexpr int kTextLayoutTablet = 389;
    constexpr int kTextBarterUnitPrice = 393;
    constexpr int kTextBarterUnitPriceNote = 394;
    constexpr int kTextHighlightContainers = 449;
    constexpr int kTextHighlightContainersNote = 450;
    constexpr int kTextHighlightCorpses = 451;
    constexpr int kTextHighlightCorpsesNote = 452;
    constexpr int kTextHighlightHiddenItems = 453;
    constexpr int kTextHighlightHiddenItemsNote = 454;
    constexpr int kTextScrollLimit = 455;
    constexpr int kTextScrollLimitNote = 456;
    constexpr int kTextGroupText = 395;
    constexpr int kTextGroupSaves = 396;
    constexpr int kTextGroupSpeed = 397;
    constexpr int kTextGroupOnScreen = 398;
    constexpr int kTextGroupMessages = 399;
    constexpr int kTextGroupInterface = 400;
    constexpr int kTextFont = 401;
    constexpr int kTextFontNote = 402;
    constexpr int kTextFontClassic = 403;
    constexpr int kTextFontModern = 404;
    constexpr int kTextSaveCompatibility = 327;
    constexpr int kTextSaveCompatibilityNote = 328;
    constexpr int kTextSectionFiles = 336;
    constexpr int kTextFilesInstalled = 337;
    constexpr int kTextReplaceGame = 338;
    constexpr int kTextReplaceGameNote = 339;
    constexpr int kTextImportSaves = 340;
    constexpr int kTextImportSavesNote = 341;
    constexpr int kTextExportSaves = 342;
    constexpr int kTextExportSavesNote = 343;
    constexpr int kTextDeleteSaves = 344;
    constexpr int kTextDeleteSavesNote = 345;
    constexpr int kTextCloseGameTitle = 346;
    constexpr int kTextCloseGameInGame = 347;
    constexpr int kTextCloseGameMenu = 348;
    constexpr int kTextDeleteSavesTitle = 349;
    constexpr int kTextDeleteSavesBody = 350;
    constexpr int kTextDeleteSavesFailed = 351;
    constexpr int kTextReplaceButton = 352;
    constexpr int kTextImportButton = 353;
    constexpr int kTextExportButton = 354;
    constexpr int kTextDeleteButton = 355;
    constexpr int kTextKarmaChanges = 356;
    constexpr int kTextKarmaChangesNote = 357;
    constexpr int kTextBonusDamage = 358;
    constexpr int kTextBonusDamageNote = 359;
    constexpr int kTextQuickSaves = 360;
    constexpr int kTextQuickSavesNote = 361;
    constexpr int kTextQuickSavesOff = 362;
    constexpr int kTextQuickSavesOldest = 363;
    constexpr int kTextQuickSavesAll = 364;
    constexpr int kTextQuickSavesButton = 365;
    constexpr int kTextQuickSavesFailed = 366;
    constexpr int kTextSectionAbout = 367;
    constexpr int kTextAboutVersion = 368;
    constexpr int kTextAboutNotice = 369;
    constexpr int kTextAboutLicenses = 372;
    constexpr int kTextDoorTargets = 516;
    constexpr int kTextDoorTargetsNote = 517;
    constexpr int kTextPartyTargets = 518;
    constexpr int kTextPartyTargetsNote = 519;
    constexpr int kTextCombatEndButtons = 521;
    constexpr int kTextCombatEndButtonsNote = 522;
    constexpr int kTextDoorsWhenNeeded = 523;
    constexpr int kTextDoorsWhenNeededNote = 524;

    // The port's number of quick saves (one page, the phone's config); CE's
    // own default is none.
    constexpr int kDefaultQuickSaves = 10;

    // Texts in OPTIONS.MSG (the game's window: values).
    constexpr int kMessageOn = 201;
    constexpr int kMessageOff = 202;
    constexpr int kMessageEasy = 203;
    constexpr int kMessageNormal = 204;
    constexpr int kMessageHard = 205;
    constexpr int kMessageWimpy = 206;
    constexpr int kMessageRough = 208;
    constexpr int kMessageVerbose = 211;
    constexpr int kMessageBrief = 212;
    constexpr int kMessageTargetingOnly = 213;
    constexpr int kMessageNone = 214;
    constexpr int kMessageMinimal = 215;
    constexpr int kMessageMaximumBlood = 216;
    constexpr int kMessageAlways = 219;

    // Interface size range, %.
    constexpr int kInterfaceSizeMin = 60;
    constexpr int kInterfaceSizeMax = 150;

    // Everything the screen edits: the game's preferences (also kept in
    // saves) and this port's / CE's settings from fallout2.cfg.
    struct Values {
        PreferenceValues preferences;
        bool allAnimations;
        bool mainMenuContinue;
        bool worldmapFollow;
        bool tacticalView;
        bool combatEndButtonsBySituation;
        bool doorsWhenNeeded;
        bool doorTargetsBreakableOnly;
        bool noPartyMemberTargets;
        bool saveCompatibility;
        bool barterUnitPrice;
        bool highlightContainers;
        bool highlightCorpses;
        bool highlightHiddenItems;
        int interfaceSize;
        int gameTextSize;
        int windows;
        int layout;
        bool windowsTapOutside;
        int font;
        int mapFilter;
        bool autoOpenDoors;
        bool walkWhenSneaking;
        bool fastAmmoLoad;
        bool partyTradeFromMenu;
        bool partyLootAndBarter;
        bool partyMemberExtraInfo;
        bool karmaChanges;
        bool scrollLimit;
        bool bonusDamage;
        // Tens, 0 - none (`lsgSetQuickSaveCount`).
        int quickSaves;

        // Handheld Control Center settings.
        bool abxySwap;
        int buttonStyle;
        int steerMode;
        bool rumble;
        int handheldTheme;
        bool cheatsEnabled;
        int defaultMapZoomPercent;
        bool approachAttack;
        int enemyTurnSpeed;
        int healthBars;
        bool hitPreview;
        bool rangePreview;
        bool combatAuto;
        bool areaLoot;
        bool autoReloadPrompt;
        bool visitedDialogDim;
        bool autosaveRing;
        bool touchWalkConfirm;
        bool endTurnConfirm;
        int rightStickSensitivity;
        int cameraFollowMode;
        int touchHudOpacity;
        int combatAutoStyle;
        bool activeSearchPulse;
        bool quickLootPopup;
        bool tapDisambiguator;
        bool customWheelSlots;
        bool partyPortraitStrip;
        bool lockTrapAssist;
        bool dialogQuickBar;
        int dialogFontTier;
        bool idlePowerSaver;
        bool automapRichMarkers;
        bool hudMinimap;
        int hudMinimapSize;
        int hudPreset;
        bool partyStripCollapsed;
        bool itemLockJunk;
        bool combatMoveUndo;
        bool worldmapSpeedCtrl;
        bool loadoutPresetsEnabled;
        bool lanSaveTransfer;
    };

    Values currentValues()
    {
        Values values;
        values.preferences = preferencesGetValues();
        values.allAnimations = settings.enhancements.combat_speed_all_animations;
        values.mainMenuContinue = settings.enhancements.main_menu_continue;
        values.worldmapFollow = settings.enhancements.worldmap_follow_party;
        values.tacticalView = settings.enhancements.tactical_view;
        values.combatEndButtonsBySituation = settings.enhancements.combat_end_buttons_by_situation;
        values.doorsWhenNeeded = settings.enhancements.doors_when_needed;
        values.doorTargetsBreakableOnly = settings.enhancements.door_targets_breakable_only;
        values.noPartyMemberTargets = settings.enhancements.no_party_member_targets;
        values.saveCompatibility = settings.enhancements.save_compatibility;
        values.barterUnitPrice = settings.enhancements.barter_unit_price;
        values.highlightContainers = settings.enhancements.highlight_containers;
        values.highlightCorpses = settings.enhancements.highlight_corpses;
        values.highlightHiddenItems = settings.enhancements.highlight_hidden_items;
        values.interfaceSize = settings.touch.hud_scale;
        values.gameTextSize = settings.touch.game_text_scale;
        values.windows = settings.touch.windows;
        values.layout = settings.touch.layout;
        values.windowsTapOutside = settings.touch.windows_tap_outside;
        values.font = settings.touch.font;
        values.mapFilter = settings.world_view.filter;
        values.autoOpenDoors = settings.qol.auto_open_doors;
        values.walkWhenSneaking = settings.qol.walk_when_sneaking;
        values.fastAmmoLoad = settings.qol.fast_ammo_load;
        values.partyTradeFromMenu = settings.qol.party_trade_from_menu;
        values.partyLootAndBarter = settings.qol.party_loot_and_barter;
        values.partyMemberExtraInfo = settings.ui.party_member_extra_info;
        values.karmaChanges = settings.ui.display_karma_changes;
        values.scrollLimit = !settings.ui.ignore_scroll_limit;
        values.bonusDamage = settings.ui.display_bonus_damage;
        values.quickSaves = lsgQuickSaveCount();
        values.abxySwap = settings.handheld.abxy_swap;
        values.buttonStyle = settings.handheld.button_style;
        values.steerMode = settings.handheld.steer_mode;
        values.rumble = settings.handheld.rumble;
        values.handheldTheme = std::clamp(settings.handheld.handheld_theme, 0, 2);
        values.cheatsEnabled = settings.handheld.cheats_enabled;
        values.defaultMapZoomPercent = settings.handheld.default_map_zoom_percent;
        values.approachAttack = settings.handheld.approach_attack;
        values.enemyTurnSpeed = settings.handheld.enemy_turn_speed;
        values.healthBars = settings.handheld.health_bars;
        values.hitPreview = settings.handheld.hit_preview;
        values.rangePreview = settings.handheld.range_preview;
        values.combatAuto = settings.handheld.combat_auto;
        values.areaLoot = settings.handheld.area_loot;
        values.autoReloadPrompt = settings.handheld.auto_reload_prompt;
        values.visitedDialogDim = settings.handheld.visited_dialog_dim;
        values.autosaveRing = settings.handheld.autosave_ring;
        values.touchWalkConfirm = settings.handheld.touch_walk_confirm;
        values.endTurnConfirm = settings.handheld.end_turn_confirm;
        values.rightStickSensitivity = settings.handheld.right_stick_sensitivity;
        values.cameraFollowMode = settings.handheld.camera_follow_mode;
        values.touchHudOpacity = settings.handheld.touch_hud_opacity;
        values.combatAutoStyle = settings.handheld.combat_auto_style;
        values.activeSearchPulse = settings.handheld.active_search_pulse;
        values.quickLootPopup = settings.handheld.quick_loot_popup;
        values.tapDisambiguator = settings.handheld.tap_disambiguator;
        values.customWheelSlots = settings.handheld.custom_wheel_slots;
        values.partyPortraitStrip = settings.handheld.party_portrait_strip;
        values.lockTrapAssist = settings.handheld.lock_trap_assist;
        values.dialogQuickBar = settings.handheld.dialog_quick_bar;
        values.dialogFontTier = settings.handheld.dialog_font_tier;
        values.idlePowerSaver = settings.handheld.idle_power_saver;
        values.automapRichMarkers = settings.handheld.automap_rich_markers;
        values.hudMinimap = settings.handheld.hud_minimap;
        values.hudMinimapSize = settings.handheld.hud_minimap_size;
        values.hudPreset = settings.handheld.hud_preset;
        values.partyStripCollapsed = settings.handheld.party_strip_collapsed;
        values.itemLockJunk = settings.handheld.item_lock_junk;
        values.combatMoveUndo = settings.handheld.combat_move_undo;
        values.worldmapSpeedCtrl = settings.handheld.worldmap_speed_ctrl;
        values.loadoutPresetsEnabled = settings.handheld.loadout_presets_enabled;
        values.lanSaveTransfer = settings.handheld.lan_save_transfer;
        return values;
    }

    // The game's window's defaults; ours are the settings' own.
    Values defaultValues()
    {
        Values values;
        values.preferences = preferencesGetDefaults();
        values.allAnimations = EnhancementSettings().combat_speed_all_animations;
        values.mainMenuContinue = EnhancementSettings().main_menu_continue;
        values.worldmapFollow = EnhancementSettings().worldmap_follow_party;
        values.tacticalView = EnhancementSettings().tactical_view;
        values.combatEndButtonsBySituation = EnhancementSettings().combat_end_buttons_by_situation;
        values.doorsWhenNeeded = EnhancementSettings().doors_when_needed;
        values.doorTargetsBreakableOnly = EnhancementSettings().door_targets_breakable_only;
        values.noPartyMemberTargets = EnhancementSettings().no_party_member_targets;
        values.saveCompatibility = EnhancementSettings().save_compatibility;
        values.barterUnitPrice = EnhancementSettings().barter_unit_price;
        values.highlightContainers = EnhancementSettings().highlight_containers;
        values.highlightCorpses = EnhancementSettings().highlight_corpses;
        values.highlightHiddenItems = EnhancementSettings().highlight_hidden_items;
        values.interfaceSize = TouchSettings().hud_scale;
        values.gameTextSize = TouchSettings().game_text_scale;
        values.windows = TouchSettings().windows;
        values.layout = TouchSettings().layout;
        values.windowsTapOutside = TouchSettings().windows_tap_outside;
        values.font = TouchSettings().font;
        values.mapFilter = WorldViewSettings().filter;
        QolSettings qol;
        values.autoOpenDoors = qol.auto_open_doors;
        values.walkWhenSneaking = qol.walk_when_sneaking;
        values.fastAmmoLoad = qol.fast_ammo_load;
        values.partyTradeFromMenu = qol.party_trade_from_menu;
        values.partyLootAndBarter = qol.party_loot_and_barter;
        UISettings ui;
        values.partyMemberExtraInfo = ui.party_member_extra_info;
        values.karmaChanges = ui.display_karma_changes;
        values.scrollLimit = !ui.ignore_scroll_limit;
        values.bonusDamage = ui.display_bonus_damage;
        values.quickSaves = kDefaultQuickSaves;
        HandheldSettings hh;
        values.abxySwap = hh.abxy_swap;
        values.buttonStyle = hh.button_style;
        values.steerMode = hh.steer_mode;
        values.rumble = hh.rumble;
        values.handheldTheme = std::clamp(hh.handheld_theme, 0, 2);
        values.cheatsEnabled = hh.cheats_enabled;
        values.defaultMapZoomPercent = hh.default_map_zoom_percent;
        values.approachAttack = hh.approach_attack;
        values.enemyTurnSpeed = hh.enemy_turn_speed;
        values.healthBars = hh.health_bars;
        values.hitPreview = hh.hit_preview;
        values.rangePreview = hh.range_preview;
        values.combatAuto = hh.combat_auto;
        values.areaLoot = hh.area_loot;
        values.autoReloadPrompt = hh.auto_reload_prompt;
        values.visitedDialogDim = hh.visited_dialog_dim;
        values.autosaveRing = hh.autosave_ring;
        values.touchWalkConfirm = hh.touch_walk_confirm;
        values.endTurnConfirm = hh.end_turn_confirm;
        values.rightStickSensitivity = hh.right_stick_sensitivity;
        values.cameraFollowMode = hh.camera_follow_mode;
        values.touchHudOpacity = hh.touch_hud_opacity;
        values.combatAutoStyle = hh.combat_auto_style;
        values.activeSearchPulse = hh.active_search_pulse;
        values.quickLootPopup = hh.quick_loot_popup;
        values.tapDisambiguator = hh.tap_disambiguator;
        values.customWheelSlots = hh.custom_wheel_slots;
        values.partyPortraitStrip = hh.party_portrait_strip;
        values.lockTrapAssist = hh.lock_trap_assist;
        values.dialogQuickBar = hh.dialog_quick_bar;
        values.dialogFontTier = hh.dialog_font_tier;
        values.idlePowerSaver = hh.idle_power_saver;
        values.automapRichMarkers = hh.automap_rich_markers;
        values.hudMinimap = hh.hud_minimap;
        values.hudMinimapSize = hh.hud_minimap_size;
        values.hudPreset = hh.hud_preset;
        values.partyStripCollapsed = hh.party_strip_collapsed;
        values.itemLockJunk = hh.item_lock_junk;
        values.combatMoveUndo = hh.combat_move_undo;
        values.worldmapSpeedCtrl = hh.worldmap_speed_ctrl;
        values.loadoutPresetsEnabled = hh.loadout_presets_enabled;
        values.lanSaveTransfer = hh.lan_save_transfer;
        return values;
    }

    void applyHandheldValues(const Values& values)
    {
        settings.handheld.abxy_swap = values.abxySwap;
        settings.handheld.button_style = values.buttonStyle;
        settings.handheld.steer_mode = values.steerMode;
        settings.handheld.rumble = values.rumble;
        settings.handheld.handheld_theme = std::clamp(values.handheldTheme, 0, 2);
        settings.handheld.cheats_enabled = values.cheatsEnabled;
        settings.handheld.default_map_zoom_percent = values.defaultMapZoomPercent;
        settings.handheld.approach_attack = values.approachAttack;
        settings.handheld.enemy_turn_speed = values.enemyTurnSpeed;
        settings.handheld.health_bars = values.healthBars;
        settings.handheld.hit_preview = values.hitPreview;
        settings.handheld.range_preview = values.rangePreview;
        settings.handheld.combat_auto = values.combatAuto;
        settings.handheld.area_loot = values.areaLoot;
        settings.handheld.auto_reload_prompt = values.autoReloadPrompt;
        settings.handheld.visited_dialog_dim = values.visitedDialogDim;
        settings.handheld.autosave_ring = values.autosaveRing;
        settings.handheld.touch_walk_confirm = values.touchWalkConfirm;
        settings.handheld.end_turn_confirm = values.endTurnConfirm;
        settings.handheld.right_stick_sensitivity = values.rightStickSensitivity;
        settings.handheld.camera_follow_mode = std::clamp(values.cameraFollowMode, 0, 2);
        settings.handheld.touch_hud_opacity = values.touchHudOpacity;
        settings.handheld.combat_auto_style = values.combatAutoStyle;
        settings.handheld.active_search_pulse = values.activeSearchPulse;
        settings.handheld.quick_loot_popup = values.quickLootPopup;
        settings.handheld.tap_disambiguator = values.tapDisambiguator;
        settings.handheld.custom_wheel_slots = values.customWheelSlots;
        settings.handheld.party_portrait_strip = values.partyPortraitStrip;
        settings.handheld.lock_trap_assist = values.lockTrapAssist;
        settings.handheld.dialog_quick_bar = values.dialogQuickBar;
        settings.handheld.dialog_font_tier = values.dialogFontTier;
        settings.handheld.idle_power_saver = values.idlePowerSaver;
        settings.handheld.automap_rich_markers = values.automapRichMarkers;
        settings.handheld.hud_minimap = values.hudMinimap;
        settings.handheld.hud_minimap_size = values.hudMinimapSize;
        settings.handheld.hud_preset = values.hudPreset;
        settings.handheld.party_strip_collapsed = values.partyStripCollapsed;
        settings.handheld.item_lock_junk = values.itemLockJunk;
        settings.handheld.combat_move_undo = values.combatMoveUndo;
        settings.handheld.worldmap_speed_ctrl = values.worldmapSpeedCtrl;
        settings.handheld.loadout_presets_enabled = values.loadoutPresetsEnabled;
        settings.handheld.lan_save_transfer = values.lanSaveTransfer;
    }

    void applyHandheldRowSetting(int textId, const Values& values)
    {
        if (textId == kTextGameTextSize) {
            settings.touch.game_text_scale = values.gameTextSize;
        } else if (textId == kTextFont) {
            settings.touch.font = values.font;
        } else if (textId == 1680) {
            settings.touch.hud_scale = values.interfaceSize;
            muiInvalidateLayout();
        } else {
            applyHandheldValues(values);
        }
    }

    void syncHandheldApplied(Values& applied, const Values& edited)
    {
        applied.interfaceSize = edited.interfaceSize;
        applied.gameTextSize = edited.gameTextSize;
        applied.font = edited.font;
        applied.abxySwap = edited.abxySwap;
        applied.buttonStyle = edited.buttonStyle;
        applied.steerMode = edited.steerMode;
        applied.rumble = edited.rumble;
        applied.handheldTheme = edited.handheldTheme;
        applied.cheatsEnabled = edited.cheatsEnabled;
        applied.defaultMapZoomPercent = edited.defaultMapZoomPercent;
        applied.approachAttack = edited.approachAttack;
        applied.enemyTurnSpeed = edited.enemyTurnSpeed;
        applied.healthBars = edited.healthBars;
        applied.hitPreview = edited.hitPreview;
        applied.rangePreview = edited.rangePreview;
        applied.combatAuto = edited.combatAuto;
        applied.areaLoot = edited.areaLoot;
        applied.autoReloadPrompt = edited.autoReloadPrompt;
        applied.visitedDialogDim = edited.visitedDialogDim;
        applied.autosaveRing = edited.autosaveRing;
        applied.touchWalkConfirm = edited.touchWalkConfirm;
        applied.endTurnConfirm = edited.endTurnConfirm;
        applied.rightStickSensitivity = edited.rightStickSensitivity;
        applied.cameraFollowMode = edited.cameraFollowMode;
        applied.touchHudOpacity = edited.touchHudOpacity;
        applied.combatAutoStyle = edited.combatAutoStyle;
        applied.activeSearchPulse = edited.activeSearchPulse;
        applied.quickLootPopup = edited.quickLootPopup;
        applied.tapDisambiguator = edited.tapDisambiguator;
        applied.customWheelSlots = edited.customWheelSlots;
        applied.partyPortraitStrip = edited.partyPortraitStrip;
        applied.lockTrapAssist = edited.lockTrapAssist;
        applied.dialogQuickBar = edited.dialogQuickBar;
        applied.dialogFontTier = edited.dialogFontTier;
        applied.idlePowerSaver = edited.idlePowerSaver;
        applied.automapRichMarkers = edited.automapRichMarkers;
        applied.hudMinimap = edited.hudMinimap;
        applied.hudMinimapSize = edited.hudMinimapSize;
        applied.hudPreset = edited.hudPreset;
        applied.partyStripCollapsed = edited.partyStripCollapsed;
        applied.itemLockJunk = edited.itemLockJunk;
        applied.combatMoveUndo = edited.combatMoveUndo;
        applied.worldmapSpeedCtrl = edited.worldmapSpeedCtrl;
        applied.loadoutPresetsEnabled = edited.loadoutPresetsEnabled;
        applied.lanSaveTransfer = edited.lanSaveTransfer;
    }

    void applyHudPresetValues(Values& values, int preset)
    {
        int clamped = std::clamp(preset, 0, 2);
        values.hudPreset = clamped;
        switch (clamped) {
        case 0: // Classic Clean
            values.hudMinimap = false;
            values.partyPortraitStrip = false;
            values.quickLootPopup = false;
            values.autoReloadPrompt = false;
            break;
        case 1: // Handheld Ergonomic (default)
            values.hudMinimap = true;
            values.hudMinimapSize = 0;
            values.partyPortraitStrip = true;
            values.partyStripCollapsed = true;
            values.quickLootPopup = true;
            values.lockTrapAssist = true;
            values.tapDisambiguator = true;
            break;
        case 2: // Tablet Full
            values.hudMinimap = true;
            values.hudMinimapSize = 1;
            values.partyPortraitStrip = true;
            values.partyStripCollapsed = false;
            values.quickLootPopup = true;
            values.lockTrapAssist = true;
            break;
        }
    }

    // Lines for the confirmation of [values]' number of quick saves: quick
    // saves becoming permanent, the quick save button opening the save
    // screen; none - nothing to confirm.
    std::vector<std::string> quickSavesWarning(const Values& values)
    {
        std::vector<std::string> lines;
        int current = lsgQuickSaveCount();
        if (values.quickSaves == current) {
            return lines;
        }

        int over = lsgQuickSavesOverCount(values.quickSaves);
        char text[512];
        if (over > 0) {
            snprintf(text, sizeof(text), values.quickSaves == 0 ? muiText(kTextQuickSavesAll, "All quick saves (%d) become permanent and stay where they are in the list.") : muiText(kTextQuickSavesOldest, "The oldest quick saves (%d) become permanent: they stay where they are in the list but are no longer replaced by new ones."),
                over);
            lines.push_back(text);
        }
        if (values.quickSaves == 0 && current > 0) {
            lines.push_back(muiText(kTextQuickSavesButton, "The quick save button will open the save screen, like a manual save."));
        }
        return lines;
    }

    // Asks to apply [values] ([always] - even when nothing needs a warning,
    // leaving the screen); the quick saves' warning is in the question.
    bool confirmApply(const Values& values, bool always)
    {
        std::vector<std::string> lines = quickSavesWarning(values);
        if (lines.empty() && !always) {
            return true;
        }

        std::vector<const char*> body;
        for (const std::string& line : lines) {
            body.push_back(line.c_str());
        }
        return showDialogBox(muiText(kTextApplyTitle, "Apply the changes?"), body.empty() ? nullptr : body.data(), static_cast<int>(body.size()), 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) != 0;
    }

    // Sets [values] as the game's window's Done does, then this port's and
    // CE's settings; all written to fallout2.cfg. Asked first
    // (`confirmApply`).
    bool applyValues(const Values& values)
    {
        const Values previous = currentValues();
#ifdef __EMSCRIPTEN__
        const int previousSession = lsgSessionLoadSlot();
        const bool persistQuickRange = false; // The final settings commit owns the whole Apply.
#else
        const bool persistQuickRange = true;
#endif
        // The saves rearranged first: the setting is written only when they
        // are (`lsgSetQuickSaveCount`).
        if (values.quickSaves != lsgQuickSaveCount() && !lsgSetQuickSaveCount(values.quickSaves, persistQuickRange)) {
            soundPlayFile("iisxxxx1");
            const char* body[] = { muiText(kTextQuickSavesFailed, "Could not rearrange the quick saves, their number stays.") };
            showDialogBox(muiText(kTextQuickSaves, "Quick saves"), body, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, 0);
#ifdef __EMSCRIPTEN__
            return false;
#endif
        }

        const auto applyPort = [](const Values& values) {
            settings.enhancements.combat_speed_all_animations = values.allAnimations;
            settings.enhancements.main_menu_continue = values.mainMenuContinue;
            settings.enhancements.worldmap_follow_party = values.worldmapFollow;
            settings.enhancements.tactical_view = values.tacticalView;
            settings.enhancements.combat_end_buttons_by_situation = values.combatEndButtonsBySituation;
            settings.enhancements.doors_when_needed = values.doorsWhenNeeded;
            settings.enhancements.door_targets_breakable_only = values.doorTargetsBreakableOnly;
            settings.enhancements.no_party_member_targets = values.noPartyMemberTargets;
            settings.enhancements.save_compatibility = values.saveCompatibility;
            settings.enhancements.barter_unit_price = values.barterUnitPrice;
            settings.enhancements.highlight_containers = values.highlightContainers;
            settings.enhancements.highlight_corpses = values.highlightCorpses;
            settings.enhancements.highlight_hidden_items = values.highlightHiddenItems;
            settings.touch.hud_scale = values.interfaceSize;
            settings.touch.game_text_scale = values.gameTextSize;
            settings.touch.windows = values.windows;
            settings.touch.layout = values.layout;
            settings.touch.windows_tap_outside = values.windowsTapOutside;
            // The text is made again in it (`muiTextWidth`, `muiDrawText`).
            settings.touch.font = values.font;
            settings.world_view.filter = values.mapFilter;
            worldViewSetFilter(values.mapFilter);
            settings.qol.auto_open_doors = values.autoOpenDoors;
            settings.qol.walk_when_sneaking = values.walkWhenSneaking;
            settings.qol.fast_ammo_load = values.fastAmmoLoad;
            settings.qol.party_trade_from_menu = values.partyTradeFromMenu;
            settings.qol.party_loot_and_barter = values.partyLootAndBarter;
            settings.ui.party_member_extra_info = values.partyMemberExtraInfo;
            // Both read when shown (the karma message, the damage line), so they
            // apply at once.
            settings.ui.display_karma_changes = values.karmaChanges;
            settings.ui.display_bonus_damage = values.bonusDamage;
            // At once, as the map's loading sets it (map.cc).
            settings.ui.ignore_scroll_limit = !values.scrollLimit;
            if (values.scrollLimit) {
                tileScrollLimitingEnable();
            } else {
                tileScrollLimitingDisable();
            }
            applyHandheldValues(values);
        };
        applyPort(values);

        // Writes the settings file too.
        if (!preferencesApply(values.preferences)) {
            applyPort(previous);
#ifdef __EMSCRIPTEN__
            if (previous.quickSaves != values.quickSaves) lsgWebRestoreQuickRange(previous.quickSaves, previousSession);
#endif
            settingsWriteToConfig();
            muiNotify(muiText(433, "Could not save this setting."), MuiNoticeKind::Warning);
            return false;
        }
        settingsSave();
        return true;
    }

    enum class Section {
        Game,
        Combat,
        Sound,
        Display,
        // The game's files and saves (Android: the app's import screen):
        // actions, not settings - no apply or reset there.
        Files,
        // Version, notices, the source and the licenses.
        About,
        // 5 Handheld Control Center tabs (OPBASE mechanical panel).
        HandheldControls,
        HandheldKeymap,
        HandheldDisplay,
        HandheldCombat,
        HandheldMods,
        Count,
    };

    // What the "Game files" section's buttons do.
    enum class FilesAction {
        None,
        ReplaceGame,
        ImportSaves,
        ExportSaves,
        LanQrSaves,
        DeleteSaves,
        OpenCheats,
    };

    // The section is there on Android (the app's import screen does the
    // work); elsewhere for automated tests only.
    bool gameFilesAvailable()
    {
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
        return true;
#else
        return devAutotestIsEnabled();
#endif
    }

    // Opens the app's import screen ([mode]: ImportActivity's; null -
    // replacing the game, the app closes this game then: MainActivity).
    void openGameFiles(const char* mode)
    {
#ifdef __ANDROID__
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
        if (env == nullptr || activity == nullptr) {
            return;
        }
        jclass activityClass = env->GetObjectClass(activity);
        jmethodID method = env->GetMethodID(activityClass, "openGameFiles", "(Ljava/lang/String;)V");
        if (method != nullptr) {
            jstring value = mode != nullptr ? env->NewStringUTF(mode) : nullptr;
            env->CallVoidMethod(activity, method, value);
            if (value != nullptr) {
                env->DeleteLocalRef(value);
            }
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(activityClass);
        env->DeleteLocalRef(activity);
#elif defined(__EMSCRIPTEN__)
        webOpenGameFiles(mode);
        _game_user_wants_to_quit = GAME_QUIT_REQUEST_EXIT;
#else
        debugPrint("game files: %s\n", mode != nullptr ? mode : "replace game");
#endif
    }

    enum class RowKind {
        Header,
        Choice,
        Toggle,
        Slider,
        Action,
    };

    // Where a setting comes from: the game's window, Fallout 2 CE, this port.
    enum class Origin {
        Game,
        Ce,
        Port,
    };

    // Sample played when a volume slider is let go.
    enum class Sample {
        None,
        SoundEffect,
        Speech,
    };

    // A setting on the screen: its value as a number (choice index, 0/1,
    // slider value) read from and written to `Values`.
    struct Row {
        Section section;
        RowKind kind;
        int textId;
        const char* fallback;
        Origin origin = Origin::Game;
        int noteId = -1;
        const char* noteFallback = nullptr;
        std::function<std::pair<int, const char*>(const Values&)> dynamicNote;
        // Action row button.
        int actionButtonTextId = -1;
        const char* actionButtonFallback = nullptr;
        FilesAction filesAction = FilesAction::None;
        // Choice: labels (OPTIONS.MSG, or ce.msg with `optionsFromCe`, or `customOptions`).
        std::vector<int> options;
        bool optionsFromCe = false;
        std::vector<const char*> optionFallbacks = {};
        std::vector<const char*> customOptions;
        // Slider range and its value as text.
        float minValue = 0.0f;
        float maxValue = 1.0f;
        std::function<std::string(float)> format;
        Sample sample = Sample::None;
        std::function<float(const Values&)> get;
        std::function<void(Values&, float)> set;
        // Shown only for these values (none - always).
        std::function<bool(const Values&)> shown;
    };

    std::string percentText(float value, float minValue, float maxValue)
    {
        char text[16];
        snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround((value - minValue) * 100.0f / (maxValue - minValue))));
        return text;
    }

    std::vector<Row> makeRows()
    {
        std::vector<Row> rows;

        auto choice = [&](Section section, int textId, const char* fallback, std::vector<int> options, int PreferenceValues::*field) {
            Row row { section, RowKind::Choice, textId, fallback };
            row.options = options;
            row.get = [field](const Values& values) { return static_cast<float>(values.preferences.*field); };
            row.set = [field](Values& values, float value) { values.preferences.*field = static_cast<int>(value); };
            rows.push_back(row);
        };

        // Off / on of the game's window (OPTIONS.MSG labels in that order).
        auto preferenceToggle = [&](Section section, int textId, const char* fallback, int PreferenceValues::*field) {
            Row row { section, RowKind::Toggle, textId, fallback };
            row.get = [field](const Values& values) { return static_cast<float>(values.preferences.*field); };
            row.set = [field](Values& values, float value) { values.preferences.*field = value != 0.0f ? 1 : 0; };
            rows.push_back(row);
        };

        auto toggle = [&](Section section, int textId, const char* fallback, Origin origin, bool Values::*field) {
            Row row { section, RowKind::Toggle, textId, fallback, origin };
            row.get = [field](const Values& values) { return values.*field ? 1.0f : 0.0f; };
            row.set = [field](Values& values, float value) { values.*field = value != 0.0f; };
            rows.push_back(row);
        };

        auto volume = [&](int textId, const char* fallback, int PreferenceValues::*field, Sample sample) {
            Row row { Section::Sound, RowKind::Slider, textId, fallback };
            row.minValue = 0.0f;
            row.maxValue = static_cast<float>(VOLUME_MAX);
            row.format = [](float value) { return percentText(value, 0.0f, static_cast<float>(VOLUME_MAX)); };
            row.sample = sample;
            row.get = [field](const Values& values) { return static_cast<float>(values.preferences.*field); };
            row.set = [field](Values& values, float value) { values.preferences.*field = static_cast<int>(std::lround(value)); };
            rows.push_back(row);
        };

        auto header = [&](Section section, int textId, const char* fallback) {
            rows.push_back({ section, RowKind::Header, textId, fallback });
        };

        // Game.
        choice(Section::Game, kTextGameDifficulty, "Game difficulty", { kMessageEasy, kMessageNormal, kMessageHard }, &PreferenceValues::gameDifficulty);
        choice(Section::Game, kTextViolenceLevel, "Violence level", { kMessageNone, kMessageMinimal, kMessageNormal, kMessageMaximumBlood }, &PreferenceValues::violenceLevel);
        choice(Section::Game, kTextRunning, "Running", { kMessageNormal, kMessageAlways }, &PreferenceValues::running);
        header(Section::Game, kTextGroupText, "Text");
        preferenceToggle(Section::Game, kTextSubtitles, "Subtitles", &PreferenceValues::subtitles);
        preferenceToggle(Section::Game, kTextLanguageFilter, "Language filter", &PreferenceValues::languageFilter);
        {
            // The window's knob: slow (6 s) at the left, faster (1 s) right.
            Row row { Section::Game, RowKind::Slider, kTextTextDelay, "Text delay" };
            row.minValue = 1.0f;
            row.maxValue = 6.0f;
            row.format = [](float value) {
                char text[32];
                snprintf(text, sizeof(text), "%.1f %s", 7.0f - value, muiText(kTextSeconds, "s"));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(7.0 - values.preferences.textBaseDelay); };
            row.set = [](Values& values, float value) { values.preferences.textBaseDelay = std::round((7.0 - value) * 10.0) / 10.0; };
            rows.push_back(row);
        }
        {
            Row row { Section::Game, RowKind::Toggle, kTextKarmaChanges, "Karma change messages", Origin::Ce, kTextKarmaChangesNote, "In the log: \"You gained 5 karma.\"" };
            row.get = [](const Values& values) { return values.karmaChanges ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.karmaChanges = value != 0.0f; };
            rows.push_back(row);
        }
        header(Section::Game, kTextGroupSaves, "Saves");
        {
            Row row { Section::Game, RowKind::Toggle, kTextMainMenuContinue, "Continue in the main menu", Origin::Port, kTextMainMenuContinueNote, "Loads the save made last" };
            row.get = [](const Values& values) { return values.mainMenuContinue ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.mainMenuContinue = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Game, RowKind::Toggle, kTextSaveCompatibility, "Save compatibility", Origin::Port, kTextSaveCompatibilityNote, "Marks saves made with other game files or mods" };
            row.get = [](const Values& values) { return values.saveCompatibility ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.saveCompatibility = value != 0.0f; };
            rows.push_back(row);
        }
        {
            // sfall's AutoQuickSave pages: 0-10 of 10 slots.
            Row row { Section::Game, RowKind::Slider, kTextQuickSaves, "Quick saves", Origin::Ce, kTextQuickSavesNote, "The oldest are replaced by new ones. Of 1000 places the rest are for manual saves" };
            row.minValue = 0.0f;
            row.maxValue = 100.0f;
            row.format = [](float value) {
                int count = static_cast<int>(std::lround(value));
                return count == 0 ? std::string(muiText(kTextQuickSavesOff, "Off")) : std::to_string(count);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.quickSaves); };
            row.set = [](Values& values, float value) { values.quickSaves = static_cast<int>(std::lround(value / 10.0f)) * 10; };
            rows.push_back(row);
        }
        header(Section::Game, kTextConvenience, "Convenience");
        {
            // One row for doors on the way: CE's [qol] auto_open_doors (doors
            // without scripts, any way) and the port's [enhancements]
            // doors_when_needed (any door, when there's no way around), on
            // and off together. On if either is (a config of CE's).
            Row row { Section::Game, RowKind::Toggle, kTextDoorsWhenNeeded, "Open doors on the way", Origin::Port, kTextDoorsWhenNeededNote, "Out of combat, as a tap on the door would" };
            row.get = [](const Values& values) { return values.doorsWhenNeeded || values.autoOpenDoors ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) {
                values.doorsWhenNeeded = value != 0.0f;
                values.autoOpenDoors = value != 0.0f;
            };
            rows.push_back(row);
        }
        toggle(Section::Game, kTextWalkWhenSneaking, "Walk instead of leaving sneak", Origin::Ce, &Values::walkWhenSneaking);
        toggle(Section::Game, kTextFastAmmoLoad, "Fast ammo loading", Origin::Ce, &Values::fastAmmoLoad);
        {
            Row row { Section::Game, RowKind::Toggle, kTextBarterUnitPrice, "Unit prices when trading", Origin::Port, kTextBarterUnitPriceNote, "Top right of an item: the price of one in this deal" };
            row.get = [](const Values& values) { return values.barterUnitPrice ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.barterUnitPrice = value != 0.0f; };
            rows.push_back(row);
        }
        header(Section::Game, kTextPartyMembers, "Party members");
        toggle(Section::Game, kTextPartyTradeFromMenu, "Trade from the action menu", Origin::Ce, &Values::partyTradeFromMenu);
        toggle(Section::Game, kTextPartyLootAndBarter, "Their items when looting and bartering", Origin::Ce, &Values::partyLootAndBarter);
        toggle(Section::Game, kTextPartyMemberExtraInfo, "Level, AC and addictions in control", Origin::Ce, &Values::partyMemberExtraInfo);

        // Combat.
        choice(Section::Combat, kTextCombatDifficulty, "Combat difficulty", { kMessageWimpy, kMessageNormal, kMessageRough }, &PreferenceValues::combatDifficulty);
        header(Section::Combat, kTextGroupSpeed, "Speed");
        {
            Row row { Section::Combat, RowKind::Slider, kTextCombatSpeed, "Combat speed" };
            row.minValue = 0.0f;
            row.maxValue = 50.0f;
            row.format = [](float value) { return percentText(value, 0.0f, 50.0f); };
            row.get = [](const Values& values) { return static_cast<float>(values.preferences.combatSpeed); };
            row.set = [](Values& values, float value) { values.preferences.combatSpeed = static_cast<int>(std::lround(value)); };
            rows.push_back(row);
        }
        preferenceToggle(Section::Combat, kTextPlayerSpeedup, "Player speedup", &PreferenceValues::playerSpeedup);
        {
            Row row { Section::Combat, RowKind::Toggle, kTextAllAnimations, "All combat animations faster", Origin::Port, kTextAllAnimationsNote, "Running, attacks, hits and their sounds, up to 2x" };
            row.get = [](const Values& values) { return values.allAnimations ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.allAnimations = value != 0.0f; };
            rows.push_back(row);
        }
        header(Section::Combat, kTextGroupOnScreen, "On screen");
        {
            Row row { Section::Combat, RowKind::Toggle, kTextTacticalView, "Tactical view", Origin::Port, kTextTacticalViewNote, "Combat button: see-through figures, tiles and where you can walk" };
            row.get = [](const Values& values) { return values.tacticalView ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.tacticalView = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Combat, RowKind::Toggle, kTextDoorTargets, "Only doors that can break are targets", Origin::Port, kTextDoorTargetsNote, "Off: also doors that react to a hit, such as calling guards" };
            row.get = [](const Values& values) { return values.doorTargetsBreakableOnly ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.doorTargetsBreakableOnly = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Combat, RowKind::Toggle, kTextPartyTargets, "Party members aren't targets", Origin::Port, kTextPartyTargetsNote, "Off: a tap can pick a party member as a target, as on the PC" };
            row.get = [](const Values& values) { return values.noPartyMemberTargets ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.noPartyMemberTargets = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Combat, RowKind::Toggle, kTextCombatEndButtons, "End turn and End combat by situation", Origin::Port, kTextCombatEndButtonsNote, "End combat only where it may work; off: both always" };
            row.get = [](const Values& values) { return values.combatEndButtonsBySituation ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.combatEndButtonsBySituation = value != 0.0f; };
            rows.push_back(row);
        }
        choice(Section::Combat, kTextTargetHighlight, "Target highlight", { kMessageOff, kMessageOn, kMessageTargetingOnly }, &PreferenceValues::targetHighlight);
        {
            Row row { Section::Combat, RowKind::Toggle, kTextBonusDamage, "Bonus damage in the stats", Origin::Ce, kTextBonusDamageNote, "Weapon damage with the bonus damage perks" };
            row.get = [](const Values& values) { return values.bonusDamage ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.bonusDamage = value != 0.0f; };
            rows.push_back(row);
        }

        header(Section::Combat, kTextGroupMessages, "Messages");
        preferenceToggle(Section::Combat, kTextCombatLooks, "Combat looks", &PreferenceValues::combatLooks);
        choice(Section::Combat, kTextCombatMessages, "Combat messages", { kMessageVerbose, kMessageBrief }, &PreferenceValues::combatMessages);
        preferenceToggle(Section::Combat, kTextCombatTaunts, "Combat taunts", &PreferenceValues::combatTaunts);
        // Sound.
        volume(kTextMasterVolume, "Master volume", &PreferenceValues::masterVolume, Sample::SoundEffect);
        volume(kTextMusicVolume, "Music and movies", &PreferenceValues::musicVolume, Sample::None);
        volume(kTextSoundEffectsVolume, "Sound effects", &PreferenceValues::soundEffectsVolume, Sample::SoundEffect);
        volume(kTextSpeechVolume, "Speech", &PreferenceValues::speechVolume, Sample::Speech);

        // Display.
        {
            Row row { Section::Display, RowKind::Slider, kTextBrightness, "Brightness" };
            row.minValue = 1.0f;
            row.maxValue = 1.17999267578125f;
            row.format = [](float value) { return percentText(value, 1.0f, 1.17999267578125f); };
            row.get = [](const Values& values) { return static_cast<float>(values.preferences.brightness); };
            row.set = [](Values& values, float value) { values.preferences.brightness = value; };
            rows.push_back(row);
        }
        preferenceToggle(Section::Display, kTextItemHighlight, "Item highlight", &PreferenceValues::itemHighlight);
        {
            Row row { Section::Display, RowKind::Toggle, kTextHighlightContainers, "Highlight button: containers", Origin::Port, kTextHighlightContainersNote, "Chests, boxes and remains you can search" };
            row.get = [](const Values& values) { return values.highlightContainers ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.highlightContainers = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Toggle, kTextHighlightCorpses, "Highlight button: corpses", Origin::Port, kTextHighlightCorpsesNote, "The dead you can search" };
            row.get = [](const Values& values) { return values.highlightCorpses ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.highlightCorpses = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Toggle, kTextHighlightHiddenItems, "Highlight button: hidden things", Origin::Port, kTextHighlightHiddenItemsNote, "Things the game doesn't highlight but you can pick up" };
            row.get = [](const Values& values) { return values.highlightHiddenItems ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.highlightHiddenItems = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Toggle, kTextScrollLimit, "View limited around the hero", Origin::Ce, kTextScrollLimitNote, "As in the original: the map can't be moved more than a screen away from the hero" };
            row.get = [](const Values& values) { return values.scrollLimit ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.scrollLimit = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Choice, kTextMapFilter, "Map smoothing", Origin::Port };
            row.options = { kTextFilterNearest, kTextFilterLinear, kTextFilterSharp };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Pixels", "Smooth", "Sharp" };
            row.get = [](const Values& values) { return static_cast<float>(values.mapFilter); };
            row.set = [](Values& values, float value) { values.mapFilter = static_cast<int>(value); };
            rows.push_back(row);
        }

        header(Section::Display, kTextGroupInterface, "Interface");
        {
            Row row { Section::Display, RowKind::Choice, kTextFont, "Font", Origin::Port, kTextFontNote, "Classic: the game's dialog font redrawn" };
            row.options = { kTextFontClassic, kTextFontModern };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Classic", "Modern" };
            row.get = [](const Values& values) { return static_cast<float>(values.font); };
            row.set = [](Values& values, float value) { values.font = static_cast<int>(value); };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Slider, kTextInterfaceSize, "Interface size", Origin::Port };
            row.minValue = static_cast<float>(kInterfaceSizeMin);
            row.maxValue = static_cast<float>(kInterfaceSizeMax);
            row.format = [](float value) {
                char text[16];
                snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value)));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.interfaceSize); };
            row.set = [](Values& values, float value) { values.interfaceSize = static_cast<int>(std::lround(value / 5.0f) * 5); };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Slider, kTextGameTextSize, "Game text size", Origin::Port, kTextGameTextSizeNote, "Chinese dialogue and message text" };
            row.minValue = 90.0f;
            row.maxValue = 160.0f;
            row.format = [](float value) {
                char text[16];
                snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value)));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.gameTextSize); };
            row.set = [](Values& values, float value) { values.gameTextSize = static_cast<int>(std::lround(value / 5.0f) * 5); };
            rows.push_back(row);
        }
        {
            // Every screen: phones can have windows too (a small UI size
            // gives the windows' roomy layouts room).
            Row row { Section::Display, RowKind::Choice, kTextWindows, "Game screens", Origin::Port, kTextWindowsNote, "Auto: windows where there is room to spare" };
            row.options = { kTextWindowsAuto, kTextWindowsNever, kTextWindowsAlways };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Auto", "Full screen", "Windows" };
            row.get = [](const Values& values) { return static_cast<float>(values.windows); };
            row.set = [](Values& values, float value) { values.windows = static_cast<int>(value); };
            rows.push_back(row);
        }
        {
            // Only while screens are windows.
            Row row { Section::Display, RowKind::Toggle, kTextWindowsTapOutside, "Close windows by tapping outside", Origin::Port, kTextWindowsTapOutsideNote, "A tap on the world past a window closes it" };
            row.get = [](const Values& values) { return values.windowsTapOutside ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.windowsTapOutside = value != 0.0f; };
            row.shown = [](const Values& values) {
                // Auto: by the screen in the UI size being chosen.
                return muiScreenPlanFor(values.interfaceSize / 100.0f, values.windows, values.layout).windowed;
            };
            rows.push_back(row);
        }
        {
            // Separate from the frame: any of them in any (both Auto:
            // `muiScreenPlan`).
            Row row { Section::Display, RowKind::Choice, kTextLayout, "Screen layouts", Origin::Port, kTextLayoutNote, "Auto: by the screen's room and shape" };
            row.options = { kTextWindowsAuto, kTextLayoutPhone, kTextLayoutTablet };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Auto", "Phone", "Tablet" };
            row.get = [](const Values& values) { return static_cast<float>(values.layout); };
            row.set = [](Values& values, float value) { values.layout = static_cast<int>(value); };
            rows.push_back(row);
        }
        {
            Row row { Section::Display, RowKind::Toggle, kTextWorldmapFollow, "Camera follows the party on the world map", Origin::Port, kTextWorldmapFollowNote, "Moving the map pauses it until the next destination" };
            row.get = [](const Values& values) { return values.worldmapFollow ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.worldmapFollow = value != 0.0f; };
            rows.push_back(row);
        }

        // Handheld Tab 1: Gamepad & Controls (Protagonist Editor placed at Row 1 for 1-tap access)
        {
            Row row { Section::HandheldControls, RowKind::Toggle, 1710, "Enable Protagonist Editor", Origin::Port, 1711, "Off by default for purists; opens from Control Center or Pause Menu" };
            row.get = [](const Values& values) { return values.cheatsEnabled ? 1.0f : 0.0f; };
            row.set = [](Values& values, float value) { values.cheatsEnabled = value != 0.0f; };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldControls, RowKind::Action, 1712, "Protagonist Editor", Origin::Port };
            row.actionButtonTextId = 1713;
            row.actionButtonFallback = "Open Protagonist Editor";
            row.filesAction = FilesAction::OpenCheats;
            row.shown = [](const Values& values) { return values.cheatsEnabled; };
            rows.push_back(row);
        }
        toggle(Section::HandheldControls, 1444, "Swap A/B & X/Y (Switch Layout)", Origin::Port, &Values::abxySwap);
        {
            Row row { Section::HandheldControls, RowKind::Choice, 1445, "Button Prompt Icons", Origin::Port };
            row.options = { 1454, 1455 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Xbox Style", "Switch Style" };
            row.get = [](const Values& values) { return static_cast<float>(values.buttonStyle); };
            row.set = [](Values& values, float value) { values.buttonStyle = static_cast<int>(value); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldControls, RowKind::Choice, 1446, "Exploration Steer Mode", Origin::Port };
            row.options = { 1318, 1319 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Direct Move", "Hex Cursor" };
            row.get = [](const Values& values) { return static_cast<float>(values.steerMode); };
            row.set = [](Values& values, float value) { values.steerMode = static_cast<int>(value); };
            rows.push_back(row);
        }
        toggle(Section::HandheldControls, 1447, "Controller Vibration", Origin::Port, &Values::rumble);
        {
            Row row { Section::HandheldControls, RowKind::Slider, 1464, "Right Stick Sensitivity (%)", Origin::Port };
            row.minValue = 50.0f;
            row.maxValue = 200.0f;
            row.format = [](float value) {
                char text[16];
                snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value)));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.rightStickSensitivity); };
            row.set = [](Values& values, float value) { values.rightStickSensitivity = static_cast<int>(std::lround(value / 10.0f) * 10); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldControls, RowKind::Choice, 1754, "Exploration Camera Follow", Origin::Port, 1755, "Smoothly follow movement; yields immediately to manual pan" };
            row.options = { 1756, 1757, 1758 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Off", "Smooth Zone", "Center Lock" };
            row.get = [](const Values& values) { return static_cast<float>(values.cameraFollowMode); };
            row.set = [](Values& values, float value) { values.cameraFollowMode = std::clamp(static_cast<int>(value), 0, 2); };
            rows.push_back(row);
        }
        toggle(Section::HandheldControls, 1462, "Touch Walk Preview Confirm", Origin::Port, &Values::touchWalkConfirm);
        toggle(Section::HandheldControls, 1525, "Overlapping Tap Disambiguator", Origin::Port, &Values::tapDisambiguator);
        toggle(Section::HandheldControls, 1526, "Custom Tactics Wheel Slots", Origin::Port, &Values::customWheelSlots);
        toggle(Section::HandheldControls, 1571, "Item Lock & Junk Quick-Sell", Origin::Port, &Values::itemLockJunk);
        toggle(Section::HandheldControls, 1574, "3-Slot Equipment Loadout Presets", Origin::Port, &Values::loadoutPresetsEnabled);
        toggle(Section::HandheldControls, 1575, "LAN QR Wireless Save Transfer", Origin::Port, &Values::lanSaveTransfer);
#if !defined(__EMSCRIPTEN__)
        {
            Row row { Section::HandheldControls, RowKind::Action, 1604, "LAN QR Save Transfer", Origin::Port, 1605, "Scan QR on phone/PC browser over Wi-Fi to backup or upload saves" };
            row.actionButtonTextId = 1666;
            row.actionButtonFallback = "Open QR Save Server";
            row.filesAction = FilesAction::LanQrSaves;
            row.shown = [](const Values& values) { return values.lanSaveTransfer; };
            rows.push_back(row);
        }
#endif

        // Handheld Tab 2: 5.5" Display & Font
        {
            Row row { Section::HandheldDisplay, RowKind::Choice, 1675, "UI Visual Theme", Origin::Port, 1679, "Applies live across HUD, radial wheel, and all menus" };
            row.options = { 1676, 1677, 1678 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Classic", "1998 Industrial", "Pip-Boy CRT" };
            row.get = [](const Values& values) { return static_cast<float>(std::clamp(values.handheldTheme, 0, 2)); };
            row.set = [](Values& values, float value) { values.handheldTheme = std::clamp(static_cast<int>(value), 0, 2); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldDisplay, RowKind::Choice, 1680, "UI Scale Preset", Origin::Port, 1684, "Balances density and touch size for 3.5\"-4.5\" screens" };
            row.options = { 1681, 1682, 1683 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Compact (85%)", "Standard (100%)", "Large (115%)" };
            row.get = [](const Values& values) {
                if (values.interfaceSize <= 92) {
                    return 0.0f;
                }
                if (values.interfaceSize >= 108) {
                    return 2.0f;
                }
                return 1.0f;
            };
            row.set = [](Values& values, float value) {
                int idx = std::clamp(static_cast<int>(value), 0, 2);
                values.interfaceSize = (idx == 0) ? 85 : ((idx == 2) ? 115 : 100);
            };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldDisplay, RowKind::Choice, 1657, "HUD Complexity Preset", Origin::Port };
            row.options = { 1658, 1659, 1660 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Classic Clean", "Handheld Ergonomic", "Tablet Full" };
            row.dynamicNote = [](const Values& values) -> std::pair<int, const char*> {
                switch (std::clamp(values.hudPreset, 0, 2)) {
                case 0:
                    return { 1661, "Hide floating assists; keep core status & weapon bar only" };
                case 2:
                    return { 1663, "Medium radar & expanded party portrait strip for large screens" };
                case 1:
                default:
                    return { 1662, "Small radar, collapsed party badge & mutex interactive cards" };
                }
            };
            row.get = [](const Values& values) { return static_cast<float>(std::clamp(values.hudPreset, 0, 2)); };
            row.set = [](Values& values, float value) { applyHudPresetValues(values, static_cast<int>(value)); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldDisplay, RowKind::Slider, 1465, "Touch HUD Opacity (%)", Origin::Port };
            row.minValue = 30.0f;
            row.maxValue = 100.0f;
            row.format = [](float value) {
                char text[16];
                snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value)));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.touchHudOpacity); };
            row.set = [](Values& values, float value) { values.touchHudOpacity = static_cast<int>(std::lround(value / 5.0f) * 5); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldDisplay, RowKind::Slider, 1449, "Default Map Zoom (%)", Origin::Port };
            row.minValue = 100.0f;
            row.maxValue = 300.0f;
            row.format = [](float value) {
                char text[16];
                snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value)));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.defaultMapZoomPercent); };
            row.set = [](Values& values, float value) { values.defaultMapZoomPercent = static_cast<int>(std::lround(value / 5.0f) * 5); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldDisplay, RowKind::Slider, kTextGameTextSize, "Game text size", Origin::Port, kTextGameTextSizeNote, "Chinese dialogue and message text" };
            row.minValue = 90.0f;
            row.maxValue = 160.0f;
            row.format = [](float value) {
                char text[16];
                snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value)));
                return std::string(text);
            };
            row.get = [](const Values& values) { return static_cast<float>(values.gameTextSize); };
            row.set = [](Values& values, float value) { values.gameTextSize = static_cast<int>(std::lround(value / 5.0f) * 5); };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldDisplay, RowKind::Choice, kTextFont, "Font", Origin::Port, kTextFontNote, "Classic: the game's dialog font redrawn" };
            row.options = { kTextFontClassic, kTextFontModern };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Classic", "Modern" };
            row.get = [](const Values& values) { return static_cast<float>(values.font); };
            row.set = [](Values& values, float value) { values.font = static_cast<int>(value); };
            rows.push_back(row);
        }
        toggle(Section::HandheldDisplay, 1529, "Dialog Quick Font & History Bar", Origin::Port, &Values::dialogQuickBar);
        {
            Row row { Section::HandheldDisplay, RowKind::Choice, 1530, "Dialog Font Tier", Origin::Port };
            row.options = { 1531, 1532, 1533 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Standard", "Large", "Extra Large" };
            row.get = [](const Values& values) { return static_cast<float>(std::clamp(values.dialogFontTier, 0, 2)); };
            row.set = [](Values& values, float value) { values.dialogFontTier = static_cast<int>(value); };
            rows.push_back(row);
        }
        toggle(Section::HandheldDisplay, 1527, "Left-Edge Party Portrait Strip", Origin::Port, &Values::partyPortraitStrip);
        toggle(Section::HandheldDisplay, 1668, "Collapsed Party Badge", Origin::Port, &Values::partyStripCollapsed);
        toggle(Section::HandheldDisplay, 1536, "On-Screen HUD Minimap", Origin::Port, &Values::hudMinimap);
        {
            Row row { Section::HandheldDisplay, RowKind::Choice, 1537, "Minimap Size", Origin::Port };
            row.options = { 1538, 1539, 1540 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Small", "Medium", "Large" };
            row.get = [](const Values& values) { return static_cast<float>(std::clamp(values.hudMinimapSize, 0, 2)); };
            row.set = [](Values& values, float value) { values.hudMinimapSize = static_cast<int>(value); };
            rows.push_back(row);
        }
        toggle(Section::HandheldDisplay, 1535, "Rich Map Markers (Loot / Obj / NPC)", Origin::Port, &Values::automapRichMarkers);
        toggle(Section::HandheldDisplay, 1534, "Smart Idle Power Saver (30 FPS)", Origin::Port, &Values::idlePowerSaver);

        // Handheld Tab 3: Combat & Exploration Assist
        toggle(Section::HandheldCombat, 1340, "Approach & Attack", Origin::Port, &Values::approachAttack);
        {
            Row row { Section::HandheldCombat, RowKind::Choice, 1341, "Enemy Turn Speed", Origin::Port };
            row.customOptions = { "1x", "2x", "3x", "4x" };
            row.get = [](const Values& values) { return static_cast<float>(std::clamp(values.enemyTurnSpeed, 1, 4) - 1); };
            row.set = [](Values& values, float value) { values.enemyTurnSpeed = static_cast<int>(value) + 1; };
            rows.push_back(row);
        }
        {
            Row row { Section::HandheldCombat, RowKind::Choice, 1342, "Health Bars", Origin::Port };
            row.options = { 1456, 1457, 1458 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Off", "Bars Only", "Bars + Numbers" };
            row.get = [](const Values& values) { return static_cast<float>(values.healthBars); };
            row.set = [](Values& values, float value) { values.healthBars = static_cast<int>(value); };
            rows.push_back(row);
        }
        toggle(Section::HandheldCombat, 1343, "Hit Preview", Origin::Port, &Values::hitPreview);
        toggle(Section::HandheldCombat, 1344, "Range & Burst Warning", Origin::Port, &Values::rangePreview);
        toggle(Section::HandheldCombat, 1345, "Auto Combat", Origin::Port, &Values::combatAuto);
        {
            Row row { Section::HandheldCombat, RowKind::Choice, 1518, "Auto-Combat Style", Origin::Port };
            row.options = { 1519, 1520, 1521, 1522 };
            row.optionsFromCe = true;
            row.optionFallbacks = { "Balanced", "Aggressive", "Ranged", "Auto-Heal" };
            row.get = [](const Values& values) { return static_cast<float>(std::clamp(values.combatAutoStyle, 0, 3)); };
            row.set = [](Values& values, float value) { values.combatAutoStyle = static_cast<int>(value); };
            rows.push_back(row);
        }
        toggle(Section::HandheldCombat, 1523, "Hold Active Search Pulse", Origin::Port, &Values::activeSearchPulse);
        toggle(Section::HandheldCombat, 1524, "Quick-Loot Hover Card", Origin::Port, &Values::quickLootPopup);
        toggle(Section::HandheldCombat, 1528, "Lock & Trap Quick Skill Assist", Origin::Port, &Values::lockTrapAssist);
        toggle(Section::HandheldCombat, 1450, "Area Loot (Merge Nearby)", Origin::Port, &Values::areaLoot);
        toggle(Section::HandheldCombat, 1451, "Post-Combat Reload Prompt", Origin::Port, &Values::autoReloadPrompt);
        toggle(Section::HandheldCombat, 1463, "End Turn Confirm (Touch)", Origin::Port, &Values::endTurnConfirm);
        toggle(Section::HandheldCombat, 1411, "Visited Dimming", Origin::Port, &Values::visitedDialogDim);
        toggle(Section::HandheldCombat, 1409, "Auto-Save Ring", Origin::Port, &Values::autosaveRing);
        toggle(Section::HandheldCombat, 1572, "Combat Pure-Move Undo", Origin::Port, &Values::combatMoveUndo);
        toggle(Section::HandheldCombat, 1573, "Worldmap Speed & Scout Banner", Origin::Port, &Values::worldmapSpeedCtrl);
        return rows;
    }

    // Settings: sections at the left, the section's settings to their right
    // with their origin (port, CE), Reset all and Apply under them, Back at
    // the right edge. Changes are kept until Apply (volumes and brightness
    // heard and seen meanwhile); Back with changes asks to apply them.
    class PreferencesScreen : public MuiScreen {
    public:
        explicit PreferencesScreen(bool inGame);
        ~PreferencesScreen() override;

        // From the title menu the window is over its picture.
        bool coversScreen() override { return !muiUsesWindows() || !inGame; }
        bool isGameScreen() override { return true; }
        void build(MuiContext& ui) override;
        void back() override;

        void runPending();

    private:
        std::vector<Row> rows;
        Values applied;
        Values edited;
        // Opened from the game, not the main menu: there's a map to preview.
        bool inGame;
        // Tablet windows: the roomy sizes (`muiIsTallContent`).
        bool tall = false;
        Section section = Section::HandheldControls;
        Section lastHandheldSection = Section::HandheldControls;
        Section lastVanillaSection = Section::Game;
        bool resetScroll = true;
        bool pendingLicenses = false;
        // "Report a problem": the problem window (error_report.h).
        bool pendingReport = false;
        bool pendingShareLogs = false;
        bool pendingUpdate = false;
        bool pendingBgUpdateAction = false;
        bool pendingDeleteUpdate = false;
        bool waitingUpdate = false;

        MessageList optionsMessages;
        bool optionsLoaded = false;

        // A volume slider held last frame (its sample plays when let go).
        int heldSlider = -1;

        // Map preview of the display section (brightness).
        std::vector<unsigned char> preview;
        int previewWidth = 0;
        int previewHeight = 0;
        bool previewValid = false;
        unsigned int previewVersion = 0;

        bool pendingReset = false;
        bool pendingResetPage = false;
        Section pendingResetPageSection = Section::HandheldControls;
        bool pendingApply = false;
        bool pendingBack = false;
        FilesAction pendingFiles = FilesAction::None;
        GamepadButton rebindAction = GamepadButton::Count;

        // Cached disk/VFS diagnostics for the Mods & HF 1.6.2D tab.
        bool modsCacheValid = false;
        SfallModOrderDoc cachedModDoc;
        std::string cachedModOrderPath = "mods/mods_order.txt";
        int modFilterMode = 0; // 0 = All, 1 = Enabled, 2 = Disabled
        bool modsRestartPending = false;
        std::vector<std::string> cachedMountedArchives;
        bool cachedHasMisans = false;
        int64_t cachedMisansSize = 0;

        std::u32string optionLabel(const Row& row, int index);
        bool changed(const Row& row) const;
        bool anyChanged() const;
        void previewChanges(const Values& before);
        void capturePreview();
        void resetHandheldPageDefaults(Section targetSection);

        void buildRows(MuiContext& ui, const MuiRect& rect);
        void buildHandheldKeymap(MuiContext& ui, const MuiRect& rect);
        void buildHandheldMods(MuiContext& ui, const MuiRect& rect);
        void buildFiles(MuiContext& ui, const MuiRect& rect);
        void buildAbout(MuiContext& ui, const MuiRect& rect);
        void runFilesAction(FilesAction action);
        void buildRow(MuiContext& ui, size_t index, const MuiRect& rect);
        // A row's height in a list [width] wide: the label's line, its note
        // wrapped under it.
        float rowHeight(MuiContext& ui, const Row& row, float width) const;
        float lineHeight(MuiContext& ui, const Row& row) const;
        float noteSize(MuiContext& ui) const;
    };

    PreferencesScreen::PreferencesScreen(bool inGame)
        : inGame(inGame)
    {
        modal = true;
        if (devAutotestIsEnabled()) {
            section = Section::Game;
        }
        rows = makeRows();
        applied = currentValues();
        edited = applied;

        if (messageListInit(&optionsMessages)) {
            char path[COMPAT_MAX_PATH];
            snprintf(path, sizeof(path), "%s%s", gGameMsgPath, "options.msg");
            optionsLoaded = messageListLoad(&optionsMessages, path);
        }

        capturePreview();
    }

    PreferencesScreen::~PreferencesScreen()
    {
        gamepadSetListeningForRebind(false);
        messageListFree(&optionsMessages);
    }

    std::u32string PreferencesScreen::optionLabel(const Row& row, int index)
    {
        if (!row.customOptions.empty()) {
            if (index >= 0 && index < static_cast<int>(row.customOptions.size())) {
                return muiDecodeUtf8(row.customOptions[index]);
            }
            return U"?";
        }

        if (index < 0 || index >= static_cast<int>(row.options.size())) {
            return U"?";
        }

        int id = row.options[index];
        if (row.optionsFromCe) {
            const char* fallback = (index < static_cast<int>(row.optionFallbacks.size()) && row.optionFallbacks[index] != nullptr)
                ? row.optionFallbacks[index]
                : "?";
            return muiDecodeGameText(muiText(id, fallback));
        }

        MessageListItem item;
        item.num = id;
        if (optionsLoaded && messageListGetItem(&optionsMessages, &item)) {
            return muiDecodeGameText(item.text);
        }
        return U"?";
    }

    bool PreferencesScreen::changed(const Row& row) const
    {
        return row.kind != RowKind::Header && row.kind != RowKind::Action && row.get(edited) != row.get(applied);
    }

    bool PreferencesScreen::anyChanged() const
    {
        for (const Row& row : rows) {
            if (changed(row)) {
                return true;
            }
        }
        return false;
    }

    // Volumes and brightness are heard and seen while they change.
    void PreferencesScreen::previewChanges(const Values& before)
    {
        const PreferenceValues& a = before.preferences;
        const PreferenceValues& b = edited.preferences;
        if (a.masterVolume != b.masterVolume || a.musicVolume != b.musicVolume
            || a.soundEffectsVolume != b.soundEffectsVolume || a.speechVolume != b.speechVolume
            || a.brightness != b.brightness) {
            preferencesPreview(b);
            if (a.brightness != b.brightness) {
                capturePreview();
            }
        }
    }

    void PreferencesScreen::capturePreview()
    {
        previewValid = inGame && worldViewCaptureView(&preview, &previewWidth, &previewHeight, 480);
        previewVersion++;
    }

    void PreferencesScreen::back()
    {
        if (gamepadIsListeningForRebind()) {
            gamepadSetListeningForRebind(false);
            rebindAction = GamepadButton::Count;
        }
        if (anyChanged()) {
            pendingBack = true;
        } else {
            finished = true;
        }
    }

    void PreferencesScreen::build(MuiContext& ui)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        const bool retroTheme = muiSkinIsRetroTheme();
        const float touchMin = muiMinTouchPx(ui, 36.0f);
        const float cjkMin = muiMinCjkTextPx(ui, 10.5f);
        // Opaque over the map, or a window over it (the title menu's
        // picture).
        MuiScreenFrame frame = muiScreenFrame(ui, pal.screenBg, !inGame);
        const MuiRect& content = frame.content;

        bool backTab = muiGameScreenTabs(ui, frame.tabs, "prefs", MuiGameScreenTab::None, false) == MuiGameScreenTab::Back;
        if (backTab) {
            back();
        } else if (frame.tappedOutside) {
            if (gamepadIsListeningForRebind()) {
                gamepadSetListeningForRebind(false);
                rebindAction = GamepadButton::Count;
            } else {
                back();
            }
        }

        // Tablet windows: the roomy sizes.
        tall = muiIsTallContent(ui);
        float gap = ui.dp(tall ? 12.0f : 8.0f);

        auto isHandheldSec = [](Section s) {
            return s >= Section::HandheldControls && s <= Section::HandheldMods;
        };
        bool handheldMode = isHandheldSec(section);

        auto switchTopMode = [&](bool toHandheld) {
            if (toHandheld == handheldMode) {
                return;
            }
            _gsound_red_butt_press(-1, 0);
            gamepadSetListeningForRebind(false);
            rebindAction = GamepadButton::Count;
            if (toHandheld) {
                lastVanillaSection = section;
                section = lastHandheldSection;
                if (section == Section::HandheldMods) {
                    modsCacheValid = false;
                }
            } else {
                lastHandheldSection = section;
                section = lastVanillaSection;
                if (section == Section::Display) {
                    capturePreview();
                }
            }
            resetScroll = true;
            handheldMode = toHandheld;
        };

        if (ui.interactive() && !gamepadIsListeningForRebind()) {
            if (gamepadUiJustPressed(GamepadButton::LB) || gamepadUiJustPressed(GamepadButton::RB)) {
                switchTopMode(!handheldMode);
            }
        }

        bool compactNarrow = muiIsCompactContent(ui) && content.w < ui.dp(500.0f);

        // Keep cheats_enabled immediately effective so the header pill and pause menu shortcut react instantly.
        if (edited.cheatsEnabled != settings.handheld.cheats_enabled) {
            settings.handheld.cheats_enabled = edited.cheatsEnabled;
            applied.cheatsEnabled = edited.cheatsEnabled;
            settingsSave();
        }

        // Top-level Single-Level Control Center mode switcher (+ quick Editor & Feedback pills).
        float modeBarH = std::max(touchMin, ui.dp(tall ? 42.0f : 38.0f));
        MuiRect modeBar = { content.x, content.y, content.w, modeBarH };
        float modeGap = ui.dp(6.0f);
        bool showHeaderCheats = edited.cheatsEnabled && inGame && gDude != nullptr;
        float feedbackBtnW = std::clamp(modeBar.w * 0.16f, ui.dp(68.0f), ui.dp(106.0f));
        float cheatsBtnW = showHeaderCheats ? std::clamp(modeBar.w * 0.15f, ui.dp(64.0f), ui.dp(100.0f)) : 0.0f;
        float extraGaps = modeGap * (showHeaderCheats ? 3.0f : 2.0f);
        float modeBtnW = (modeBar.w - feedbackBtnW - cheatsBtnW - extraGaps) * 0.5f;
        MuiRect handheldModeRect = { modeBar.x, modeBar.y, modeBtnW, modeBar.h };
        MuiRect vanillaModeRect = { handheldModeRect.right() + modeGap, modeBar.y, modeBtnW, modeBar.h };

        auto drawModeButton = [&](const char* id, const MuiRect& rect, std::u32string labelText, bool active) {
            bool pressed = false;
            bool tapped = ui.touchable(id, rect, &pressed);
            float sz = std::max(cjkMin, muiFitTextSize(labelText, rect.w - ui.dp(10.0f), ui.dp(tall ? 14.0f : 12.0f), cjkMin));
            if (retroTheme) {
                muiSkinDrawIndustrialButton(rect, ui.pixelsPerDp, labelText, sz, active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal, pressed, ui.isFocused(id));
                if (active) {
                    muiStrokeRoundRect(rect.inset(ui.dp(1.0f)), ui.dp(3.0f), ui.dp(1.2f), pal.warningAccent);
                }
            } else {
                muiFillRoundRect(rect, ui.dp(6.0f), pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button));
                muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(1.0f), active ? theme.accent : theme.buttonBorder);
                muiDrawTextAligned(labelText, rect, sz, active && !pressed ? theme.buttonPrimaryText : theme.buttonText, MuiAlign::Center, MuiAlign::Center);
            }
            return tapped;
        };

        if (drawModeButton("prefs.mode.handheld", handheldModeRect, muiDecodeGameText(muiText(1655, "Handheld & Mod Control Center")), handheldMode) && !handheldMode) {
            switchTopMode(true);
        }
        if (drawModeButton("prefs.mode.vanilla", vanillaModeRect, muiDecodeGameText(muiText(1656, "Vanilla Game & System")), !handheldMode) && handheldMode) {
            switchTopMode(false);
        }
        if (handheldMode && appUpdateHasRelease()) {
            float dot = ui.dp(3.5f);
            muiFillCircle(vanillaModeRect.right() - dot - ui.dp(5.0f), vanillaModeRect.y + dot + ui.dp(5.0f), dot, pal.warningAccent);
            ui.mark("prefs.mode.vanilla.update_dot", { vanillaModeRect.right() - dot * 2.0f - ui.dp(5.0f), vanillaModeRect.y + ui.dp(5.0f), dot * 2.0f, dot * 2.0f });
        }
        float nextPillX = vanillaModeRect.right() + modeGap;
        if (showHeaderCheats) {
            MuiRect cheatsBtnRect = { nextPillX, modeBar.y, cheatsBtnW, modeBar.h };
            std::u32string cheatsLabel = muiDecodeGameText(muiText(1774, "Editor"));
            if (ui.button("prefs.header.cheats", cheatsBtnRect, cheatsLabel, MuiButtonStyle::Primary)) {
                _gsound_red_butt_press(-1, 0);
                pendingFiles = FilesAction::OpenCheats;
            }
            nextPillX = cheatsBtnRect.right() + modeGap;
        }
        MuiRect feedbackBtnRect = { nextPillX, modeBar.y, modeBar.right() - nextPillX, modeBar.h };
        std::u32string feedbackLabel = muiDecodeGameText(muiText(1871, "Feedback"));
        if (ui.button("prefs.header.feedback", feedbackBtnRect, feedbackLabel, MuiButtonStyle::AccentBorder)) {
            _gsound_red_butt_press(-1, 0);
            pendingReport = true;
        }

        float bodyY = modeBar.bottom() + gap;
        MuiRect list = {};
        MuiRect panel = {};

        if (handheldMode) {
            // 5 Handheld Control Center sub-tabs (vanilla sidebar collapsed for 100% width).
            float tabPadX = ui.dp(8.0f);
            float tabGap = ui.dp(5.0f);
            float tabTopOffset = ui.dp(tall ? 24.0f : 22.0f);
            float subTabH = std::max(touchMin, ui.dp(tall ? 38.0f : 38.0f));
            float opbaseH = compactNarrow
                ? (tabTopOffset + subTabH * 2.0f + tabGap + ui.dp(6.0f))
                : std::max(ui.dp(64.0f), tabTopOffset + subTabH + ui.dp(5.0f));
            MuiRect opbaseHeader = { content.x, bodyY, content.w, opbaseH };
            std::u32string ccTitle = muiDecodeGameText(muiText(1459, "Handheld Control Center"));
            muiSkinDrawSurfacePanel(opbaseHeader, ui.pixelsPerDp, MuiSurfaceVariant::Window, true, ccTitle);

            const struct {
                Section sec;
                int msgId;
                const char* fallback;
            } handheldTabs[5] = {
                { Section::HandheldControls, 1440, "Gamepad & Controls" },
                { Section::HandheldKeymap, 1502, "Gamepad Keymap" },
                { Section::HandheldDisplay, tall ? 1748 : 1441, tall ? "Display & Font" : "5.5\" Display & Font" },
                { Section::HandheldCombat, 1442, "Combat & Exploration" },
                { Section::HandheldMods, 1443, "Mods & HF 1.6.2D" },
            };
            float tabTop = opbaseHeader.y + tabTopOffset;
            float tabAreaW = opbaseHeader.w - tabPadX * 2.0f;
            float singleTabW = (tabAreaW - tabGap * 4.0f) / 5.0f;
            for (int i = 0; i < 5; i++) {
                MuiRect tabRect;
                if (compactNarrow) {
                    int rowIdx = i < 3 ? 0 : 1;
                    int colIdx = i < 3 ? i : (i - 3);
                    int rowCols = i < 3 ? 3 : 2;
                    float rowTabW = (tabAreaW - tabGap * (rowCols - 1)) / static_cast<float>(rowCols);
                    tabRect = { opbaseHeader.x + tabPadX + colIdx * (rowTabW + tabGap), tabTop + rowIdx * (subTabH + tabGap), rowTabW, subTabH };
                } else {
                    float tabH = opbaseHeader.bottom() - tabTop - ui.dp(5.0f);
                    tabRect = { opbaseHeader.x + tabPadX + i * (singleTabW + tabGap), tabTop, singleTabW, tabH };
                }
                std::string tabId = "prefs.handheld_tab." + std::to_string(i);
                std::u32string tabLabel = muiDecodeGameText(muiText(handheldTabs[i].msgId, handheldTabs[i].fallback));
                bool active = section == handheldTabs[i].sec;
                bool pressed = false;
                bool tapped = ui.touchable(tabId, tabRect, &pressed);
                float sz = std::max(cjkMin, muiFitTextSize(tabLabel, tabRect.w - ui.dp(6.0f), ui.dp(tall ? 13.0f : 11.5f), cjkMin));
                if (retroTheme) {
                    muiSkinDrawRedButton(tabRect, ui.pixelsPerDp, tabLabel, sz, pressed || active, false, ui.isFocused(tabId));
                    if (active) {
                        muiStrokeRoundRect(tabRect.inset(ui.dp(1.0f)), ui.dp(2.0f), ui.dp(1.2f), pal.warningAccent);
                    }
                } else {
                    muiFillRoundRect(tabRect, ui.dp(5.0f), pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button));
                    muiStrokeRoundRect(tabRect, ui.dp(5.0f), ui.dp(1.0f), active ? theme.accent : theme.buttonBorder);
                    muiDrawTextAligned(tabLabel, tabRect, sz, active && !pressed ? theme.buttonPrimaryText : theme.buttonText, MuiAlign::Center, MuiAlign::Center);
                }
                if (tapped && !active) {
                    _gsound_red_butt_press(-1, 0);
                    gamepadSetListeningForRebind(false);
                    rebindAction = GamepadButton::Count;
                    section = handheldTabs[i].sec;
                    lastHandheldSection = section;
                    if (section == Section::HandheldMods) {
                        modsCacheValid = false;
                    }
                    resetScroll = true;
                    muiFocusInvalidateScopeFocus(true);
                }
            }

            bodyY = opbaseHeader.bottom() + gap;
            float bodyH = std::max(ui.dp(60.0f), content.bottom() - bodyY);
            panel = { content.x, bodyY, content.w, bodyH };
        } else {
            // Sections, a dot where something changed.
            static const struct {
                int textId;
                const char* fallback;
            } kSections[] = {
                { kTextSectionGame, "Game" },
                { kTextSectionCombat, "Combat" },
                { kTextSectionSound, "Sound" },
                { kTextSectionDisplay, "Display" },
            };
            std::vector<std::u32string> labels;
            std::vector<Section> shown;
            for (const auto& entry : kSections) {
                labels.push_back(muiDecodeGameText(muiText(entry.textId, entry.fallback)));
                shown.push_back(static_cast<Section>(shown.size()));
            }
            if (gameFilesAvailable()) {
                labels.push_back(muiDecodeGameText(muiText(kTextSectionFiles, "Game files")));
                shown.push_back(Section::Files);
            }
            labels.push_back(muiDecodeGameText(muiText(kTextSectionAbout, "About")));
            shown.push_back(Section::About);

            std::vector<bool> marked(shown.size(), false);
            for (const Row& row : rows) {
                if (static_cast<size_t>(row.section) < marked.size() && changed(row)) {
                    marked[static_cast<size_t>(row.section)] = true;
                }
            }
            // The same quiet marker as changed settings, with separate state:
            // an update never makes settings dirty or asks to apply changes.
            if (appUpdateHasRelease()) {
                size_t index = std::find(shown.begin(), shown.end(), Section::About) - shown.begin();
                marked[index] = true;
                ui.mark("prefs.about.notice", compactNarrow ? content : list);
            }

            auto secIt = std::find(shown.begin(), shown.end(), section);
            int current = secIt != shown.end() ? static_cast<int>(secIt - shown.begin()) : -1;
            int chosen = current;

            if (compactNarrow) {
                float topBarH = touchMin;
                MuiRect topBar = { content.x, bodyY, content.w, topBarH };
                MuiTabRow tabRow = muiLayoutTabRow(topBar, labels, ui.dp(4.0f), ui.dp(6.0f), ui.dp(12.0f), cjkMin);
                for (size_t i = 0; i < labels.size(); i++) {
                    bool active = static_cast<int>(i) == current;
                    std::string secId = "prefs.sections." + std::to_string(i);
                    if (ui.button(secId, tabRow.cells[i], labels[i], active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                        chosen = static_cast<int>(i);
                    }
                    if (marked[i]) {
                        float dot = ui.dp(3.0f);
                        muiFillCircle(tabRow.cells[i].right() - dot - ui.dp(3.0f), tabRow.cells[i].y + dot + ui.dp(3.0f), dot, pal.warningAccent);
                    }
                }
                float panelY = topBar.bottom() + gap;
                panel = { content.x, panelY, content.w, std::max(ui.dp(60.0f), content.bottom() - panelY) };
            } else {
                float bodyH = std::max(ui.dp(60.0f), content.bottom() - bodyY);
                float listWidth = tall ? std::floor(content.w * 0.26f) : std::max(ui.dp(130.0f), content.w * 0.22f);
                list = { content.x, bodyY, listWidth, bodyH };
                panel = { list.right() + gap, bodyY, content.right() - list.right() - gap, bodyH };
                muiSkinDrawSurfacePanel(list, ui.pixelsPerDp, MuiSurfaceVariant::Card);
                chosen = muiSectionList(ui, "prefs.sections", list, labels, current, marked, tall);
            }

            if (chosen != current && chosen >= 0 && chosen < static_cast<int>(shown.size())) {
                gamepadSetListeningForRebind(false);
                rebindAction = GamepadButton::Count;
                section = shown[chosen];
                lastVanillaSection = section;
                resetScroll = true;
                muiFocusInvalidateScopeFocus(true);
                if (section == Section::Display) {
                    capturePreview();
                }
            }
        }

        // Settings over the buttons.
        if (retroTheme) {
            ui.region(panel);
        }
        muiSkinDrawSurfacePanel(panel, ui.pixelsPerDp, MuiSurfaceVariant::Card);
        auto pollHandheldSubtabTriggers = [&]() {
            if (!handheldMode || !ui.interactive() || gamepadIsListeningForRebind()) {
                return;
            }
            int delta = 0;
            if (muiFocusPollUiButton(MuiFocusAction::LT)) {
                delta = -1;
            } else if (muiFocusPollUiButton(MuiFocusAction::RT)) {
                delta = 1;
            }
            if (delta == 0) {
                return;
            }
            static const Section kHandheldOrder[5] = {
                Section::HandheldControls,
                Section::HandheldKeymap,
                Section::HandheldDisplay,
                Section::HandheldCombat,
                Section::HandheldMods,
            };
            int cur = 0;
            for (int i = 0; i < 5; i++) {
                if (kHandheldOrder[i] == section) {
                    cur = i;
                    break;
                }
            }
            int next = (cur + delta + 5) % 5;
            _gsound_red_butt_press(-1, 0);
            gamepadSetListeningForRebind(false);
            rebindAction = GamepadButton::Count;
            section = kHandheldOrder[next];
            lastHandheldSection = section;
            if (section == Section::HandheldMods) {
                modsCacheValid = false;
            }
            resetScroll = true;
            muiFocusInvalidateScopeFocus(true);
        };

        // Poll LT/RT BEFORE building the active tab so widgets switch in the SAME frame.
        pollHandheldSubtabTriggers();

        MuiRect inner = tall ? panel.inset(ui.dp(18.0f), ui.dp(14.0f)) : panel.inset(ui.dp(8.0f));
        if (section == Section::Files) {
            buildFiles(ui, inner);
            return;
        }
        if (section == Section::About) {
            buildAbout(ui, inner);
            return;
        }
        if (section == Section::HandheldKeymap) {
            buildHandheldKeymap(ui, inner);
            return;
        }
        if (section == Section::HandheldMods) {
            buildHandheldMods(ui, inner);
            return;
        }
        float buttonHeight = std::max(touchMin, ui.dp(tall ? 52.0f : 40.0f));
        MuiRect buttons = { inner.x, inner.bottom() - buttonHeight, inner.w, buttonHeight };
        MuiRect rowsRect = { inner.x, inner.y, inner.w, buttons.y - gap - inner.y };
        buildRows(ui, rowsRect);

        float buttonGap = ui.dp(tall ? 12.0f : 8.0f);
        if (handheldMode) {
            float resetW = std::min(buttons.w * 0.48f, ui.dp(tall ? 250.0f : 210.0f));
            MuiRect noteRect = { buttons.x + ui.dp(4.0f), buttons.y, std::max(ui.dp(40.0f), buttons.w - resetW - buttonGap - ui.dp(4.0f)), buttons.h };
            MuiRect resetPageRect = { buttons.right() - resetW, buttons.y, resetW, buttons.h };

            std::u32string instantNote = muiDecodeGameText(muiText(1667, "Settings on this tab apply and save immediately"));
            float noteSz = std::max(cjkMin, ui.dp(tall ? 12.5f : 11.0f));
            auto noteLines = muiWrapText(instantNote, noteRect.w, noteSz);
            float noteLineH = muiLineHeight(noteSz);
            size_t lineCount = std::min(noteLines.size(), static_cast<size_t>(2));
            float noteTop = noteRect.centerY() - static_cast<float>(lineCount) * noteLineH * 0.5f;
            for (size_t i = 0; i < lineCount; i++) {
                muiDrawTextAligned(noteLines[i], { noteRect.x, noteTop + static_cast<float>(i) * noteLineH, noteRect.w, noteLineH }, noteSz, pal.textMuted, MuiAlign::Start, MuiAlign::Center);
            }

            if (ui.button("prefs.reset_page", resetPageRect, muiDecodeGameText(muiText(1664, "Reset This Page Defaults")), MuiButtonStyle::Danger)) {
                pendingResetPage = true;
                pendingResetPageSection = section;
            }
        } else {
            MuiRect reset = { buttons.x, buttons.y, (buttons.w - buttonGap) / 2.0f, buttons.h };
            MuiRect apply = { reset.right() + buttonGap, buttons.y, reset.w, buttons.h };
            if (ui.button("prefs.reset", reset, muiDecodeGameText(muiText(kTextResetAll, "Reset all")), MuiButtonStyle::Danger)) {
                pendingReset = true;
            }

            bool dirty = anyChanged();
            if (ui.button("prefs.apply", apply, muiDecodeGameText(muiText(kTextApply, "Apply")), dirty ? MuiButtonStyle::Primary : MuiButtonStyle::Normal) && dirty) {
                _gsound_red_butt_press(-1, 0);
                pendingApply = true;
            }
        }
    }

    // The game's files and saves, laid out as the settings' rows: what is
    // installed as a header, then each action - its name and what it does at
    // the left, its button at the right.
    // What this build is, that it isn't official, where its source is, and
    // the licenses in full (scrolling).
    void PreferencesScreen::buildAbout(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        auto label = [](int id, const char* fallback) { return muiDecodeGameText(muiText(id, fallback)); };
        float gap = ui.dp(10.0f);
        float size = ui.dp(12.0f);
        float line = muiLineHeight(size);
        float rowHeight = ui.dp(tall ? 56.0f : 48.0f);
        bool updates = appUpdateState() != AppUpdateState::Unsupported;
        AppUpdateState upState = updates ? appUpdateState() : AppUpdateState::Unsupported;
        bool bgControls = updates && inGame && appUpdateHasRelease() && !appUpdateReady()
            && upState != AppUpdateState::Checking && upState != AppUpdateState::Installing;
        bool deleting = updates && !inGame && appUpdateReady() && upState != AppUpdateState::Checking && upState != AppUpdateState::Installing;
        auto notice = muiWrapText(label(kTextAboutNotice, "An unofficial mobile version of Fallout 2 Community Edition: CE's engine changed for touch screens. Not affiliated with or endorsed by Microsoft, Bethesda Softworks, ZeniMax or Interplay. Needs your own copy of Fallout 2."), rect.w - ui.dp(8.0f), size);
        auto logsNote = muiWrapText(label(1489, "Offline logs saved to") + U": Android/media/io.github.imbaner.fallout2ce/logs/", rect.w - ui.dp(8.0f), size);
        // A build that can't update itself says so where the controls are.
#ifdef __EMSCRIPTEN__
        auto manual = muiWrapText(label(462, "The browser version updates itself when you open it."), rect.w - ui.dp(8.0f), size);
#else
        auto manual = muiWrapText(label(461, "This build doesn't update itself: new versions are installed by hand."), rect.w - ui.dp(8.0f), size);
#endif
        float titleHeight = ui.dp(24.0f);
        float headerHeight = ui.dp(tall ? 44.0f : 36.0f);
        float noticeHeight = notice.size() * line;
        float updateNote = updates && inGame && appUpdateHasRelease() ? line * 2.0f : 0.0f;
        float bgBarExtra = bgControls && (upState == AppUpdateState::Downloading || upState == AppUpdateState::Paused) ? ui.dp(10.0f) : 0.0f;
        float height = titleHeight + line + gap + noticeHeight + gap + headerHeight * 3.0f
            + (updates ? rowHeight * ((deleting || bgControls) ? 3.0f : 2.0f) + line + updateNote + bgBarExtra : manual.size() * line) + gap
            + rowHeight * 5.0f + logsNote.size() * line + gap;
        if (resetScroll) {
            ui.setScroll("prefs.about", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("prefs.about", rect, height);
        muiPushClip(rect);
        float y = rect.y - offset;
        muiDrawTextAligned(U"Fallout 2 Handheld", { rect.x + ui.dp(4.0f), y, rect.w, titleHeight }, ui.dp(16.0f), theme.text, MuiAlign::Start, MuiAlign::Center);
        y += titleHeight;
        char version[160];
        snprintf(version, sizeof(version), muiText(kTextAboutVersion, "Version %s, build %s"), appVersion(), appBuild());
        muiDrawTextAligned(muiDecodeGameText(version), { rect.x + ui.dp(4.0f), y, rect.w, line }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
        y += line + gap;
        for (const auto& value : notice) {
            muiDrawTextAligned(value, { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), line }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
            y += line;
        }
        y += gap;

        auto visible = [&](const MuiRect& row) { return row.bottom() > rect.y && row.y < rect.bottom(); };
        const MuiThemePalette& pal = muiSkinPalette();
        auto separator = [&]() {
            muiFillRect({ rect.x, y - ui.dp(1.0f), rect.w, ui.dp(1.0f) }, pal.divider);
        };
        auto actionRow = [&](const char* id, const std::u32string& title, const std::u32string& verb, MuiButtonStyle style = MuiButtonStyle::Normal, bool marked = false) {
            MuiRect row = { rect.x, y, rect.w, rowHeight };
            y += rowHeight;
            if (!visible(row)) return false;
            float buttonWidth = std::min(ui.dp(150.0f), row.w * 0.42f);
            MuiRect button = { row.right() - buttonWidth, row.y + ui.dp(7.0f), buttonWidth, row.h - ui.dp(14.0f) };
            MuiRect name = { row.x + ui.dp(4.0f), row.y, button.x - row.x - ui.dp(12.0f), row.h };
            if (marked) {
                float dot = ui.dp(4.0f);
                muiFillCircle(name.x + dot, name.centerY(), dot, pal.warningAccent);
                ui.mark("prefs.about.update.notice", { name.x, name.centerY() - dot, dot * 2.0f, dot * 2.0f });
                float inset = dot * 2.0f + ui.dp(8.0f);
                name.x += inset;
                name.w -= inset;
            }
            auto lines = muiWrapText(title, name.w, size);
            float top = name.centerY() - std::min(lines.size(), static_cast<size_t>(2)) * line / 2.0f;
            for (size_t index = 0; index < std::min(lines.size(), static_cast<size_t>(2)); index++) {
                muiDrawTextAligned(lines[index], { name.x, top + index * line, name.w, line }, size, theme.text, MuiAlign::Start, MuiAlign::Center);
            }
            return ui.button(id, button, verb, style);
        };
        // A group's name, as the other sections show theirs.
        auto group = [&](int id, const char* fallback) {
            MuiRect header = { rect.x + ui.dp(4.0f), y + ui.dp(10.0f), rect.w, headerHeight - ui.dp(10.0f) };
            y += headerHeight;
            if (visible(header)) muiDrawTextAligned(label(id, fallback), header, ui.dp(tall ? 15.0f : 13.0f), theme.accent, MuiAlign::Start, MuiAlign::Center);
        };

        // Updates, the author's pages, the thanks, then the project's
        // source and licenses.
        group(457, "Updates");
        if (!updates) {
            MuiRect hint = { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), manual.size() * line };
            for (const auto& value : manual) {
                muiDrawTextAligned(value, { hint.x, y, hint.w, line }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
                y += line;
            }
            y += gap;
            if (visible(hint)) ui.mark("prefs.about.update.manual", hint);
            separator();
        } else {
            bool available = appUpdateHasRelease();
            bool busy = upState == AppUpdateState::Checking || upState == AppUpdateState::Installing;
            std::u32string verb = !inGame && available ? (appUpdateReady() ? label(408, "Install") : label(407, "Update")) : label(411, "Check");
            if (actionRow("prefs.about.update", muiUpdateStatus(), verb, available && !inGame ? MuiButtonStyle::Primary : MuiButtonStyle::Normal, available) && !busy) pendingUpdate = true;
            if (bgControls) {
                long long done = 0;
                long long total = 0;
                appUpdateProgress(&done, &total);
                char infoBuf[160];
                std::u32string bgTitle;
                std::u32string bgVerb;
                if (upState == AppUpdateState::Downloading) {
                    long long spd = appUpdateSpeedBytesPerSec();
                    std::string routeStr = appUpdateRoute() == AppUpdateRoute::DomesticMirror ? muiText(1864, "Mirror CDN")
                        : appUpdateRoute() == AppUpdateRoute::Direct                        ? muiText(1865, "GitHub Direct")
                                                                                            : "";
                    if (spd >= 1024LL * 1024LL) {
                        snprintf(infoBuf, sizeof(infoBuf), "%.1f / %.1f MB · %.1f MB/s", done / (1024.0 * 1024.0), total / (1024.0 * 1024.0), spd / (1024.0 * 1024.0));
                    } else {
                        snprintf(infoBuf, sizeof(infoBuf), "%.1f / %.1f MB · %lld KB/s", done / (1024.0 * 1024.0), total / (1024.0 * 1024.0), std::max(spd, 0LL) / 1024LL);
                    }
                    bgTitle = muiDecodeUtf8(infoBuf);
                    if (!routeStr.empty()) bgTitle += U" · " + muiDecodeGameText(routeStr.c_str());
                    bgVerb = label(1859, "Pause");
                } else if (upState == AppUpdateState::Paused) {
                    snprintf(infoBuf, sizeof(infoBuf), "%.1f / %.1f MB", done / (1024.0 * 1024.0), total / (1024.0 * 1024.0));
                    bgTitle = label(1861, "Paused - progress saved") + U" (" + muiDecodeUtf8(infoBuf) + U")";
                    bgVerb = label(1860, "Resume");
                } else if (upState == AppUpdateState::Error && appUpdateError() == AppUpdateError::Download && done > 0) {
                    snprintf(infoBuf, sizeof(infoBuf), "%.1f / %.1f MB", done / (1024.0 * 1024.0), total / (1024.0 * 1024.0));
                    bgTitle = label(1862, "Download interrupted. Partial progress kept.") + U" (" + muiDecodeUtf8(infoBuf) + U")";
                    bgVerb = label(1860, "Resume");
                } else {
                    std::string tag = appUpdateTag();
                    bgTitle = muiDecodeUtf8(tag.c_str()) + U" · " + label(1866, "Download in BG");
                    bgVerb = label(1866, "Download in BG");
                }
                if (actionRow("prefs.about.update.bg", bgTitle, bgVerb, MuiButtonStyle::Primary)) {
                    pendingBgUpdateAction = true;
                }
                if (upState == AppUpdateState::Downloading || upState == AppUpdateState::Paused) {
                    MuiRect bar = { rect.x + ui.dp(4.0f), y + ui.dp(2.0f), rect.w - ui.dp(8.0f), ui.dp(4.0f) };
                    y += ui.dp(10.0f);
                    if (visible(bar)) {
                        muiFillRoundRect(bar, ui.dp(2.0f), theme.button);
                        float frac = total > 0 ? std::clamp(static_cast<float>(done) / total, 0.0f, 1.0f) : 0.0f;
                        muiFillRoundRect({ bar.x, bar.y, bar.w * frac, bar.h }, ui.dp(2.0f),
                            upState == AppUpdateState::Paused ? theme.textDim : theme.accent);
                        ui.mark("prefs.about.update.bg.progress", bar);
                    }
                }
            }
            if (deleting && actionRow("prefs.about.update.delete", label(426, "Delete downloaded update"), label(kTextDeleteButton, "Delete"), MuiButtonStyle::Danger)) pendingDeleteUpdate = true;
            if (updateNote > 0.0f) {
                MuiRect hint = { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), updateNote };
                auto lines = muiWrapText(bgControls
                        ? label(1868, "Download in background while playing; save and return to the main menu to install.")
                        : label(428, "Download and install updates from the main menu."),
                    hint.w, size);
                for (const auto& value : lines) {
                    muiDrawTextAligned(value, { hint.x, y, hint.w, line }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
                    y += line;
                }
                y = hint.bottom();
                ui.mark("prefs.about.update.ingame", hint);
            }
            separator();

            MuiRect toggle = { rect.x, y, rect.w, rowHeight };
            y += rowHeight;
            if (visible(toggle)) {
                MuiRect control = { toggle.right() - ui.dp(52.0f), toggle.y + ui.dp(10.0f), ui.dp(52.0f), toggle.h - ui.dp(20.0f) };
                auto name = label(424, "Check for updates");
                float badgeWidth = ui.dp(38.0f);
                MuiRect nameRect = { toggle.x + ui.dp(4.0f), toggle.y, control.x - toggle.x - badgeWidth - ui.dp(16.0f), toggle.h };
                float nameSize = muiFitTextSize(name, nameRect.w, ui.dp(14.0f), ui.dp(10.0f));
                muiDrawTextAligned(name, nameRect, nameSize, theme.text, MuiAlign::Start, MuiAlign::Center);
                MuiRect badge = { nameRect.x + muiTextWidth(name, nameSize) + ui.dp(6.0f), toggle.centerY() - ui.dp(9.0f), badgeWidth, ui.dp(18.0f) };
                muiStrokeRoundRect(badge, ui.dp(4.0f), ui.dp(1.0f), pal.warningAccent);
                muiDrawTextAligned(label(kTextPortBadge, "port"), badge, ui.dp(10.0f), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
                bool enabled = settings.touch.update_check;
                if (ui.toggle("prefs.about.update.auto", control, &enabled)) {
                    bool previous = settings.touch.update_check;
                    settings.touch.update_check = enabled;
                    if (!settingsSave()) {
                        settings.touch.update_check = previous;
                        muiNotify(muiText(433, "Could not save this setting."), MuiNoticeKind::Warning);
                    }
                }
            }
            muiDrawTextAligned(label(425, "At startup, at most once an hour"), { rect.x + ui.dp(4.0f), y, rect.w, line }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
            y += line + gap;
            separator();
        }
        group(458, "Contact");
        if (actionRow("prefs.about.email", label(440, "Contact developer by Email"), muiDecodeUtf8(kPortContactEmail))) SDL_OpenURL(kPortEmailUrl);
        separator();
        if (actionRow("prefs.about.logs", label(441, "Export or share diagnostic logs"), label(1487, "Share"))) pendingShareLogs = true;
        for (const auto& value : logsNote) {
            muiDrawTextAligned(value, { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), line }, size, theme.textDim, MuiAlign::Start, MuiAlign::Center);
            y += line;
        }
        y += gap * 0.5f;
        separator();
        if (actionRow("prefs.about.issues", label(442, "Report a problem"), label(438, "Open"))) pendingReport = true;
        separator();
        group(460, "Project");
        if (actionRow("prefs.about.source", label(437, "Source code"), label(438, "Open"))) SDL_OpenURL(kPortSourceUrl);
        separator();
        if (actionRow("prefs.about.licenses", label(kTextAboutLicenses, "Licenses"), label(435, "View"))) pendingLicenses = true;
        separator();
        muiPopClip();
    }

    void PreferencesScreen::buildHandheldKeymap(MuiContext& ui, const MuiRect& rect)
    {
        if (gamepadIsListeningForRebind() && rebindAction != GamepadButton::Count) {
            GamepadButton captured = gamepadPollRebindCapturedButton();
            if (captured != GamepadButton::Count) {
                gamepadBindActionToPhysical(rebindAction, captured);
                rebindAction = GamepadButton::Count;
                _gsound_red_butt_press(-1, 0);
            }
        } else {
            rebindAction = GamepadButton::Count;
        }

        const MuiThemePalette& pal = muiSkinPalette();
        muiSkinDrawSurfacePanel(rect, ui.pixelsPerDp, MuiSurfaceVariant::RecessedCrt);
        MuiRect inner = rect.inset(ui.dp(10.0f));

        auto ceLabel = [](int id, const char* fallback) {
            return muiDecodeGameText(muiText(id, fallback));
        };

        float footerH = std::max(muiMinTouchPx(ui, 36.0f), ui.dp(tall ? 42.0f : 38.0f));
        MuiRect resetBtn = { inner.x, inner.bottom() - footerH, inner.w, footerH };
        if (ui.button("prefs.keymap.reset", resetBtn, ceLabel(1505, "Reset Keymap"), MuiButtonStyle::Danger)) {
            gamepadSetListeningForRebind(false);
            rebindAction = GamepadButton::Count;
            gamepadResetBindings();
            _gsound_red_butt_press(-1, 0);
        }

        MuiRect scrollArea = { inner.x, inner.y, inner.w, std::max(ui.dp(60.0f), resetBtn.y - inner.y - ui.dp(8.0f)) };

        struct BindRowDef {
            GamepadButton action;
            int descId;
            const char* descFallback;
        };
        static const BindRowDef kBindRows[] = {
            { GamepadButton::A, 1508, "Confirm / Primary Interact / Attack" },
            { GamepadButton::B, 1509, "Back / Cancel Move / Stop Auto-Combat" },
            { GamepadButton::X, 1510, "Action Menu / Quick Reload / Fire Mode" },
            { GamepadButton::Y, 1511, "Highlight / Nearby / Called Shot" },
            { GamepadButton::LB, 1512, "System Wheel / Prev Enemy" },
            { GamepadButton::RB, 1513, "Tactics Wheel / Next Enemy" },
            { GamepadButton::L3, 1514, "L3: Toggle Direct Stick / Hex Cursor" },
            { GamepadButton::R3, 1515, "R3: Recenter / Hold 2.5x Magnifier" },
            { GamepadButton::Select, 1516, "Area Info / Tactical View" },
            { GamepadButton::Start, 1517, "Pause / Game Menu" },
        };
        constexpr int kBindRowCount = static_cast<int>(sizeof(kBindRows) / sizeof(kBindRows[0]));

        float diagramH = ui.dp(tall ? 150.0f : 126.0f);
        float sectionTitleH = ui.dp(24.0f);
        float rowH = ui.dp(tall ? 44.0f : 38.0f);
        float bannerH = gamepadIsListeningForRebind() ? ui.dp(34.0f) : 0.0f;
        float contentH = sectionTitleH + diagramH + ui.dp(10.0f) + sectionTitleH + bannerH + kBindRowCount * rowH + ui.dp(8.0f);

        if (resetScroll) {
            ui.setScroll("prefs.keymap", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("prefs.keymap", scrollArea, contentH);
        bool scrolling = ui.isScrolling("prefs.keymap");

        muiPushClip(scrollArea);
        float y = scrollArea.y - offset;

        // 1. Live Handheld Console Schematic Diagram
        muiDrawTextAligned(ceLabel(1506, "Controller Layout & Live Button Test"), { scrollArea.x, y, scrollArea.w, sectionTitleH }, ui.dp(12.5f), pal.warningAccent, MuiAlign::Start, MuiAlign::Center);
        y += sectionTitleH;

        MuiRect diag = { scrollArea.x, y, scrollArea.w, diagramH };
        muiFillRoundRect(diag, ui.dp(8.0f), pal.crtBg);
        muiStrokeRoundRect(diag, ui.dp(8.0f), ui.dp(1.2f), pal.phosphorDim);

        float padW = std::min(diag.w - ui.dp(16.0f), ui.dp(360.0f));
        float padH = diag.h - ui.dp(14.0f);
        MuiRect shell = { diag.centerX() - padW * 0.5f, diag.centerY() - padH * 0.5f, padW, padH };
        muiFillRoundRect(shell, ui.dp(16.0f), pal.panelBg);
        muiStrokeRoundRect(shell, ui.dp(16.0f), ui.dp(1.5f), pal.phosphorPrimary);

        // Center screen silhouette inside the handheld shell.
        MuiRect miniScreen = { shell.centerX() - padW * 0.21f, shell.y + ui.dp(22.0f), padW * 0.42f, padH - ui.dp(40.0f) };
        muiFillRoundRect(miniScreen, ui.dp(4.0f), pal.crtShadow);
        muiStrokeRoundRect(miniScreen, ui.dp(4.0f), ui.dp(1.0f), pal.phosphorDim);
        muiDrawTextAligned(U"HF 1.6.2D", miniScreen, ui.dp(10.0f), pal.phosphorDim, MuiAlign::Center, MuiAlign::Center);

        auto drawKeyChip = [&](const MuiRect& r, const std::u32string& txt, bool down) {
            muiFillRoundRect(r, ui.dp(4.0f), down ? pal.selectedFill : pal.crtBg);
            muiStrokeRoundRect(r, ui.dp(4.0f), ui.dp(1.1f), down ? pal.focusBracket : pal.phosphorPrimary);
            float sz = muiFitTextSize(txt, r.w - ui.dp(4.0f), ui.dp(9.5f), ui.dp(7.5f));
            muiDrawTextAligned(txt, r, sz, down ? pal.selectedFg : pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
        };

        bool sw = settings.handheld.button_style == 1;
        float shW = ui.dp(34.0f);
        float shH = ui.dp(15.0f);
        drawKeyChip({ shell.x + ui.dp(12.0f), shell.y + ui.dp(4.0f), shW, shH }, sw ? U"ZL" : U"LT", gamepadLeftTrigger() > 0.25f);
        drawKeyChip({ shell.x + ui.dp(50.0f), shell.y + ui.dp(4.0f), shW, shH }, sw ? U"L" : U"LB", gamepadHardwareButtonPressed(GamepadButton::LB));
        drawKeyChip({ shell.right() - ui.dp(50.0f) - shW, shell.y + ui.dp(4.0f), shW, shH }, sw ? U"R" : U"RB", gamepadHardwareButtonPressed(GamepadButton::RB));
        drawKeyChip({ shell.right() - ui.dp(12.0f) - shW, shell.y + ui.dp(4.0f), shW, shH }, sw ? U"ZR" : U"RT", gamepadRightTrigger() > 0.25f);

        // Left stick (LS/L3) & D-Pad
        float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
        gamepadLeftStick(&lx, &ly);
        gamepadRightStick(&rx, &ry);
        float lsCx = shell.x + padW * 0.14f;
        float lsCy = shell.y + padH * 0.38f;
        float stickR = ui.dp(13.0f);
        bool l3Down = gamepadHardwareButtonPressed(GamepadButton::L3);
        muiStrokeCircle(lsCx, lsCy, stickR, ui.dp(1.2f), l3Down ? pal.warningAccent : pal.phosphorPrimary);
        muiFillCircle(lsCx + lx * ui.dp(6.0f), lsCy + ly * ui.dp(6.0f), ui.dp(5.5f), l3Down ? pal.warningAccent : pal.phosphorBright);

        float dpCx = shell.x + padW * 0.16f;
        float dpCy = shell.y + padH * 0.74f;
        float dpS = ui.dp(12.0f);
        drawKeyChip({ dpCx - dpS * 0.5f, dpCy - dpS * 1.45f, dpS, dpS }, U"^", gamepadHardwareButtonPressed(GamepadButton::DPadUp));
        drawKeyChip({ dpCx - dpS * 0.5f, dpCy + dpS * 0.45f, dpS, dpS }, U"v", gamepadHardwareButtonPressed(GamepadButton::DPadDown));
        drawKeyChip({ dpCx - dpS * 1.45f, dpCy - dpS * 0.5f, dpS, dpS }, U"<", gamepadHardwareButtonPressed(GamepadButton::DPadLeft));
        drawKeyChip({ dpCx + dpS * 0.45f, dpCy - dpS * 0.5f, dpS, dpS }, U">", gamepadHardwareButtonPressed(GamepadButton::DPadRight));

        // Center Select / Start
        drawKeyChip({ miniScreen.x, shell.bottom() - ui.dp(16.0f), ui.dp(34.0f), ui.dp(13.0f) }, sw ? U"-" : U"SEL", gamepadHardwareButtonPressed(GamepadButton::Select));
        drawKeyChip({ miniScreen.right() - ui.dp(34.0f), shell.bottom() - ui.dp(16.0f), ui.dp(34.0f), ui.dp(13.0f) }, sw ? U"+" : U"STA", gamepadHardwareButtonPressed(GamepadButton::Start));

        // Right face diamond (physical hardware layout: Y/X top, X/Y left, B/A right, A/B bottom) & Right stick (RS/R3)
        float fbCx = shell.right() - padW * 0.14f;
        float fbCy = shell.y + padH * 0.40f;
        float fbS = ui.dp(15.0f);
        drawKeyChip({ fbCx - fbS * 0.5f, fbCy - fbS * 1.2f, fbS, fbS }, sw ? U"X" : U"Y", gamepadHardwareButtonPressed(GamepadButton::Y));
        drawKeyChip({ fbCx - fbS * 1.3f, fbCy - fbS * 0.4f, fbS, fbS }, sw ? U"Y" : U"X", gamepadHardwareButtonPressed(GamepadButton::X));
        drawKeyChip({ fbCx + fbS * 0.3f, fbCy - fbS * 0.4f, fbS, fbS }, sw ? U"A" : U"B", gamepadHardwareButtonPressed(GamepadButton::B));
        drawKeyChip({ fbCx - fbS * 0.5f, fbCy + fbS * 0.4f, fbS, fbS }, sw ? U"B" : U"A", gamepadHardwareButtonPressed(GamepadButton::A));

        float rsCx = shell.right() - padW * 0.16f;
        float rsCy = shell.y + padH * 0.76f;
        bool r3Down = gamepadHardwareButtonPressed(GamepadButton::R3);
        muiStrokeCircle(rsCx, rsCy, stickR, ui.dp(1.2f), r3Down ? pal.warningAccent : pal.phosphorPrimary);
        muiFillCircle(rsCx + rx * ui.dp(6.0f), rsCy + ry * ui.dp(6.0f), ui.dp(5.5f), r3Down ? pal.warningAccent : pal.phosphorBright);

        y += diagramH + ui.dp(10.0f);

        // 2. Action Bindings & Interactive Rebinding Rows
        muiDrawTextAligned(ceLabel(1507, "Action Bindings (Explore / Combat)"), { scrollArea.x, y, scrollArea.w, sectionTitleH }, ui.dp(12.5f), pal.warningAccent, MuiAlign::Start, MuiAlign::Center);
        y += sectionTitleH;

        bool wasListening = gamepadIsListeningForRebind();
        MuiRect cancelBannerRect = {};
        if (wasListening) {
            MuiRect banner = { scrollArea.x, y, scrollArea.w, bannerH - ui.dp(4.0f) };
            cancelBannerRect = banner;
            muiFillRoundRect(banner, ui.dp(5.0f), pal.focusWash);
            muiStrokeRoundRect(banner, ui.dp(5.0f), ui.dp(1.3f), pal.focusBracket);
            std::u32string prompt = ceLabel(1503, "Press a controller button to bind (tap banner or blank area to cancel)...");
            float pSize = muiFitTextSize(prompt, banner.w - ui.dp(12.0f), ui.dp(12.0f), ui.dp(9.5f));
            muiDrawTextAligned(prompt, banner, pSize, pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
            bool cancelPressed = false;
            if (ui.touchable("prefs.keymap.cancel_banner", banner, &cancelPressed) && !scrolling) {
                gamepadSetListeningForRebind(false);
                rebindAction = GamepadButton::Count;
            }
            y += bannerH;
        }

        for (int i = 0; i < kBindRowCount; i++) {
            MuiRect row = { scrollArea.x, y, scrollArea.w, rowH };
            y += rowH;
            if (row.bottom() < scrollArea.y || row.y > scrollArea.bottom()) {
                continue;
            }

            muiFillRect({ row.x, row.bottom() - ui.dp(1.0f), row.w, ui.dp(1.0f) }, pal.divider);

            GamepadButton action = kBindRows[i].action;
            GamepadButton boundPhys = gamepadGetBoundPhysical(action);
            bool customized = boundPhys != action;
            bool listeningThis = gamepadIsListeningForRebind() && rebindAction == action;

            float btnW = ui.dp(tall ? 82.0f : 68.0f);
            float badgeW = ui.dp(tall ? 76.0f : 64.0f);
            MuiRect rebindRect = { row.right() - btnW, row.y + ui.dp(5.0f), btnW, row.h - ui.dp(10.0f) };
            MuiRect keyBadge = { rebindRect.x - ui.dp(8.0f) - badgeW, row.y + ui.dp(6.0f), badgeW, row.h - ui.dp(12.0f) };
            MuiRect descRect = { row.x + ui.dp(4.0f), row.y, std::max(ui.dp(40.0f), keyBadge.x - row.x - ui.dp(10.0f)), row.h };

            std::u32string desc = ceLabel(kBindRows[i].descId, kBindRows[i].descFallback);
            float descSize = std::max(muiMinCjkTextPx(ui, 10.5f), muiFitTextSize(desc, descRect.w, ui.dp(tall ? 14.0f : 12.5f), muiMinCjkTextPx(ui, 10.5f)));
            muiDrawTextAligned(desc, descRect, descSize, listeningThis ? pal.warningAccent : pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);

            std::u32string physLabel = listeningThis ? U"[...]" : gamepadPhysicalLabel(boundPhys);
            muiFillRoundRect(keyBadge, ui.dp(4.0f), listeningThis ? pal.focusWash : pal.crtBg);
            muiStrokeRoundRect(keyBadge, ui.dp(4.0f), ui.dp(1.1f), (listeningThis || customized) ? pal.focusBracket : pal.phosphorDim);
            float badgeSz = muiFitTextSize(physLabel, keyBadge.w - ui.dp(6.0f), ui.dp(12.0f), ui.dp(9.0f));
            muiDrawTextAligned(physLabel, keyBadge, badgeSz, (listeningThis || customized) ? pal.warningAccent : pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);

            if (ui.button("prefs.keymap.bind." + std::to_string(i), rebindRect, ceLabel(1504, "Rebind"), listeningThis ? MuiButtonStyle::Primary : MuiButtonStyle::Normal) && !scrolling) {
                _gsound_med_butt_press(-1, 0);
                if (listeningThis) {
                    gamepadSetListeningForRebind(false);
                    rebindAction = GamepadButton::Count;
                } else {
                    rebindAction = action;
                    gamepadSetListeningForRebind(true);
                }
            }
        }

        if (wasListening && gamepadIsListeningForRebind() && !scrolling && ui.tappedOutside(cancelBannerRect)) {
            gamepadSetListeningForRebind(false);
            rebindAction = GamepadButton::Count;
        }

        muiPopClip();
    }

    void PreferencesScreen::buildHandheldMods(MuiContext& ui, const MuiRect& rect)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        const float touchMin = ui.dp(tall ? 42.0f : 36.0f);
        const float cjkMin = ui.dp(10.5f);
        muiSkinDrawSurfacePanel(rect, ui.pixelsPerDp, MuiSurfaceVariant::RecessedCrt);
        MuiRect inner = rect.inset(ui.dp(10.0f));

        if (!modsCacheValid) {
            modsCacheValid = true;
            std::string rawContent;
            cachedModOrderPath = "mods/mods_order.txt";
            const char* modOrderCandidates[] = { "mods/mods_order.txt", "mods\\mods_order.txt" };
            for (const char* path : modOrderCandidates) {
                FILE* f = compat_fopen(path, "rb");
                if (f != nullptr) {
                    cachedModOrderPath = path;
                    char buf[1024];
                    size_t n = 0;
                    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
                        rawContent.append(buf, n);
                    }
                    fclose(f);
                    break;
                }
            }
            cachedModDoc.parse(rawContent, sfallListDiskMods("mods"));

            cachedMountedArchives.clear();
            for (const XBase* base = xbaseGetFirst(); base != nullptr; base = base->next) {
                if (base->isDbase && compat_strnicmp(base->path, "mods", 4) == 0 && (base->path[4] == '\\' || base->path[4] == '/')) {
                    cachedMountedArchives.emplace_back(base->path);
                }
            }

            cachedHasMisans = false;
            cachedMisansSize = 0;
            int vfsSize = 0;
            if ((dbGetFileSize("fonts\\cjk\\MiSans-Medium.ttf", &vfsSize) == 0 && vfsSize > 0)
                || (dbGetFileSize("fonts\\chs\\MiSans-Medium.ttf", &vfsSize) == 0 && vfsSize > 0)) {
                cachedHasMisans = true;
                cachedMisansSize = static_cast<int64_t>(vfsSize);
            } else {
                const char* diskFontCandidates[] = {
                    "fonts/cjk/MiSans-Medium.ttf",
                    "fonts/chs/MiSans-Medium.ttf",
                };
                for (const char* path : diskFontCandidates) {
                    FILE* f = compat_fopen(path, "rb");
                    if (f != nullptr) {
                        long sz = getFileSize(f);
                        fclose(f);
                        cachedHasMisans = true;
                        cachedMisansSize = sz > 0 ? static_cast<int64_t>(sz) : 0;
                        break;
                    }
                }
            }
        }

        const auto& entries = cachedModDoc.entries();
        const size_t totalMods = entries.size();
        const size_t enabledMods = cachedModDoc.enabledCount();

        float yCursor = inner.y;
        float gap = ui.dp(6.0f);

        // Header filter chips + enabled counter.
        float filterH = std::max(ui.dp(34.0f), touchMin * 0.88f);
        float countW = std::min(inner.w * 0.28f, ui.dp(116.0f));
        float chipGap = ui.dp(5.0f);
        float chipW = std::max(ui.dp(48.0f), (inner.w - countW - chipGap * 3.0f) / 3.0f);
        const struct {
            int mode;
            int msgId;
            const char* fallback;
        } kFilters[3] = {
            { 0, 1768, "All" },
            { 1, 1769, "Active" },
            { 2, 1770, "Disabled" },
        };
        for (int f = 0; f < 3; f++) {
            MuiRect chip = { inner.x + f * (chipW + chipGap), yCursor, chipW, filterH };
            bool active = (modFilterMode == kFilters[f].mode);
            std::u32string label = muiDecodeGameText(muiText(kFilters[f].msgId, kFilters[f].fallback));
            if (ui.button("prefs.mods.filter." + std::to_string(f), chip, label, active ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
                if (!active) {
                    _gsound_red_butt_press(-1, 0);
                    modFilterMode = kFilters[f].mode;
                    resetScroll = true;
                }
            }
        }
        std::string countStr = std::to_string(enabledMods) + " / " + std::to_string(totalMods);
        MuiRect countRect = { inner.right() - countW, yCursor, countW, filterH };
        muiDrawTextAligned(muiDecodeUtf8(countStr.c_str()), countRect, std::max(cjkMin, ui.dp(12.0f)), pal.warningAccent, MuiAlign::End, MuiAlign::Center);
        yCursor += filterH + gap;

        // Prominent restart-to-apply banner whenever any mod toggle was modified.
        if (modsRestartPending) {
            float bannerH = ui.dp(tall ? 34.0f : 30.0f);
            MuiRect banner = { inner.x, yCursor, inner.w, bannerH };
            muiFillRoundRect(banner, ui.dp(4.0f), pal.selectedFill);
            muiStrokeRoundRect(banner, ui.dp(4.0f), ui.dp(1.2f), pal.warningAccent);
            std::u32string bannerText = muiDecodeGameText(muiText(1762, "Mod changes saved. Restart game to apply."));
            float bSz = std::max(cjkMin, muiFitTextSize(bannerText, banner.w - ui.dp(14.0f), ui.dp(11.5f), cjkMin));
            muiDrawTextAligned(bannerText, banner.inset(ui.dp(6.0f), 0.0f), bSz, pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
            yCursor += bannerH + gap;
        }

        // Filtered mod entry indices.
        std::vector<size_t> visibleIndices;
        visibleIndices.reserve(totalMods);
        for (size_t i = 0; i < totalMods; i++) {
            bool en = entries[i].enabled;
            if (modFilterMode == 1 && !en) continue;
            if (modFilterMode == 2 && en) continue;
            visibleIndices.push_back(i);
        }

        // Diagnostic summary lines placed below the interactive mod rows.
        float bodySize = std::max(cjkMin, ui.dp(tall ? 12.5f : 11.0f));
        float lineH = muiLineHeight(bodySize);
        std::vector<std::pair<std::u32string, MuiColor>> diagLines;
        std::string handheldVerLine = std::string("Fallout 2 Handheld v") + appVersion() + " (build " + appBuild() + ")";
        diagLines.push_back({ U"", pal.phosphorPrimary });
        diagLines.push_back({ U"[ " + muiDecodeGameText(muiText(1453, "CJK Font Diagnostics")) + U" ]", pal.warningAccent });
        diagLines.push_back({ muiDecodeUtf8(handheldVerLine.c_str()), pal.phosphorBright });
        diagLines.push_back({ muiDecodeUtf8(chsFontsActive() ? "TrueType CJK Font: ACTIVE" : "TrueType CJK Font: INACTIVE (AAF fallback)"), chsFontsActive() ? pal.phosphorBright : pal.dangerBorder });
        std::string misansStatus = !cachedHasMisans
            ? "Not found in VFS"
            : (cachedMisansSize > 0 ? ("OK (" + std::to_string(std::max<int64_t>(1, cachedMisansSize / 1024)) + " KB)") : "OK");
        diagLines.push_back({ muiDecodeUtf8("MiSans-Medium.ttf: ") + muiDecodeUtf8(misansStatus.c_str()), cachedHasMisans ? pal.phosphorPrimary : pal.warningAccent });
        diagLines.push_back({ muiDecodeUtf8("Font Encoding: ") + muiDecodeUtf8(chsFontEncodingName()) + U"  |  Game Charset: " + muiDecodeUtf8(gameCharsetName()), pal.phosphorPrimary });
        diagLines.push_back({ muiDecodeUtf8("Language: ") + muiDecodeUtf8(settings.system.language.c_str()) + U"  |  Mounted Archives: " + muiDecodeUtf8(std::to_string(cachedMountedArchives.size()).c_str()), pal.phosphorPrimary });

        MuiRect listRect = { inner.x, yCursor, inner.w, std::max(ui.dp(60.0f), inner.bottom() - yCursor) };
        float rowH = std::max(ui.dp(tall ? 46.0f : 42.0f), touchMin);
        float rowGap = ui.dp(5.0f);
        float headerH = ui.dp(22.0f);
        float modListH = headerH + (visibleIndices.empty() ? rowH : static_cast<float>(visibleIndices.size()) * (rowH + rowGap));
        float diagH = static_cast<float>(diagLines.size()) * (lineH + ui.dp(3.0f)) + ui.dp(10.0f);
        float totalH = modListH + diagH;

        if (resetScroll) {
            ui.setScroll("prefs.mods", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("prefs.mods", listRect, totalH);
        muiPushClip(listRect);
        float y = listRect.y - offset;

        std::u32string sectionTitle = muiDecodeGameText(muiText(1761, "Visual Mod Manager (mods_order.txt)"));
        if (y + headerH >= listRect.y && y <= listRect.bottom()) {
            muiDrawTextShadowed(sectionTitle, listRect.x, y, std::max(cjkMin, ui.dp(12.0f)), pal.warningAccent);
        }
        y += headerH;

        if (visibleIndices.empty()) {
            if (y + rowH >= listRect.y && y <= listRect.bottom()) {
                muiDrawTextAligned(U"(mods_order.txt empty or no matching mods)", { listRect.x, y, listRect.w, rowH }, bodySize, pal.phosphorDim, MuiAlign::Center, MuiAlign::Center);
            }
            y += rowH;
        } else {
            for (size_t idx : visibleIndices) {
                if (y + rowH >= listRect.y && y <= listRect.bottom()) {
                    const SfallModEntry& entry = entries[idx];
                    MuiRect rowRect = { listRect.x, y, listRect.w - ui.dp(4.0f), rowH };
                    std::string rowId = "prefs.mods.row." + std::to_string(idx);
                    bool pressed = false;
                    bool tapped = ui.touchable(rowId, rowRect, &pressed);
                    bool focused = ui.isFocused(rowId);

                    bool locked = (entry.policy == SfallModPolicyKind::CoreRequired || entry.policy == SfallModPolicyKind::BlockedX86);
                    MuiColor bg = pressed ? pal.selectedFill : (entry.enabled ? pal.panelBg : pal.crtBg.withAlpha(220));
                    MuiColor border = focused ? pal.focusBracket
                        : (entry.policy == SfallModPolicyKind::BlockedX86 ? pal.dangerBorder.withAlpha(190)
                            : (entry.enabled ? pal.phosphorPrimary.withAlpha(180) : pal.divider));
                    muiFillRoundRect(rowRect, ui.dp(4.0f), bg);
                    muiStrokeRoundRect(rowRect, ui.dp(4.0f), ui.dp(focused ? 1.8f : 1.0f), border);

                    float pillW = std::min(ui.dp(82.0f), rowRect.w * 0.24f);
                    MuiRect pillRect = { rowRect.right() - pillW - ui.dp(8.0f), rowRect.y + (rowRect.h - ui.dp(26.0f)) * 0.5f, pillW, ui.dp(26.0f) };
                    MuiColor pillBg = entry.policy == SfallModPolicyKind::BlockedX86 ? pal.dangerPressedFill
                        : (entry.enabled ? pal.selectedFill : pal.crtBg);
                    MuiColor pillFg = entry.policy == SfallModPolicyKind::BlockedX86 ? pal.dangerBorder
                        : (entry.enabled ? pal.phosphorBright : pal.textMuted);
                    muiFillRoundRect(pillRect, ui.dp(13.0f), pillBg);
                    muiStrokeRoundRect(pillRect, ui.dp(13.0f), ui.dp(1.0f), pillFg.withAlpha(200));
                    std::u32string pillLabel = muiDecodeGameText(muiText(
                        entry.policy == SfallModPolicyKind::BlockedX86 ? 1764 : (entry.enabled ? 1766 : 1767),
                        entry.policy == SfallModPolicyKind::BlockedX86 ? "x86 Blocked" : (entry.enabled ? "ON" : "OFF")));
                    float pillSz = std::max(cjkMin, muiFitTextSize(pillLabel, pillRect.w - ui.dp(8.0f), ui.dp(10.5f), cjkMin));
                    muiDrawTextAligned(pillLabel, pillRect, pillSz, pillFg, MuiAlign::Center, MuiAlign::Center);

                    MuiRect textArea = { rowRect.x + ui.dp(8.0f), rowRect.y + ui.dp(3.0f), pillRect.x - rowRect.x - ui.dp(14.0f), rowRect.h - ui.dp(6.0f) };
                    std::string titleStr = "#" + std::to_string(idx + 1) + "  " + entry.modPath;
                    std::u32string titleU32 = muiDecodeUtf8(titleStr.c_str());
                    float titleSz = std::max(cjkMin, muiFitTextSize(titleU32, textArea.w, ui.dp(tall ? 13.0f : 11.5f), cjkMin));
                    MuiColor titleColor = entry.policy == SfallModPolicyKind::BlockedX86 ? pal.dangerBorder
                        : (entry.enabled ? pal.phosphorBright : pal.textMuted);
                    muiDrawTextAligned(titleU32, { textArea.x, textArea.y, textArea.w, textArea.h * 0.56f }, titleSz, titleColor, MuiAlign::Start, MuiAlign::Center);

                    std::u32string subU32;
                    MuiColor subCol = pal.textMuted;
                    if (entry.policy == SfallModPolicyKind::CoreRequired) {
                        subU32 = U"[" + muiDecodeGameText(muiText(1763, "Core")) + U"]";
                        subCol = pal.warningAccent;
                    } else if (entry.policy == SfallModPolicyKind::BlockedX86) {
                        subU32 = muiDecodeGameText(muiText(1772, "Blocked: PC x86 memory mod causes crashes on Android"));
                        subCol = pal.dangerBorder;
                    } else if (entry.policy == SfallModPolicyKind::ExclusiveCarSkin) {
                        subU32 = U"[" + muiDecodeGameText(muiText(1765, "Car Skin")) + U"]";
                        subCol = pal.phosphorPrimary;
                    } else if (!entry.inlineComment.empty()) {
                        subU32 = muiDecodeUtf8(entry.inlineComment.c_str());
                    }
                    if (!subU32.empty()) {
                        float subSz = std::max(cjkMin, muiFitTextSize(subU32, textArea.w, ui.dp(10.5f), cjkMin));
                        muiDrawTextAligned(subU32, { textArea.x, textArea.y + textArea.h * 0.52f, textArea.w, textArea.h * 0.48f }, subSz, subCol, MuiAlign::Start, MuiAlign::Center);
                    }

                    if (tapped) {
                        const char* rejectReason = nullptr;
                        if (cachedModDoc.toggleMod(idx, &rejectReason)) {
                            _gsound_med_butt_press(-1, 0);
                            if (SfallModOrderDoc::saveAtomically(cachedModOrderPath, cachedModDoc.serialize())) {
                                modsRestartPending = true;
                            } else {
                                muiNotify("Failed to save mods_order.txt", MuiNoticeKind::Warning);
                            }
                        } else if (locked && rejectReason != nullptr) {
                            soundPlayFile("iisxxxx1");
                            if (std::string(rejectReason) == "core") {
                                muiNotify(muiText(1771, "Core fix & localization packs cannot be disabled"), MuiNoticeKind::Warning);
                            } else {
                                muiNotify(muiText(1772, "Blocked: PC x86 memory mod causes crashes on Android"), MuiNoticeKind::Warning);
                            }
                        }
                    }
                }
                y += rowH + rowGap;
            }
        }

        y += ui.dp(6.0f);
        for (const auto& d : diagLines) {
            if (d.first.empty()) {
                y += lineH * 0.4f;
                continue;
            }
            float fit = std::max(cjkMin, muiFitTextSize(d.first, listRect.w, bodySize, cjkMin));
            if (y + lineH >= listRect.y && y <= listRect.bottom()) {
                muiDrawTextShadowed(d.first, listRect.x, y, fit, d.second);
            }
            y += lineH + ui.dp(3.0f);
        }
        muiPopClip();
    }

    void PreferencesScreen::buildFiles(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();

        int mods = 0;
        for (const XBase* base = xbaseGetFirst(); base != nullptr; base = base->next) {
            if (base->isDbase && compat_strnicmp(base->path, "mods", 4) == 0 && (base->path[4] == '\\' || base->path[4] == '/')) {
                mods++;
            }
        }
        int saves = static_cast<int>(lsgAllSaveDatPaths().size());
        char installed[128];
        snprintf(installed, sizeof(installed), muiText(kTextFilesInstalled, "Mods: %d - saves: %d"), mods, saves);

        struct Action {
            FilesAction action;
            const char* id;
            int textId;
            const char* fallback;
            int noteId;
            const char* noteFallback;
            int buttonId;
            const char* buttonFallback;
        };
        static const Action kActions[] = {
            { FilesAction::ReplaceGame, "prefs.files.replace", kTextReplaceGame, "Replace game", kTextReplaceGameNote, "New build or new mods; saves and settings stay", kTextReplaceButton, "Replace" },
            { FilesAction::LanQrSaves, "prefs.files.lan_qr", 1604, "LAN QR Save Transfer", 1605, "Scan QR on phone/PC browser over Wi-Fi to backup or upload saves", 1606, "QR Share" },
            { FilesAction::ImportSaves, "prefs.files.import", kTextImportSaves, "Import saves", kTextImportSavesNote, "From a folder or an archive: add or replace all", kTextImportButton, "Import" },
            { FilesAction::ExportSaves, "prefs.files.export", kTextExportSaves, "Export saves", kTextExportSavesNote, "All saves in one archive", kTextExportButton, "Export" },
            { FilesAction::DeleteSaves, "prefs.files.delete", kTextDeleteSaves, "Delete all saves", kTextDeleteSavesNote, "Export them first if they may be needed", kTextDeleteButton, "Delete" },
        };
        // Where the app keeps a list of games, replacing a game's files is
        // done there (the game closed): its "Replace files" (game_card.h).
        std::vector<const Action*> shown;
        for (const Action& action : kActions) {
#if defined(__EMSCRIPTEN__)
            if (action.action == FilesAction::LanQrSaves) {
                continue;
            }
#endif
            if (action.action == FilesAction::LanQrSaves && !edited.lanSaveTransfer) {
                continue;
            }
            if (action.action != FilesAction::ReplaceGame || gameCardName().empty()) {
                shown.push_back(&action);
            }
        }
        int kActionCount = static_cast<int>(shown.size());

        // As the settings' rows (buildRows, buildRow).
        float rowHeight = ui.dp(50.0f);
        float headerHeight = ui.dp(30.0f);
        if (resetScroll) {
            ui.setScroll("prefs.files.rows", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("prefs.files.rows", rect, headerHeight + rowHeight * kActionCount);
        muiPushClip(rect);

        float y = rect.y - offset;
        muiDrawTextAligned(muiDecodeGameText(installed), { rect.x + ui.dp(4.0f), y + ui.dp(8.0f), rect.w, headerHeight - ui.dp(8.0f) }, ui.dp(12.0f), theme.textDim, MuiAlign::Start, MuiAlign::Center);
        y += headerHeight;

        const MuiThemePalette& pal = muiSkinPalette();
        for (const Action* shownAction : shown) {
            const Action& action = *shownAction;
            MuiRect row = { rect.x, y, rect.w, rowHeight };
            y += rowHeight;
            muiFillRect({ row.x, row.bottom() - ui.dp(1.0f), row.w, ui.dp(1.0f) }, pal.divider);

            MuiRect button = { row.right() - ui.dp(130.0f), row.y + ui.dp(9.0f), ui.dp(130.0f), row.h - ui.dp(18.0f) };
            float x = row.x + ui.dp(4.0f);
            float labelWidth = button.x - x - ui.dp(12.0f);

            std::u32string label = muiDecodeGameText(muiText(action.textId, action.fallback));
            MuiRect labelRect = { x, row.y + ui.dp(4.0f), labelWidth, ui.dp(24.0f) };
            muiDrawTextAligned(label, labelRect, muiFitTextSize(label, labelWidth, ui.dp(14.0f), ui.dp(11.0f)), theme.text, MuiAlign::Start, MuiAlign::Center);
            std::u32string note = muiDecodeGameText(muiText(action.noteId, action.noteFallback));
            MuiRect noteRect = { x, labelRect.bottom(), labelWidth, row.bottom() - labelRect.bottom() - ui.dp(4.0f) };
            muiDrawTextAligned(note, noteRect, muiFitTextSize(note, noteRect.w, ui.dp(11.0f), ui.dp(9.0f)), theme.textDim, MuiAlign::Start, MuiAlign::Center);

            std::u32string verb = muiDecodeGameText(muiText(action.buttonId, action.buttonFallback));
            if (ui.button(action.id, button, verb, action.action == FilesAction::DeleteSaves ? MuiButtonStyle::Danger : MuiButtonStyle::Normal)) {
                pendingFiles = action.action;
            }
        }

        muiPopClip();
    }

    // Replacing the game (the game closes first, said) and the saves'
    // import and export (over the game) are done by the app's screen;
    // deleting all saves here.
    void PreferencesScreen::runFilesAction(FilesAction action)
    {
        if (action == FilesAction::DeleteSaves) {
            std::vector<std::string> saves = lsgAllSaveDatPaths();
            if (saves.empty()) {
                return;
            }
            char body[512];
            snprintf(body, sizeof(body), muiText(kTextDeleteSavesBody, "All saves (%d) will be deleted permanently."), static_cast<int>(saves.size()));
            const char* lines[] = { body };
            if (showDialogBox(muiText(kTextDeleteSavesTitle, "Delete all saves?"), lines, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) == 0) {
                return;
            }
            bool all = true;
            lsgMobileRefreshSlots();
            for (int slot = 0; slot < lsgGetTotalSlotCount(); slot++) {
                MobileSaveSlotInfo info;
                if (lsgMobileGetSlotInfo(slot, &info) && info.state != MobileSaveSlotState::Empty && !lsgMobileDeleteSlot(slot)) {
                    all = false;
                }
            }
            if (!all) {
                const char* failure[] = { muiText(kTextDeleteSavesFailed, "Not all saves could be deleted.") };
                showDialogBox(muiText(kTextDeleteSavesTitle, "Delete all saves?"), failure, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, 0);
            }
            return;
        }

        if (action == FilesAction::OpenCheats) {
            if (edited.cheatsEnabled != settings.handheld.cheats_enabled) {
                settings.handheld.cheats_enabled = edited.cheatsEnabled;
                applied.cheatsEnabled = edited.cheatsEnabled;
                settingsSave();
            }
            if (!settings.handheld.cheats_enabled) {
                return;
            }
            if (!inGame || gDude == nullptr) {
                muiNotify(muiText(1714, "Available in-game only"), MuiNoticeKind::Warning);
                return;
            }
            muiCheatsScreenRun();
            return;
        }

        if (action == FilesAction::LanQrSaves) {
            muiLanSaveTransferRun();
            return;
        }

        // Keep un-applied edits in this screen: the exchange operates on the
        // committed library and actual settings.
        if (action == FilesAction::ImportSaves || action == FilesAction::ExportSaves) {
            muiExchangeSaves(action == FilesAction::ImportSaves);
            return;
        }

        // Replacing the game: its files can't change under it - it closes
        // (said first) and starts again after.
        bool warnBeforeClosing = true;
#ifdef __EMSCRIPTEN__
        warnBeforeClosing = inGame;
#endif
        if (warnBeforeClosing) {
            const char* body[] = { inGame ? muiText(kTextCloseGameInGame, "The game closes for this and opens again after. Progress since the last save will be lost.")
                                          : muiText(kTextCloseGameMenu, "The game closes for this and opens again after.") };
            if (showDialogBox(muiText(kTextCloseGameTitle, "Close the game?"), body, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) == 0) {
                return;
            }
        }
        // Settings changed here are kept.
        if (anyChanged() && confirmApply(edited, false)) {
            if (!applyValues(edited)) return;
        }
        openGameFiles(nullptr);
    }

    void PreferencesScreen::buildRows(MuiContext& ui, const MuiRect& rect)
    {
        if (section >= Section::HandheldControls && section <= Section::HandheldCombat) {
            muiSkinDrawSurfacePanel(rect, ui.pixelsPerDp, MuiSurfaceVariant::RecessedCrt);
        }

        bool showPreview = section == Section::Display && previewValid;
        float previewSpace = showPreview ? std::min(rect.h * 0.45f, ui.dp(tall ? 210.0f : 130.0f)) + ui.dp(tall ? 12.0f : 8.0f) : 0.0f;

        float contentHeight = previewSpace;
        for (const Row& row : rows) {
            if (row.section == section && (!row.shown || row.shown(edited))) {
                contentHeight += rowHeight(ui, row, rect.w);
            }
        }

        if (resetScroll) {
            ui.setScroll("prefs.rows", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("prefs.rows", rect, contentHeight);

        muiPushClip(rect);

        float y = rect.y - offset;
        if (showPreview) {
            // The map with the brightness being chosen.
            MuiRect frame = { rect.x, y, rect.w, previewSpace - ui.dp(8.0f) };
            SDL_Texture* texture = muiRgbaTexture("prefs.preview", preview.data(), previewWidth, previewHeight, previewVersion);
            if (texture != nullptr) {
                muiDrawTexture(texture, muiFitRect(frame, static_cast<float>(previewWidth), static_cast<float>(previewHeight)));
            }
            y += previewSpace;
        }

        for (size_t index = 0; index < rows.size(); index++) {
            const Row& row = rows[index];
            if (row.section != section || (row.shown && !row.shown(edited))) {
                continue;
            }

            float height = rowHeight(ui, row, rect.w);
            MuiRect rowRect = { rect.x, y, rect.w, height };
            if (rowRect.bottom() >= rect.y && rowRect.y <= rect.bottom()) {
                buildRow(ui, index, rowRect);
            }
            y += height;
        }

        muiPopClip();
    }

    float PreferencesScreen::rowHeight(MuiContext& ui, const Row& row, float width) const
    {
        if (row.kind == RowKind::Header) {
            return ui.dp(tall ? 44.0f : 36.0f);
        }

        float height = lineHeight(ui, row);
        size_t optCount = !row.customOptions.empty() ? row.customOptions.size() : row.options.size();
        if (row.kind == RowKind::Choice && optCount >= 3 && width < ui.dp(340.0f)) {
            height += muiMinTouchPx(ui, 36.0f) + ui.dp(4.0f);
        }
        int noteId = row.noteId;
        const char* noteFallback = row.noteFallback;
        if (row.dynamicNote) {
            auto resolved = row.dynamicNote(edited);
            noteId = resolved.first;
            noteFallback = resolved.second;
        }
        if (row.filesAction == FilesAction::OpenCheats && (!inGame || gDude == nullptr)) {
            noteId = 1714;
            noteFallback = "Available in-game only";
        }
        if (noteId != -1) {
            std::u32string note = muiDecodeGameText(muiText(noteId, noteFallback));
            float size = noteSize(ui);
            size_t lines = std::max(muiWrapText(note, width - ui.dp(8.0f), size).size(), static_cast<size_t>(1));
            height += lines * muiLineHeight(size) + ui.dp(tall ? 10.0f : 8.0f);
        }
        return height;
    }

    float PreferencesScreen::lineHeight(MuiContext& ui, const Row& row) const
    {
        // A bit lower over a note, while guaranteeing >= 38dp interactive control height.
        bool hasNote = row.noteId != -1 || static_cast<bool>(row.dynamicNote)
            || (row.filesAction == FilesAction::OpenCheats && (!inGame || gDude == nullptr));
        return ui.dp(tall ? 64.0f : (hasNote ? 50.0f : 54.0f));
    }

    float PreferencesScreen::noteSize(MuiContext& ui) const
    {
        return std::max(muiMinCjkTextPx(ui, 10.5f), ui.dp(tall ? 13.0f : 12.0f));
    }

    void PreferencesScreen::buildRow(MuiContext& ui, size_t index, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        const float touchMin = muiMinTouchPx(ui, 38.0f);
        const float cjkMin = muiMinCjkTextPx(ui, 10.5f);
        Row& row = rows[index];
        std::u32string label = muiDecodeGameText(muiText(row.textId, row.fallback));

        // A group of the section's settings: its name bright, room above.
        if (row.kind == RowKind::Header) {
            muiDrawTextAligned(label, { rect.x + ui.dp(4.0f), rect.y + ui.dp(10.0f), rect.w, rect.h - ui.dp(10.0f) }, ui.dp(tall ? 15.0f : 13.0f), theme.accent, MuiAlign::Start, MuiAlign::Center);
            return;
        }

        muiFillRect({ rect.x, rect.bottom() - ui.dp(1.0f), rect.w, ui.dp(1.0f) }, pal.divider);

        // The label and the control on the first line (a dot when changed,
        // the origin badge), the note under both across the row, wrapped.
        // Choices get more room (several labels side by side), a switch
        // only its own.
        float line = lineHeight(ui, row);
        size_t optCount = !row.customOptions.empty() ? row.customOptions.size() : row.options.size();
        bool wrapChoiceBelow = (row.kind == RowKind::Choice && optCount >= 3 && rect.w < ui.dp(340.0f));
        float controlWidth;
        if (row.kind == RowKind::Choice) {
            controlWidth = wrapChoiceBelow ? (rect.w - ui.dp(8.0f)) : std::min(rect.w * 0.6f, ui.dp(400.0f));
        } else if (row.kind == RowKind::Toggle) {
            controlWidth = ui.dp(52.0f);
        } else if (row.kind == RowKind::Action) {
            controlWidth = std::min(rect.w * 0.46f, ui.dp(220.0f));
        } else {
            controlWidth = std::min(rect.w * 0.48f, ui.dp(300.0f));
        }
        float controlInset = ui.dp(tall ? 12.0f : 6.0f);
        float controlH = std::max(touchMin, line - controlInset * 2.0f);
        MuiRect control = wrapChoiceBelow
            ? MuiRect { rect.x + ui.dp(4.0f), rect.y + line, controlWidth, muiMinTouchPx(ui, 36.0f) }
            : MuiRect { rect.right() - controlWidth, rect.y + (line - controlH) * 0.5f, controlWidth, controlH };
        float x = rect.x + ui.dp(4.0f);
        float labelWidth = wrapChoiceBelow
            ? (rect.w - ui.dp(8.0f))
            : (control.x - x - ui.dp(12.0f));

        int noteId = row.noteId;
        const char* noteFallback = row.noteFallback;
        if (row.dynamicNote) {
            auto resolved = row.dynamicNote(edited);
            noteId = resolved.first;
            noteFallback = resolved.second;
        }
        if (tall) {
            if (noteId == 1684) {
                noteId = 1749;
                noteFallback = "Balances density and touch size for your screen";
            } else if (noteId == 1662) {
                noteId = 1750;
                noteFallback = "Small radar, collapsed party badge & mutex interactive cards";
            }
        }
        if (row.filesAction == FilesAction::OpenCheats && (!inGame || gDude == nullptr)) {
            noteId = 1714;
            noteFallback = "Available in-game only";
        }
        bool hasNote = noteId != -1;
        float labelTop = rect.y;
        float labelHeight = line;
        if (changed(row)) {
            float dot = ui.dp(4.0f);
            muiFillCircle(x + dot, labelTop + labelHeight / 2.0f, dot, pal.warningAccent);
            x += dot * 2.0f + ui.dp(8.0f);
            labelWidth -= dot * 2.0f + ui.dp(8.0f);
        }

        MuiRect labelRect = { x, labelTop, labelWidth, labelHeight };
        std::u32string badge;
        MuiColor badgeColor = pal.textMuted;
        if (row.origin == Origin::Port) {
            badge = muiDecodeGameText(muiText(kTextPortBadge, "port"));
            badgeColor = pal.warningAccent;
        } else if (row.origin == Origin::Ce) {
            badge = U"CE";
        }

        float badgeSize = ui.dp(tall ? 12.0f : 10.0f);
        float badgeWidth = badge.empty() ? 0.0f : muiTextWidth(badge, badgeSize) + ui.dp(10.0f);
        float labelSize = std::max(cjkMin, muiFitTextSize(label, labelRect.w - (badge.empty() ? 0.0f : badgeWidth + ui.dp(6.0f)), ui.dp(tall ? 16.0f : 14.0f), cjkMin));
        muiDrawTextAligned(label, labelRect, labelSize, pal.textPrimary, MuiAlign::Start, MuiAlign::Center);

        if (!badge.empty()) {
            float textWidth = muiTextWidth(label, labelSize);
            float badgeHeight = ui.dp(tall ? 20.0f : 18.0f);
            MuiRect badgeRect = { labelRect.x + textWidth + ui.dp(6.0f), labelRect.centerY() - badgeHeight / 2.0f, badgeWidth, badgeHeight };
            muiStrokeRoundRect(badgeRect, ui.dp(4.0f), ui.dp(1.0f), badgeColor);
            muiDrawTextAligned(badge, badgeRect, badgeSize, badgeColor, MuiAlign::Center, MuiAlign::Center);
        }

        if (hasNote) {
            std::u32string note = muiDecodeGameText(muiText(noteId, noteFallback));
            float size = noteSize(ui);
            float noteLine = muiLineHeight(size);
            float y = rect.y + line + (wrapChoiceBelow ? (muiMinTouchPx(ui, 36.0f) + ui.dp(4.0f)) : 0.0f);
            for (const std::u32string& text : muiWrapText(note, rect.w - ui.dp(8.0f), size)) {
                muiDrawTextAligned(text, { rect.x + ui.dp(4.0f), y, rect.w - ui.dp(8.0f), noteLine }, size, pal.textMuted, MuiAlign::Start, MuiAlign::Center);
                y += noteLine;
            }
        }

        // By its name's text: stays when rows move (automated tests).
        std::string id = "prefs.rows." + std::to_string(row.kind == RowKind::Action ? row.actionButtonTextId : row.textId);
        Values before = edited;
        float value = row.get ? row.get(edited) : 0.0f;

        switch (row.kind) {
        case RowKind::Choice: {
            std::vector<std::u32string> options;
            for (size_t option = 0; option < optCount; option++) {
                options.push_back(optionLabel(row, static_cast<int>(option)));
            }
            int selected = static_cast<int>(value);
            if (ui.segmented(id, control, options, &selected)) {
                _gsound_red_butt_press(-1, 0);
                row.set(edited, static_cast<float>(selected));
                if (row.section >= Section::HandheldControls && row.section <= Section::HandheldCombat) {
                    applyHandheldRowSetting(row.textId, edited);
                    syncHandheldApplied(applied, edited);
                    settingsSave();
                    if (row.textId == 1657) {
                        muiNotify(muiText(1673, "Preset Applied"), MuiNoticeKind::Log);
                    }
                }
            }
            break;
        }
        case RowKind::Toggle: {
            bool on = value != 0.0f;
            MuiRect switchRect = { control.right() - ui.dp(52.0f), control.y, ui.dp(52.0f), control.h };
            if (ui.toggle(id, switchRect, &on)) {
                _gsound_red_butt_press(-1, 0);
                row.set(edited, on ? 1.0f : 0.0f);
                if (row.section >= Section::HandheldControls && row.section <= Section::HandheldCombat) {
                    applyHandheldRowSetting(row.textId, edited);
                    syncHandheldApplied(applied, edited);
                    settingsSave();
                }
            }
            break;
        }
        case RowKind::Slider: {
            float valueRightPad = ui.dp(8.0f);
            float valueWidth = ui.dp(tall ? 64.0f : 56.0f);
            MuiRect track = { control.x + ui.dp(10.0f), control.y, std::max(ui.dp(40.0f), control.w - valueWidth - valueRightPad - ui.dp(20.0f)), control.h };
            bool dragging = false;
            float newValue = ui.slider(id, track, value, row.minValue, row.maxValue, &dragging);
            if (newValue != value) {
                row.set(edited, newValue);
                if (row.section >= Section::HandheldControls && row.section <= Section::HandheldCombat) {
                    applyHandheldRowSetting(row.textId, edited);
                    syncHandheldApplied(applied, edited);
                    if (!dragging) {
                        settingsSave();
                    }
                }
            } else if (!dragging && heldSlider == static_cast<int>(index) && row.section >= Section::HandheldControls && row.section <= Section::HandheldCombat) {
                applyHandheldRowSetting(row.textId, edited);
                syncHandheldApplied(applied, edited);
                settingsSave();
            }

            // Numbers and the game's texts (its code page), inset past the vertical scrollbar.
            std::u32string text = muiDecodeGameText(row.format(row.get(edited)).c_str());
            muiDrawTextAligned(text, { control.right() - valueWidth - valueRightPad, control.y, valueWidth, control.h }, ui.dp(tall ? 14.0f : 12.0f), pal.textMuted, MuiAlign::End, MuiAlign::Center);

            // The window's samples once the finger lets go.
            if (dragging) {
                heldSlider = static_cast<int>(index);
            } else if (heldSlider == static_cast<int>(index)) {
                heldSlider = -1;
                if (row.sample == Sample::SoundEffect) {
                    preferencesPlaySoundEffectSample();
                } else if (row.sample == Sample::Speech) {
                    preferencesPlaySpeechSample();
                }
            }
            break;
        }
        case RowKind::Action: {
            std::u32string btnLabel = muiDecodeGameText(muiText(row.actionButtonTextId, row.actionButtonFallback));
            bool actionEnabled = (row.filesAction != FilesAction::OpenCheats) || (inGame && gDude != nullptr);
            if (!actionEnabled) {
                muiFillRoundRect(control, ui.dp(5.0f), pal.crtBg);
                muiStrokeRoundRect(control, ui.dp(5.0f), ui.dp(1.0f), pal.divider);
                float btnSz = std::max(cjkMin, muiFitTextSize(btnLabel, control.w - ui.dp(8.0f), ui.dp(12.5f), cjkMin));
                muiDrawTextAligned(btnLabel, control, btnSz, pal.textMuted, MuiAlign::Center, MuiAlign::Center);
            } else if (ui.button(id, control, btnLabel, MuiButtonStyle::Primary)) {
                _gsound_red_butt_press(-1, 0);
                pendingFiles = row.filesAction;
            }
            break;
        }
        case RowKind::Header:
            break;
        }

        previewChanges(before);
    }

    void PreferencesScreen::resetHandheldPageDefaults(Section targetSection)
    {
        const Values def = defaultValues();
        switch (targetSection) {
        case Section::HandheldControls:
            edited.abxySwap = def.abxySwap;
            edited.buttonStyle = def.buttonStyle;
            edited.steerMode = def.steerMode;
            edited.rumble = def.rumble;
            edited.rightStickSensitivity = def.rightStickSensitivity;
            edited.cameraFollowMode = def.cameraFollowMode;
            edited.touchWalkConfirm = def.touchWalkConfirm;
            edited.tapDisambiguator = def.tapDisambiguator;
            edited.customWheelSlots = def.customWheelSlots;
            edited.itemLockJunk = def.itemLockJunk;
            edited.loadoutPresetsEnabled = def.loadoutPresetsEnabled;
            edited.lanSaveTransfer = def.lanSaveTransfer;
            edited.cheatsEnabled = def.cheatsEnabled;
            cheatResetAllSustainToggles();
            break;
        case Section::HandheldDisplay:
            edited.hudPreset = def.hudPreset;
            edited.handheldTheme = def.handheldTheme;
            edited.interfaceSize = def.interfaceSize;
            edited.touchHudOpacity = def.touchHudOpacity;
            edited.defaultMapZoomPercent = def.defaultMapZoomPercent;
            edited.gameTextSize = def.gameTextSize;
            edited.font = def.font;
            edited.dialogQuickBar = def.dialogQuickBar;
            edited.dialogFontTier = def.dialogFontTier;
            edited.partyPortraitStrip = def.partyPortraitStrip;
            edited.partyStripCollapsed = def.partyStripCollapsed;
            edited.hudMinimap = def.hudMinimap;
            edited.hudMinimapSize = def.hudMinimapSize;
            edited.automapRichMarkers = def.automapRichMarkers;
            edited.idlePowerSaver = def.idlePowerSaver;
            settings.touch.hud_scale = edited.interfaceSize;
            settings.touch.game_text_scale = edited.gameTextSize;
            settings.touch.font = edited.font;
            muiInvalidateLayout();
            break;
        case Section::HandheldCombat:
            edited.approachAttack = def.approachAttack;
            edited.enemyTurnSpeed = def.enemyTurnSpeed;
            edited.healthBars = def.healthBars;
            edited.hitPreview = def.hitPreview;
            edited.rangePreview = def.rangePreview;
            edited.combatAuto = def.combatAuto;
            edited.combatAutoStyle = def.combatAutoStyle;
            edited.activeSearchPulse = def.activeSearchPulse;
            edited.quickLootPopup = def.quickLootPopup;
            edited.lockTrapAssist = def.lockTrapAssist;
            edited.areaLoot = def.areaLoot;
            edited.autoReloadPrompt = def.autoReloadPrompt;
            edited.endTurnConfirm = def.endTurnConfirm;
            edited.visitedDialogDim = def.visitedDialogDim;
            edited.autosaveRing = def.autosaveRing;
            edited.combatMoveUndo = def.combatMoveUndo;
            edited.worldmapSpeedCtrl = def.worldmapSpeedCtrl;
            break;
        default:
            return;
        }
        applyHandheldValues(edited);
        syncHandheldApplied(applied, edited);
        settingsSave();
        muiNotify(muiText(1665, "Page settings reset and saved"), MuiNoticeKind::Log);
    }

    void PreferencesScreen::runPending()
    {
        if (pendingBgUpdateAction) {
            pendingBgUpdateAction = false;
            AppUpdateState upState = appUpdateState();
            if (upState == AppUpdateState::Downloading) {
                appUpdatePause();
            } else if (upState == AppUpdateState::Available || upState == AppUpdateState::Paused
                || (upState == AppUpdateState::Error && appUpdateError() == AppUpdateError::Download)) {
                appUpdateDownload();
            }
        }
        if (pendingDeleteUpdate) {
            pendingDeleteUpdate = false;
            appUpdateDelete();
        }
        if (pendingLicenses) {
            pendingLicenses = false;
            muiLicensesShow();
        }
        if (pendingReport) {
            pendingReport = false;
            errorReportShowManual();
        }
        if (pendingShareLogs) {
            pendingShareLogs = false;
            errorReportExportLogs();
            muiNotify(muiText(1491, "Diagnostic logs exported"), MuiNoticeKind::Log);
        }
        if (pendingUpdate) {
            pendingUpdate = false;
            if (!inGame && appUpdateHasRelease()) {
                muiUpdateShow();
            } else {
                appUpdateCheck(true);
                waitingUpdate = true;
            }
        }
        if (waitingUpdate && appUpdateState() != AppUpdateState::Checking) {
            waitingUpdate = false;
            if (!inGame && appUpdateHasRelease()) muiUpdateShow();
        }
        if (pendingFiles != FilesAction::None) {
            FilesAction action = pendingFiles;
            pendingFiles = FilesAction::None;
            runFilesAction(action);
        }

        if (pendingReset) {
            pendingReset = false;
            const char* body[] = { muiText(kTextResetBody, "Every setting goes back to its default.") };
            if (showDialogBox(muiText(kTextResetTitle, "Reset all settings?"), body, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) != 0) {
                Values before = edited;
                edited = defaultValues();
                previewChanges(before);
            }
        }

        if (pendingResetPage) {
            pendingResetPage = false;
            Section targetSection = pendingResetPageSection;
            const char* body[] = { muiText(1664, "Reset This Page Defaults") };
            if (showDialogBox(muiText(kTextResetTitle, "Reset all settings?"), body, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) != 0) {
                resetHandheldPageDefaults(targetSection);
            }
        }

        if (pendingApply) {
            pendingApply = false;
            if (confirmApply(edited, false)) {
                if (applyValues(edited)) {
                    applied = currentValues();
                    edited = applied;
                }
            }
        }

        if (pendingBack) {
            pendingBack = false;
            if (confirmApply(edited, true)) {
                if (!applyValues(edited)) return;
            } else {
                // Volumes and brightness as they were.
                preferencesPreview(applied.preferences);
            }
            finished = true;
        }
    }

} // namespace

void muiPreferencesScreenRun(bool inGame)
{
    PreferencesScreen screen(inGame);
    muiPush(&screen);

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE) {
            screen.back();
        }

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            screen.finished = true;
        }

        devAutotestTick();
        renderPresent();

        screen.runPending();

        sharedFpsLimiter.throttle();
    }

    muiRemove(&screen);
}

void muiExchangeSaves(bool import)
{
#ifdef __EMSCRIPTEN__
    // Like Android's activity, the browser overlay waits over the live
    // screen. Asyncify pauses the engine until the user store has been
    // handed back and all filesystem caches have been refreshed.
    webExchangeSaves(import ? "saves_import" : "saves_export");
    inputEventQueueReset();
    // Rotation/browser chrome may have resized SDL behind the overlay. The
    // input reset discarded those events too; apply the current output
    // mapping before rendering the retained screen again.
    handleWindowSizeChanged();
    lsgMobileSavesMayHaveChanged();
#else
    // The app's screen over the game (it waits behind, paused; reads the
    // saves again when back).
    openGameFiles(import ? "saves_import" : "saves_export");
#endif
}

} // namespace fallout
