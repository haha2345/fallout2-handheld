#include "mui.h"
#include "mui_screens.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include "platform/web/window.h"
#endif

#include "color.h"
#include "critter.h"
#include "dbox.h"
#include "dev_autotest.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "input.h"
#include "kb.h"
#include "lan_save_transfer.h"
#include "loadsave.h"
#include "map.h"
#include "mui_skin.h"
#include "object.h"
#include "quest_tracker.h"
#include "save_compatibility.h"
#include "scripts.h"
#include "settings.h"
#include "stat.h"
#include "svga.h"

namespace fallout {

namespace {

    // Texts in `game\ce.msg`.
    constexpr int kTextCancel = 146;
    constexpr int kTextSaveGame = 215;
    constexpr int kTextLoadGame = 216;
    constexpr int kTextSaveTab = 219;
    constexpr int kTextLoadTab = 220;
    constexpr int kTextNewSave = 221;
    constexpr int kTextDescription = 222;
    constexpr int kTextDone = 223;
    constexpr int kTextQuick = 226;
    constexpr int kTextCurrentGame = 227;
    constexpr int kTextDelete = 234;
    constexpr int kTextDeleteWarning = 236;
    constexpr int kTextDeleteFailedTitle = 237;
    constexpr int kTextDeleteFailed = 238;
    constexpr int kTextNoSaves = 239;
    constexpr int kTextLoading = 240;
    constexpr int kTextPermanent = 241;
    constexpr int kTextPermanentFailed = 243;
    constexpr int kTextDeleteTitle = 244;
    constexpr int kTextOtherGame = 329;
    constexpr int kTextModUpdated = 330;
    constexpr int kTextModAdded = 331;
    constexpr int kTextModMissing = 332;
    constexpr int kTextCompatibilityUnknown = 333;
    constexpr int kTextLoadAnywayTitle = 334;
    constexpr int kTextLoadAnyway = 335;
    constexpr int kTextOverwriteSave = 1690;
    constexpr int kTextMoveAndSave = 1691;
    constexpr int kTextOverwriteTitle = 1692;
    constexpr int kTextOverwriteWarning = 1693;
    constexpr int kTextExistingSave = 1694;
    constexpr int kTextNewSaveCurrent = 1695;
    constexpr int kTextConfirmOverwrite = 1696;
    constexpr int kTextManualFullHint = 1697;
    constexpr int kTextQuickMoveHint = 1698;
    constexpr int kTextNowWrite = 1699;
    constexpr int kTextLevelFormat = 1700;
    constexpr int kTextNewManualSlotTag = 1701;
    constexpr int kTextCorruptCleared = 1702;

    // Texts in LSGAME.MSG.
    constexpr int kMessageCorrupt = 112;
    constexpr int kMessageOldVersion = 113;
    constexpr int kMessageSaveError = 132;

    // Description in SAVE.DAT, bytes without the terminator.
    constexpr size_t kDescriptionLength = 29;

    // Encodes a UTF-32 description into the active game charset, stopping
    // before any character whose encoded bytes would exceed [maxBytes] so a
    // multi-byte UTF-8 or DBCS (GBK/Big5) character is never split in half.
    std::string encodeDescriptionWithinLimit(const std::u32string& text, size_t maxBytes)
    {
        std::string encoded;
        encoded.reserve(std::min(maxBytes, text.size() * 3));
        for (char32_t ch : text) {
            std::string piece = muiEncodeGameText(std::u32string(1, ch));
            if (piece.empty()) {
                continue;
            }
            if (encoded.size() + piece.size() > maxBytes) {
                break;
            }
            encoded += piece;
        }
        return encoded;
    }

    std::u32string text(int id, const char* fallback)
    {
        return muiDecodeGameText(muiText(id, fallback));
    }

    // SAVE.DAT thumbnails are palette indices: the game's palette (the
    // screen's one is black while the title screen fades), every pixel
    // opaque (index 0 too).
    void convertThumbnail(const std::vector<unsigned char>& indexed, std::vector<unsigned char>* rgba)
    {
        rgba->resize(indexed.size() * 4);
        for (size_t index = 0; index < indexed.size(); index++) {
            int color = indexed[index] * 3;
            (*rgba)[index * 4] = _cmap[color] << 2;
            (*rgba)[index * 4 + 1] = _cmap[color + 1] << 2;
            (*rgba)[index * 4 + 2] = _cmap[color + 2] << 2;
            (*rgba)[index * 4 + 3] = 255;
        }
    }

    std::u32string gameDateText(int day, int month, int year, unsigned int gameTime)
    {
        // Game time is in tenths of a second.
        unsigned int minutes = gameTime / 600;
        char date[48];
        snprintf(date, sizeof(date), "%02d.%02d.%04d  %02u:%02u", day, month, year, minutes / 60 % 24, minutes % 60);
        return muiDecodeUtf8(date);
    }

    struct SlotRow {
        int slot;
        MobileSaveSlotInfo info;
        // Against the game's files now (save_compatibility.h).
        SaveCompatibility compatibility = SaveCompatibility::kSame;
        std::vector<SaveCompatibilityChange> changes;
        // The tall layout's thumbnail (SAVE.DAT's), read when first shown.
        std::vector<unsigned char> thumbnail;
        bool thumbnailRead = false;
    };

    // "mods/rpu.dat" -> "rpu.dat".
    std::string archiveName(const std::string& path)
    {
        size_t slash = path.find_last_of('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }

    // What differs, as the details show it (game text).
    std::string changeText(const SaveCompatibilityChange& change)
    {
        const char* format;
        switch (change.kind) {
        case SaveCompatibilityChange::Kind::kGameChanged:
            return muiText(kTextOtherGame, "Other main game files");
        case SaveCompatibilityChange::Kind::kModUpdated:
            format = muiText(kTextModUpdated, "Mod updated: %s");
            break;
        case SaveCompatibilityChange::Kind::kModAdded:
            format = muiText(kTextModAdded, "Mod added: %s");
            break;
        default:
            format = muiText(kTextModMissing, "Mod missing: %s");
            break;
        }
        char line[160];
        snprintf(line, sizeof(line), format, archiveName(change.name).c_str());
        return line;
    }

    std::u32string formatSlotTag(int slot)
    {
        char buf[24];
        snprintf(buf, sizeof(buf), "SLOT%02d", slot + 1);
        return muiDecodeUtf8(buf);
    }

    std::u32string formatLevelText(int level)
    {
        if (level <= 0) {
            return {};
        }
        char buf[32];
        snprintf(buf, sizeof(buf), muiText(kTextLevelFormat, "Lv.%d"), level);
        return muiDecodeGameText(buf);
    }

    std::u32string formatCreatedTimestamp(std::int64_t createdSeconds)
    {
        if (createdSeconds <= 0) {
            return {};
        }
        std::time_t created = static_cast<std::time_t>(createdSeconds);
        const std::tm* local = std::localtime(&created);
        if (local == nullptr) {
            return {};
        }
        char date[48];
        std::strftime(date, sizeof(date), "%d.%m.%Y  %H:%M:%S", local);
        return muiDecodeUtf8(date);
    }

    struct OverwriteConfirmData {
        int oldSlot = -1;
        int targetSlot = -1;
        bool oldIsQuick = false;
        bool oldOccupied = false;
        std::u32string oldTitle;
        std::u32string oldCharacter;
        int oldLevel = -1;
        std::u32string oldPlace;
        std::u32string oldGameDate;
        std::u32string oldCreated;
        std::u32string oldWarning;
        std::u32string newTitle;
        std::u32string newCharacter;
        int newLevel = -1;
        std::u32string newPlace;
        std::u32string newGameDate;
    };

    // Centered 2-step overwrite confirmation modal (OLD vs NEW comparison).
    // Default gamepad focus stays on Cancel (`overwrite.cancel` registered first).
    class OverwriteConfirmScreen : public MuiScreen {
    public:
        explicit OverwriteConfirmScreen(const OverwriteConfirmData& confirmData)
            : data(confirmData)
        {
            modal = true;
            animated = true;
        }

        bool confirmed = false;

        void back() override
        {
            confirmed = false;
            finished = true;
        }

        void key(int keyCode) override
        {
            if (keyCode == KEY_ESCAPE || keyCode == KEY_UPPERCASE_N || keyCode == KEY_LOWERCASE_N) {
                back();
            }
        }

        void build(MuiContext& ui) override
        {
            if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
                back();
                return;
            }

            const MuiThemePalette& pal = muiSkinPalette();
            bool tall = muiIsTallContent(ui);
            ui.dim();

            MuiRect safe = ui.safeRect().inset(ui.dp(10.0f));
            float minBtnH = muiMinTouchPx(ui, 38.0f);
            float minTextPx = muiMinCjkTextPx(ui, 10.5f);
            float pad = ui.dp(tall ? 16.0f : 12.0f);
            float gap = ui.dp(tall ? 10.0f : 8.0f);
            float cardW = std::min(safe.w, ui.dp(540.0f));
            bool stacked = cardW < ui.dp(460.0f);
            float innerW = cardW - pad * 2.0f;

            float titleSize = std::max(ui.dp(tall ? 19.0f : 16.0f), minTextPx);
            float subSize = std::max(ui.dp(tall ? 13.5f : 11.5f), minTextPx);
            float boxHeaderSize = std::max(ui.dp(tall ? 13.5f : 11.5f), minTextPx);
            float boxBodySize = std::max(ui.dp(tall ? 13.0f : 11.5f), minTextPx);
            float titleH = muiLineHeight(titleSize);
            float subH = muiLineHeight(subSize);
            float lineH = muiLineHeight(boxBodySize) + ui.dp(2.0f);
            float boxPad = ui.dp(tall ? 10.0f : 8.0f);
            float btnH = std::max(ui.dp(tall ? 46.0f : 40.0f), minBtnH);

            std::u32string subtitle = data.oldIsQuick
                ? text(kTextQuickMoveHint, "Replaces quick save and moves it to a permanent slot")
                : text(kTextOverwriteWarning, "The existing save will be permanently replaced.");

            auto buildLines = [&](bool isNewBox) {
                std::vector<std::pair<std::u32string, MuiColor>> lines;
                if (!isNewBox) {
                    std::u32string slotTag = formatSlotTag(data.oldSlot);
                    if (data.oldIsQuick) {
                        slotTag += U"  [" + text(kTextQuick, "Quick") + U"]";
                    }
                    lines.push_back({ slotTag, pal.textMuted });
                    lines.push_back({ data.oldTitle, data.oldOccupied ? pal.textPrimary : pal.dangerFg });
                    if (data.oldOccupied) {
                        std::u32string charLine = data.oldCharacter;
                        std::u32string lvl = formatLevelText(data.oldLevel);
                        if (!lvl.empty()) {
                            charLine = charLine.empty() ? lvl : (charLine + U"  " + lvl);
                        }
                        if (!charLine.empty()) {
                            lines.push_back({ charLine, pal.phosphorBright });
                        }
                        if (!data.oldPlace.empty()) {
                            lines.push_back({ data.oldPlace, pal.textPrimary });
                        }
                        std::u32string timeLine = data.oldGameDate;
                        if (!data.oldCreated.empty()) {
                            timeLine = timeLine.empty() ? data.oldCreated : (timeLine + U"  " + data.oldCreated);
                        }
                        if (!timeLine.empty()) {
                            lines.push_back({ timeLine, pal.textMuted });
                        }
                    }
                    if (!data.oldWarning.empty()) {
                        lines.push_back({ data.oldWarning, pal.dangerFg });
                    }
                } else {
                    std::u32string slotTag = formatSlotTag(data.targetSlot);
                    if (data.oldIsQuick) {
                        slotTag += U"  " + text(kTextNewManualSlotTag, "-> New Manual Slot");
                    }
                    lines.push_back({ slotTag, pal.phosphorPrimary });
                    lines.push_back({ data.newTitle, pal.phosphorBright });
                    std::u32string charLine = data.newCharacter;
                    std::u32string lvl = formatLevelText(data.newLevel);
                    if (!lvl.empty()) {
                        charLine = charLine.empty() ? lvl : (charLine + U"  " + lvl);
                    }
                    if (!charLine.empty()) {
                        lines.push_back({ charLine, pal.textPrimary });
                    }
                    if (!data.newPlace.empty()) {
                        lines.push_back({ data.newPlace, pal.textPrimary });
                    }
                    std::u32string timeLine = data.newGameDate;
                    std::u32string nowTag = text(kTextNowWrite, "Now (ready to write)");
                    timeLine = timeLine.empty() ? nowTag : (timeLine + U"  " + nowTag);
                    lines.push_back({ timeLine, pal.textMuted });
                }
                return lines;
            };

            auto oldLines = buildLines(false);
            auto newLines = buildLines(true);

            auto boxHeightFor = [&](size_t count) {
                return boxPad * 2.0f + muiLineHeight(boxHeaderSize) + ui.dp(4.0f) + static_cast<float>(count) * lineH;
            };

            float oldBoxH = boxHeightFor(oldLines.size());
            float newBoxH = boxHeightFor(newLines.size());
            float diffAreaH = stacked ? (oldBoxH + gap + newBoxH) : std::max(oldBoxH, newBoxH);

            float chromeH = pad * 2.0f + titleH + ui.dp(4.0f) + subH + gap + gap + btnH;
            float maxScrollH = std::max(ui.dp(80.0f), safe.h - chromeH);
            float visibleDiffH = std::min(diffAreaH, maxScrollH);
            float cardH = std::min(safe.h, chromeH + visibleDiffH);

            float appear = ui.appear();
            MuiRect card = {
                safe.centerX() - cardW / 2.0f,
                safe.centerY() - cardH / 2.0f + (1.0f - appear) * ui.dp(10.0f),
                cardW,
                cardH,
            };
            muiSkinDrawSurfacePanel(card, ui.pixelsPerDp, MuiSurfaceVariant::Window);

            float y = card.y + pad;
            std::u32string heading = text(kTextOverwriteTitle, "Overwrite this save?");
            muiDrawTextAligned(heading, { card.x + pad, y, innerW, titleH },
                muiFitTextSize(heading, innerW, titleSize, minTextPx), pal.dangerFg, MuiAlign::Center, MuiAlign::Center);
            y += titleH + ui.dp(4.0f);

            muiDrawTextAligned(subtitle, { card.x + pad, y, innerW, subH },
                muiFitTextSize(subtitle, innerW, subSize, minTextPx), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
            y += subH + gap;

            MuiRect diffRect = { card.x + pad, y, innerW, visibleDiffH };
            auto drawBox = [&](const MuiRect& boxRect, const std::u32string& boxLabel, MuiColor fill, MuiColor border, MuiColor labelColor,
                               const std::vector<std::pair<std::u32string, MuiColor>>& lines) {
                muiFillRoundRect(boxRect, ui.dp(6.0f), fill);
                muiStrokeRoundRect(boxRect, ui.dp(6.0f), ui.dp(1.2f), border);
                float bx = boxRect.x + boxPad;
                float bw = boxRect.w - boxPad * 2.0f;
                float by = boxRect.y + boxPad;
                float bh = muiLineHeight(boxHeaderSize);
                muiDrawTextAligned(boxLabel, { bx, by, bw, bh },
                    muiFitTextSize(boxLabel, bw, boxHeaderSize, minTextPx), labelColor, MuiAlign::Start, MuiAlign::Center);
                by += bh + ui.dp(4.0f);
                for (const auto& entry : lines) {
                    float sz = muiFitTextSize(entry.first, bw, boxBodySize, minTextPx);
                    muiDrawTextAligned(entry.first, { bx, by, bw, lineH }, sz, entry.second, MuiAlign::Start, MuiAlign::Center);
                    by += lineH;
                }
            };

            if (stacked) {
                float offset = ui.scroll("overwrite.diff", diffRect, diffAreaH);
                muiPushClip(diffRect);
                MuiRect oldRect = { diffRect.x, diffRect.y - offset, diffRect.w, oldBoxH };
                MuiRect newRect = { diffRect.x, oldRect.bottom() + gap, diffRect.w, newBoxH };
                drawBox(oldRect, text(kTextExistingSave, "Existing save"), pal.dangerFill, pal.dangerBorder, pal.dangerFg, oldLines);
                drawBox(newRect, text(kTextNewSaveCurrent, "New save (current)"), pal.crtBg, pal.phosphorPrimary, pal.phosphorPrimary, newLines);
                muiPopClip();
            } else {
                float offset = ui.scroll("overwrite.diff", diffRect, diffAreaH);
                muiPushClip(diffRect);
                float colW = (innerW - gap) / 2.0f;
                MuiRect oldRect = { diffRect.x, diffRect.y - offset, colW, diffAreaH };
                MuiRect newRect = { oldRect.right() + gap, diffRect.y - offset, colW, diffAreaH };
                drawBox(oldRect, text(kTextExistingSave, "Existing save"), pal.dangerFill, pal.dangerBorder, pal.dangerFg, oldLines);
                drawBox(newRect, text(kTextNewSaveCurrent, "New save (current)"), pal.crtBg, pal.phosphorPrimary, pal.phosphorPrimary, newLines);
                muiPopClip();
            }

            float btnW = (innerW - gap) / 2.0f;
            float btnY = card.bottom() - pad - btnH;
            MuiRect cancelRect = { card.x + pad, btnY, btnW, btnH };
            MuiRect confirmRect = { cancelRect.right() + gap, btnY, btnW, btnH };

            // Register Cancel first so gamepad focus defaults safely to Cancel.
            if (ui.button("overwrite.cancel", cancelRect, text(kTextCancel, "Cancel"), MuiButtonStyle::Normal)) {
                confirmed = false;
                finished = true;
            }
            if (ui.button("overwrite.confirm", confirmRect, text(kTextConfirmOverwrite, "Confirm overwrite"), MuiButtonStyle::Danger)) {
                confirmed = true;
                finished = true;
            }

            if (ui.tappedOutside(card)) {
                back();
            }
        }

    private:
        OverwriteConfirmData data;
    };

    // Save / load screen: the saves newest first (the game's slots aren't
    // shown, quick saves are marked), the selected one's picture and details
    // at the right, its actions under them. Saving creates a new save or
    // overwrites an existing manual/quick save with 2-step confirmation.
    class LoadSaveScreen : public MuiScreen {
    public:
        LoadSaveScreen(bool save, bool mainMenu);

        // From the title menu the window is over its picture.
        bool coversScreen() override { return !muiUsesWindows() || fromMainMenu; }
        bool isGameScreen() override { return true; }
        void build(MuiContext& ui) override;
        void back() override;
        void key(int keyCode) override;

        // Game menu's or the title screen's preview of the current game.
        void captureCurrentGame();
        void refresh();
        // Runs what was tapped (dialog boxes, saving, loading) after the
        // frame.
        void runPending();

        int result = 0;
        bool saving;

    private:
        bool fromMainMenu;

        std::vector<SlotRow> rows;
        // Changes when the rows are read again (their thumbnails' textures).
        unsigned int rowsVersion = 0;
        // Tablet windows: the roomy layout (`muiIsTallContent`).
        bool tall = false;
        int selected = -1;
        // Slot of a new save (the "New save" row), -1 - none left.
        int newSlot = -1;
        bool resetScroll = true;

        std::u32string description;
        std::u32string descriptionBeforeEdit;
        bool editing = false;
        bool loading = false;
        int selectedPlayerLevel = -1;

        int pendingAction = -1;
        int pendingDelete = -1;
        int pendingPermanent = -1;
        bool pendingLanTransfer = false;

        // Selected save's picture: the wide one of saves made with the
        // mobile UI, otherwise the thumbnail; the current game's for a new
        // save.
        struct Picture {
            std::vector<unsigned char> rgba;
            int width = 0;
            int height = 0;
            bool valid = false;
        };
        Picture picture;
        Picture currentGame;
        unsigned int pictureVersion = 0;

        const MobileSaveSlotInfo* infoFor(int slot) const;
        const SlotRow* rowFor(int slot) const;
        void select(int slot);
        std::u32string placeOf(const MobileSaveSlotInfo& info) const;
        std::u32string titleOf(const MobileSaveSlotInfo& info) const;

        void buildTabs(MuiContext& ui, const MuiRect& list);
        void buildList(MuiContext& ui, const MuiRect& list);
        void buildTallRow(MuiContext& ui, SlotRow& row, const MuiRect& rect, bool isSelected);
        void buildDetails(MuiContext& ui, const MuiRect& details);
        void buildDescriptionEditor(MuiContext& ui);
        void buildLoadingPlate(MuiContext& ui);
        void closeEditor(bool keep);

        void saveGame(int slot);
        void loadGame(int slot);
        void deleteSave(int slot);
        void makePermanent(int slot);
    };

    LoadSaveScreen::LoadSaveScreen(bool save, bool mainMenu)
        : saving(save)
        , fromMainMenu(mainMenu)
    {
        modal = true;
    }

    void LoadSaveScreen::back()
    {
        if (loading) {
            return;
        }

        if (editing) {
            closeEditor(false);
        } else {
            finished = true;
        }
    }

    void LoadSaveScreen::key(int keyCode)
    {
        if (loading) {
            return;
        }

        if (editing) {
            if (keyCode == KEY_BACKSPACE || keyCode == KEY_DELETE) {
                if (!description.empty()) {
                    description.pop_back();
                }
            } else if (keyCode == KEY_RETURN) {
                closeEditor(true);
            }
        } else if (keyCode == KEY_RETURN && selected != -1) {
            pendingAction = selected;
        }
    }

    void LoadSaveScreen::captureCurrentGame()
    {
        std::vector<unsigned char> thumbnail(kMobileSavePreviewWidth * kMobileSavePreviewHeight);
        if (lsgMobileCaptureWidePreview(&currentGame.rgba, &currentGame.width, &currentGame.height)) {
            currentGame.valid = true;
        } else if (lsgMobileCapturePreview(thumbnail.data(), thumbnail.size())) {
            convertThumbnail(thumbnail, &currentGame.rgba);
            currentGame.width = kMobileSavePreviewWidth;
            currentGame.height = kMobileSavePreviewHeight;
            currentGame.valid = true;
        }
    }

    void LoadSaveScreen::refresh()
    {
        lsgMobileRefreshSlots();
        newSlot = lsgFindFreeManualSlot();

        rows.clear();
        rowsVersion++;
        for (int slot = 0; slot < lsgGetTotalSlotCount(); slot++) {
            MobileSaveSlotInfo info;
            if (lsgMobileGetSlotInfo(slot, &info) && info.state != MobileSaveSlotState::Empty) {
                SlotRow row { slot, info };
                if (info.state == MobileSaveSlotState::Occupied) {
                    row.compatibility = saveCompatibilityCheck(slot, &row.changes);
                    devAutotestNote("  save slot %d: compatibility %d, %d changes%s%s\n", slot + 1, static_cast<int>(row.compatibility), static_cast<int>(row.changes.size()),
                        row.changes.empty() ? "" : ", first: ", row.changes.empty() ? "" : changeText(row.changes.front()).c_str());
                }
                rows.push_back(row);
            }
        }

        // Newest first; saves of the same time keep the slots' order.
        std::stable_sort(rows.begin(), rows.end(), [](const SlotRow& a, const SlotRow& b) {
            return a.info.order > b.info.order;
        });

        resetScroll = true;
        if (selected == -1 || (selected != newSlot && infoFor(selected) == nullptr)) {
            if (saving && newSlot != -1) {
                selected = newSlot;
            } else {
                selected = rows.empty() ? -1 : rows.front().slot;
            }
        }
        select(selected);
    }

    const MobileSaveSlotInfo* LoadSaveScreen::infoFor(int slot) const
    {
        const SlotRow* row = rowFor(slot);
        return row != nullptr ? &row->info : nullptr;
    }

    const SlotRow* LoadSaveScreen::rowFor(int slot) const
    {
        for (const SlotRow& row : rows) {
            if (row.slot == slot) {
                return &row;
            }
        }
        return nullptr;
    }

    void LoadSaveScreen::select(int slot)
    {
        selected = slot;
        selectedPlayerLevel = -1;
        picture.valid = false;
        pictureVersion++;

        if (slot != -1 && slot == newSlot) {
            // A new save: no description, the list shows where it's made.
            description.clear();
            picture = currentGame;
            return;
        }

        const MobileSaveSlotInfo* info = infoFor(slot);
        if (info == nullptr) {
            description.clear();
            return;
        }

        if (info->state != MobileSaveSlotState::Occupied) {
            description.clear();
            return;
        }

        description = muiDecodeGameText(info->description);
        selectedPlayerLevel = questTrackerReadSlotPlayerLevel(slot);

        if (lsgMobileReadWidePreview(slot, &picture.rgba, &picture.width, &picture.height)) {
            picture.valid = true;
            return;
        }

        std::vector<unsigned char> thumbnail(kMobileSavePreviewWidth * kMobileSavePreviewHeight);
        if (lsgMobileReadPreview(slot, thumbnail.data(), thumbnail.size())) {
            convertThumbnail(thumbnail, &picture.rgba);
            picture.width = kMobileSavePreviewWidth;
            picture.height = kMobileSavePreviewHeight;
            picture.valid = true;
        }
    }

    std::u32string LoadSaveScreen::placeOf(const MobileSaveSlotInfo& info) const
    {
        return muiPlaceText(info.map, info.elevation);
    }

    // Description, otherwise where it was made; broken saves as the game's
    // list shows them.
    std::u32string LoadSaveScreen::titleOf(const MobileSaveSlotInfo& info) const
    {
        switch (info.state) {
        case MobileSaveSlotState::Occupied:
            return info.description[0] != '\0' ? muiDecodeGameText(info.description) : placeOf(info);
        case MobileSaveSlotState::OldVersion:
            return muiDecodeGameText(lsgGetMessage(kMessageOldVersion));
        default:
            return muiDecodeGameText(lsgGetMessage(kMessageCorrupt));
        }
    }

    void LoadSaveScreen::closeEditor(bool keep)
    {
        if (!keep) {
            description = descriptionBeforeEdit;
        }
        editing = false;
        endTextInput();
    }

    void LoadSaveScreen::build(MuiContext& ui)
    {
        // The keyboard sheet and the loading plate keep the screen visible
        // under them, not touchable.
        bool interactive = ui.isInteractive;
        if (editing || loading) {
            ui.isInteractive = false;
        }

        // Opaque over the map, or a window over it (the title menu's
        // picture).
        const MuiThemePalette& pal = muiSkinPalette();
        MuiScreenFrame frame = muiScreenFrame(ui, pal.screenBg, fromMainMenu);
        const MuiRect& content = frame.content;

        if (muiGameScreenTabs(ui, frame.tabs, "loadsave", MuiGameScreenTab::None, false) == MuiGameScreenTab::Back || frame.tappedOutside) {
            back();
        }

        // List at the left (under the save / load switch in game), details
        // up to the top at the right.
        tall = muiIsTallContent(ui);
        bool compact = muiIsCompactContent(ui) && !tall;
        float gap = ui.dp(tall ? 12.0f : (compact ? 6.0f : 8.0f));
        float minBtnH = muiMinTouchPx(ui, 38.0f);
        float switchHeight = std::max(ui.dp(tall ? 48.0f : 38.0f), minBtnH);
        bool showLanBtn = false;
#if !defined(__EMSCRIPTEN__)
        showLanBtn = settings.handheld.lan_save_transfer;
#endif
        bool topFullBar = compact && content.w < ui.dp(460.0f);
        float tabsHeight = (!fromMainMenu || showLanBtn) ? switchHeight + ui.dp(tall ? 10.0f : (compact ? 6.0f : 8.0f)) : 0.0f;

        MuiRect list;
        MuiRect details;
        if (topFullBar) {
            float listWidth = (content.w - gap) * 0.48f;
            list = { content.x, content.y + tabsHeight, listWidth, content.h - tabsHeight };
            details = { list.right() + gap, content.y + tabsHeight, content.right() - list.right() - gap, content.h - tabsHeight };

            if (!fromMainMenu) {
                if (showLanBtn) {
                    float qrW = std::min(content.w * 0.30f, ui.dp(106.0f));
                    buildTabs(ui, { content.x, content.y, content.w - qrW - ui.dp(4.0f), switchHeight });
                    MuiRect qrRect = { content.right() - qrW, content.y, qrW, switchHeight };
                    if (ui.button("loadsave.lan_qr", qrRect, text(1606, "QR Share"), MuiButtonStyle::Normal)) {
                        pendingLanTransfer = true;
                    }
                } else {
                    buildTabs(ui, { content.x, content.y, content.w, switchHeight });
                }
            } else if (showLanBtn) {
                MuiRect qrRect = { content.x, content.y, content.w, switchHeight };
                if (ui.button("loadsave.lan_qr", qrRect, text(1604, "LAN QR Save Transfer"), MuiButtonStyle::Normal)) {
                    pendingLanTransfer = true;
                }
            }
        } else {
            float listWidth = content.w * 0.44f - gap / 2.0f;
            list = { content.x, content.y + tabsHeight, listWidth, content.h - tabsHeight };
            details = { list.right() + gap, content.y, content.right() - list.right() - gap, content.h };

            if (!fromMainMenu) {
                if (showLanBtn) {
                    float qrW = std::min(list.w * 0.34f, ui.dp(106.0f));
                    buildTabs(ui, { list.x, content.y, list.w - qrW - ui.dp(4.0f), switchHeight });
                    MuiRect qrRect = { list.right() - qrW, content.y, qrW, switchHeight };
                    if (ui.button("loadsave.lan_qr", qrRect, text(1606, "QR Share"), MuiButtonStyle::Normal)) {
                        pendingLanTransfer = true;
                    }
                } else {
                    buildTabs(ui, { list.x, content.y, list.w, switchHeight });
                }
            } else if (showLanBtn) {
                MuiRect qrRect = { list.x, content.y, list.w, switchHeight };
                if (ui.button("loadsave.lan_qr", qrRect, text(1604, "LAN QR Save Transfer"), MuiButtonStyle::Normal)) {
                    pendingLanTransfer = true;
                }
            }
        }

        buildList(ui, list);
        buildDetails(ui, details);

        ui.isInteractive = interactive;

        if (editing) {
            buildDescriptionEditor(ui);
        }

        if (loading) {
            buildLoadingPlate(ui);
        }
    }

    void LoadSaveScreen::buildTabs(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        std::u32string saveLabel = text(kTextSaveTab, "Save");
        std::u32string loadLabel = text(kTextLoadTab, "Load");
        // The buttons' own text size and padding.
        MuiTabRow tabRow = muiLayoutTabRow(rect, { saveLabel, loadLabel }, ui.dp(4.0f), ui.dp(theme.padding), ui.dp(theme.buttonTextSize), ui.dp(10.0f));
        const MuiRect& saveTab = tabRow.cells[0];
        const MuiRect& loadTab = tabRow.cells[1];

        if (ui.button("loadsave.save_tab", saveTab, saveLabel, saving ? MuiButtonStyle::Primary : MuiButtonStyle::Normal)) {
            saving = true;
            select(newSlot != -1 ? newSlot : selected);
        }

        if (ui.button("loadsave.load_tab", loadTab, loadLabel, saving ? MuiButtonStyle::Normal : MuiButtonStyle::Primary)) {
            saving = false;
            if (selected == newSlot) {
                select(rows.empty() ? -1 : rows.front().slot);
            }
        }
    }

    void LoadSaveScreen::buildList(MuiContext& ui, const MuiRect& list)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        muiSkinDrawSurfacePanel(list, ui.pixelsPerDp, MuiSurfaceVariant::Card);

        bool compact = muiIsCompactContent(ui) && !tall;
        MuiRect inner = list.inset(ui.dp(tall ? 8.0f : (compact ? 5.0f : 6.0f)));
        float minBtnH = muiMinTouchPx(ui, 38.0f);
        float minTextPx = muiMinCjkTextPx(ui, 10.5f);
        // Tall: a thumbnail and three lines.
        float rowHeight = tall ? ui.dp(84.0f) : std::max(ui.dp(50.0f), minBtnH + ui.dp(10.0f));
        float newRowHeight = tall ? ui.dp(56.0f) : rowHeight;
        bool hasNewRow = saving && newSlot != -1;

        if (!hasNewRow && rows.empty()) {
            muiDrawTextAligned(text(kTextNoSaves, "No saved games yet."), inner, std::max(ui.dp(14.0f), minTextPx), pal.textMuted, MuiAlign::Center, MuiAlign::Center);
            return;
        }

        // "New save" stays at the top, the saves scroll under it.
        MuiRect scrollArea = inner;
        if (hasNewRow) {
            scrollArea.y += newRowHeight;
            scrollArea.h -= newRowHeight;
        }

        if (resetScroll) {
            ui.setScroll("loadsave.slots", 0.0f);
            resetScroll = false;
        }
        float offset = ui.scroll("loadsave.slots", scrollArea, rows.size() * rowHeight);

        float numberWidth = ui.dp(compact ? 22.0f : 31.0f);
        float badgeWidth = ui.dp(43.0f);
        int count = static_cast<int>(rows.size()) + (hasNewRow ? 1 : 0);
        for (int index = 0; index < count; index++) {
            bool isNew = hasNewRow && index == 0;
            int rowIndex = hasNewRow ? index - 1 : index;
            int slot = isNew ? newSlot : rows[rowIndex].slot;

            MuiRect clip = isNew ? inner : scrollArea;
            MuiRect rect = isNew
                ? MuiRect { inner.x, inner.y, inner.w, newRowHeight - ui.dp(3.0f) }
                : MuiRect { inner.x, scrollArea.y + rowIndex * rowHeight - offset, inner.w, rowHeight - ui.dp(3.0f) };
            if (rect.bottom() < clip.y || rect.y > clip.bottom()) {
                continue;
            }

            muiPushClip(clip);

            bool isRowSelected = (selected == slot);
            if (isRowSelected) {
                muiFillRoundRect(rect, ui.dp(5.0f), pal.selectedFill);
            }

            MuiRect touchRect = rect;
            touchRect.y = std::max(rect.y, clip.y);
            touchRect.h = std::min(rect.bottom(), clip.bottom()) - touchRect.y;
            if (ui.touchable("loadsave.slots." + std::to_string(slot + 1), touchRect)) {
                select(slot);
            }

            float textX = rect.x + numberWidth + ui.dp(compact ? 8.0f : 13.0f);
            float textWidth = rect.right() - textX - ui.dp(5.0f);

            if (tall && !isNew) {
                buildTallRow(ui, rows[rowIndex], rect, isRowSelected);
                muiPopClip();
                continue;
            }

            if (isNew) {
                muiStrokeRoundRect(rect, ui.dp(5.0f), ui.dp(1.0f), isRowSelected ? pal.selectedFg : theme.accent);
                std::u32string title = U"+ " + text(kTextNewSave, "New save");
                muiDrawTextAligned(title, { textX, rect.y, textWidth, rect.h },
                    muiFitTextSize(title, textWidth, std::max(ui.dp(15.0f), minTextPx), minTextPx),
                    isRowSelected ? pal.selectedFg : theme.accent, MuiAlign::Start, MuiAlign::Center);
                muiPopClip();
                continue;
            }

            const MobileSaveSlotInfo& info = rows[rowIndex].info;

            // Position in the list, newest first.
            std::string number = std::to_string(rowIndex + 1);
            muiDrawTextAligned(muiDecodeUtf8(number.c_str()), { rect.x + ui.dp(2.0f), rect.y, numberWidth, rect.h },
                std::max(ui.dp(11.5f), minTextPx), isRowSelected ? pal.selectedFg.withAlpha(200) : pal.textMuted, MuiAlign::End, MuiAlign::Center);

            float badgeRight = rect.right() - ui.dp(2.0f);
            bool rowQuick = lsgMobileIsQuickSlot(slot);
            if (!compact && rowQuick) {
                textWidth -= badgeWidth;
                muiDrawTextAligned(text(kTextQuick, "Quick"), { badgeRight - badgeWidth, rect.y, badgeWidth, rect.h },
                    std::max(ui.dp(10.5f), minTextPx), isRowSelected ? pal.selectedFg : pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
                badgeRight -= badgeWidth;
            }

            // Made with other game files: likely works (?) or not (x).
            SaveCompatibility compatibility = rows[rowIndex].compatibility;
            if (compatibility == SaveCompatibility::kLikely || compatibility == SaveCompatibility::kUnlikely) {
                float markWidth = ui.dp(20.0f);
                textWidth -= markWidth;
                bool unlikely = compatibility == SaveCompatibility::kUnlikely;
                MuiColor markColor = unlikely ? (isRowSelected ? pal.selectedFg : pal.dangerFg) : (isRowSelected ? pal.selectedFg : pal.warningAccent);
                muiDrawTextAligned(unlikely ? U"\u00D7" : U"?", { badgeRight - markWidth, rect.y, markWidth, rect.h },
                    ui.dp(unlikely ? 18.0f : 15.0f), markColor, MuiAlign::Center, MuiAlign::Center);
            }

            bool occupied = info.state == MobileSaveSlotState::Occupied;
            std::u32string title = titleOf(info);
            MuiColor titleColor = !occupied ? (isRowSelected ? pal.selectedFg : pal.dangerFg) : (isRowSelected ? pal.selectedFg : pal.textPrimary);
            MuiRect titleRect = { textX, rect.y + ui.dp(2.0f), textWidth, ui.dp(23.0f) };
            muiDrawTextAligned(title, titleRect, muiFitTextSize(title, textWidth, std::max(ui.dp(14.5f), minTextPx), minTextPx), titleColor, MuiAlign::Start, MuiAlign::Center);

            // Under the description where it was made; under the place
            // (no description) the game's date. Compact mode puts [Quick] here.
            MuiRect subRect = { textX, rect.y + ui.dp(25.0f), rect.right() - textX - ui.dp(4.0f), ui.dp(19.0f) };
            if (compact && rowQuick) {
                std::u32string quickLabel = text(kTextQuick, "Quick");
                float quickSize = minTextPx;
                float quickW = std::min(subRect.w * 0.42f, muiTextWidth(quickLabel, quickSize) + ui.dp(6.0f));
                muiDrawTextAligned(quickLabel, { subRect.right() - quickW, subRect.y, quickW, subRect.h },
                    muiFitTextSize(quickLabel, quickW, quickSize, minTextPx), isRowSelected ? pal.selectedFg : pal.warningAccent, MuiAlign::End, MuiAlign::Center);
                subRect.w -= quickW + ui.dp(4.0f);
            }
            if (occupied && subRect.w > ui.dp(12.0f)) {
                std::u32string subtitle = info.description[0] != '\0'
                    ? placeOf(info)
                    : gameDateText(info.gameDay, info.gameMonth, info.gameYear, info.gameTime);
                muiDrawTextAligned(subtitle, subRect, muiFitTextSize(subtitle, subRect.w, std::max(ui.dp(11.5f), minTextPx), minTextPx),
                    isRowSelected ? pal.selectedFg.withAlpha(210) : pal.textMuted, MuiAlign::Start, MuiAlign::Center);
            }

            muiPopClip();
        }
    }

    // Tall layout's row: the save's thumbnail, its title, where, when in
    // the game; quick saves and saves of other game files marked at the
    // right.
    void LoadSaveScreen::buildTallRow(MuiContext& ui, SlotRow& row, const MuiRect& rect, bool isSelected)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        const MobileSaveSlotInfo& info = row.info;
        bool occupied = info.state == MobileSaveSlotState::Occupied;

        MuiRect thumbnail = { rect.x + ui.dp(8.0f), rect.centerY() - ui.dp(32.5f), ui.dp(104.0f), ui.dp(65.0f) };
        muiFillRoundRect(thumbnail, ui.dp(4.0f), pal.crtBg);
        if (occupied && !row.thumbnailRead) {
            row.thumbnailRead = true;
            std::vector<unsigned char> indexed(kMobileSavePreviewWidth * kMobileSavePreviewHeight);
            if (lsgMobileReadPreview(row.slot, indexed.data(), indexed.size())) {
                convertThumbnail(indexed, &row.thumbnail);
            }
        }
        if (!row.thumbnail.empty()) {
            SDL_Texture* texture = muiRgbaTexture("loadsave.thumbnail." + std::to_string(row.slot), row.thumbnail.data(), kMobileSavePreviewWidth, kMobileSavePreviewHeight, rowsVersion);
            muiDrawTextureCover(texture, thumbnail.inset(ui.dp(1.0f)));
        }
        muiStrokeRoundRect(thumbnail, ui.dp(4.0f), ui.dp(1.0f), pal.bezelOuter);

        float textX = thumbnail.right() + ui.dp(12.0f);
        float right = rect.right() - ui.dp(8.0f);
        if (lsgMobileIsQuickSlot(row.slot)) {
            float badgeWidth = ui.dp(64.0f);
            muiDrawTextAligned(text(kTextQuick, "Quick"), { right - badgeWidth, rect.y, badgeWidth, rect.h },
                ui.dp(12.0f), isSelected ? pal.selectedFg : pal.warningAccent, MuiAlign::End, MuiAlign::Center);
            right -= badgeWidth + ui.dp(4.0f);
        }

        // Made with other game files: likely works (?) or not (x).
        if (row.compatibility == SaveCompatibility::kLikely || row.compatibility == SaveCompatibility::kUnlikely) {
            float markWidth = ui.dp(24.0f);
            bool unlikely = row.compatibility == SaveCompatibility::kUnlikely;
            MuiColor markColor = unlikely ? (isSelected ? pal.selectedFg : pal.dangerFg) : (isSelected ? pal.selectedFg : pal.warningAccent);
            muiDrawTextAligned(unlikely ? U"\u00D7" : U"?", { right - markWidth, rect.y, markWidth, rect.h }, ui.dp(unlikely ? 20.0f : 17.0f), markColor, MuiAlign::Center, MuiAlign::Center);
            right -= markWidth;
        }

        // Title (description or place), where if it has a description, the
        // game's date.
        float width = right - textX;
        float lineHeight = ui.dp(22.0f);
        std::vector<std::pair<std::u32string, float>> lines;
        std::u32string title = titleOf(info);
        lines.push_back({ title, ui.dp(16.0f) });
        if (occupied) {
            if (info.description[0] != '\0') {
                lines.push_back({ placeOf(info), ui.dp(14.0f) });
            }
            lines.push_back({ gameDateText(info.gameDay, info.gameMonth, info.gameYear, info.gameTime), ui.dp(14.0f) });
        }

        float y = rect.centerY() - lines.size() * lineHeight / 2.0f;
        for (size_t index = 0; index < lines.size(); index++) {
            MuiColor color = index != 0
                ? (isSelected ? pal.selectedFg.withAlpha(210) : pal.textMuted)
                : (!occupied ? (isSelected ? pal.selectedFg : pal.dangerFg) : (isSelected ? pal.selectedFg : pal.textPrimary));
            float size = muiFitTextSize(lines[index].first, width, lines[index].second, ui.dp(11.0f));
            muiDrawTextAligned(lines[index].first, { textX, y, width, lineHeight }, size, color, MuiAlign::Start, MuiAlign::Center);
            y += lineHeight;
        }
    }

    void LoadSaveScreen::buildDetails(MuiContext& ui, const MuiRect& details)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        muiSkinDrawSurfacePanel(details, ui.pixelsPerDp, MuiSurfaceVariant::Card);

        bool compact = muiIsCompactContent(ui) && !tall;
        MuiRect inner = details.inset(ui.dp(tall ? 14.0f : (compact ? 6.0f : 8.0f)));
        float minBtnH = muiMinTouchPx(ui, 38.0f);
        float minTextPx = muiMinCjkTextPx(ui, 10.5f);

        const SlotRow* selectedRow = rowFor(selected);
        const MobileSaveSlotInfo* info = infoFor(selected);
        bool isNew = selected != -1 && selected == newSlot;
        bool isQuick = !isNew && selected != -1 && lsgMobileIsQuickSlot(selected);
        bool occupied = info != nullptr && info->state == MobileSaveSlotState::Occupied;

        bool canEditDescription = saving && selected != -1 && (!isQuick || newSlot != -1);
        bool showPermanentBtn = occupied && isQuick && newSlot != -1;
        bool showQuickFullNotice = saving && isQuick && newSlot == -1;
        bool canAct = saving ? (isNew || (!isQuick && info != nullptr) || (isQuick && newSlot != -1)) : occupied;

        // Precompute bottom controls layout so the preview image clamps cleanly without colliding.
        float actionHeight = std::max(ui.dp(tall ? 52.0f : 40.0f), minBtnH);
        float rowGap = ui.dp(tall ? 8.0f : 6.0f);
        float editorHeight = std::max(ui.dp(tall ? 44.0f : 38.0f), minBtnH);
        float permHeight = std::max(ui.dp(tall ? 44.0f : 36.0f), muiMinTouchPx(ui, 36.0f));
        MuiRect action = { inner.x, inner.bottom() - actionHeight, inner.w, actionHeight };

        bool stackEditorAndPerm = canEditDescription && showPermanentBtn && inner.w < ui.dp(240.0f);
        MuiRect editorRect = {};
        MuiRect permRect = {};
        MuiRect fullNoticeRect = {};
        float controlsTopY = action.y;

        if (canEditDescription && showPermanentBtn) {
            if (stackEditorAndPerm) {
                permRect = { inner.x, action.y - rowGap - permHeight, inner.w, permHeight };
                editorRect = { inner.x, permRect.y - rowGap - editorHeight, inner.w, editorHeight };
                controlsTopY = editorRect.y;
            } else {
                float permW = std::min(ui.dp(150.0f), inner.w * 0.40f);
                editorRect = { inner.x, action.y - rowGap - editorHeight, inner.w - permW - rowGap, editorHeight };
                permRect = { editorRect.right() + rowGap, editorRect.y, permW, editorHeight };
                controlsTopY = editorRect.y;
            }
        } else if (canEditDescription) {
            editorRect = { inner.x, action.y - rowGap - editorHeight, inner.w, editorHeight };
            controlsTopY = editorRect.y;
        } else if (showPermanentBtn) {
            permRect = { inner.x, action.y - rowGap - permHeight, inner.w, permHeight };
            controlsTopY = permRect.y;
        } else if (showQuickFullNotice) {
            fullNoticeRect = { inner.x, action.y - rowGap - editorHeight, inner.w, editorHeight };
            controlsTopY = fullNoticeRect.y;
        }

        float lineHeight = ui.dp(tall ? 26.0f : (compact ? 15.5f : 17.0f));
        int metaLines = 1;
        if (occupied) {
            metaLines = 3 + (info->created > 0 ? 1 : 0);
        }
        float metaSpace = ui.dp(tall ? 10.0f : 4.0f) + static_cast<float>(metaLines) * lineHeight + ui.dp(4.0f);
        float maxPicSpace = (controlsTopY - inner.y) - metaSpace;
        float basePicHeight = tall ? std::min(inner.h * 0.55f, inner.w * 10.0f / 16.0f) : std::min(inner.h * (compact ? 0.38f : 0.5f), inner.w * 9.0f / 16.0f);
        float pictureHeight = std::max(0.0f, std::min(basePicHeight, maxPicSpace));
        if ((saving && isQuick && inner.h < ui.dp(270.0f) && pictureHeight < ui.dp(48.0f)) || pictureHeight < ui.dp(32.0f)) {
            pictureHeight = 0.0f;
        }

        float y = inner.y;
        if (pictureHeight > 0.0f) {
            MuiRect frame = { inner.x, inner.y, inner.w, pictureHeight };
            muiFillRoundRect(frame, ui.dp(5.0f), pal.crtBg);
            if (picture.valid) {
                SDL_Texture* texture = muiRgbaTexture("loadsave.picture", picture.rgba.data(), picture.width, picture.height, pictureVersion);
                if (texture != nullptr) {
                    MuiRect image = frame.inset(ui.dp(2.0f));
                    muiPushClip(image);
                    muiDrawTextureCover(texture, image);
                    muiPopClip();
                }
            }
            muiStrokeRoundRect(frame, ui.dp(5.0f), ui.dp(1.0f), pal.bezelOuter);
            y = frame.bottom() + ui.dp(tall ? 10.0f : 4.0f);
        }

        // Details: who, where, game time, when it was made.
        auto line = [&](const std::u32string& value, float size, MuiColor color) {
            float sz = std::max(ui.dp(size), minTextPx);
            muiDrawTextAligned(value, { inner.x, y, inner.w, lineHeight }, muiFitTextSize(value, inner.w, sz, minTextPx), color, MuiAlign::Start, MuiAlign::Center);
            y += lineHeight;
        };

        if (occupied) {
            // Who (+ level if recorded in handheld_meta.ini), and compatibility badge beside if different.
            std::u32string name = muiDecodeGameText(info->characterName);
            std::u32string lvl = formatLevelText(selectedPlayerLevel);
            if (!lvl.empty()) {
                name = name.empty() ? lvl : (name + U"  " + lvl);
            }
            float nameSize = std::max(ui.dp(tall ? 18.0f : 12.0f), minTextPx);
            std::u32string badge;
            MuiColor badgeColor = pal.textMuted;
            if (selectedRow->compatibility == SaveCompatibility::kUnknown) {
                badge = U"\u00B7 " + text(kTextCompatibilityUnknown, "Compatibility unknown");
            } else if (!selectedRow->changes.empty()) {
                bool unlikely = selectedRow->compatibility == SaveCompatibility::kUnlikely;
                badge = (unlikely ? U"\u00D7 " : U"? ") + muiDecodeGameText(changeText(selectedRow->changes.front()).c_str());
                if (selectedRow->changes.size() > 1) {
                    badge += muiDecodeUtf8((" +" + std::to_string(selectedRow->changes.size() - 1)).c_str());
                }
                badgeColor = unlikely ? pal.dangerFg : pal.warningAccent;
            }
            float nameRoom = badge.empty() ? inner.w : std::max(inner.w * 0.45f, inner.w - ui.dp(72.0f));
            float fittedNameSize = muiFitTextSize(name, nameRoom, nameSize, minTextPx);
            muiDrawTextAligned(name, { inner.x, y, nameRoom, lineHeight }, fittedNameSize, pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
            if (!badge.empty()) {
                float x = inner.x + std::min(nameRoom, muiTextWidth(name, fittedNameSize)) + ui.dp(6.0f);
                float room = inner.right() - x;
                if (room > ui.dp(24.0f)) {
                    float size = muiFitTextSize(badge, room - ui.dp(8.0f), std::max(ui.dp(tall ? 13.0f : 10.5f), minTextPx), minTextPx);
                    float width = std::min(room, muiTextWidth(badge, size) + ui.dp(8.0f));
                    MuiRect badgeRect = { x, y + ui.dp(1.0f), width, lineHeight - ui.dp(2.0f) };
                    muiStrokeRoundRect(badgeRect, ui.dp(4.0f), ui.dp(1.0f), badgeColor);
                    muiPushClip(badgeRect);
                    muiDrawTextAligned(badge, badgeRect, size, badgeColor, MuiAlign::Center, MuiAlign::Center);
                    muiPopClip();
                }
            }
            y += lineHeight;

            line(placeOf(*info), tall ? 16.0f : 11.0f, pal.textPrimary);
            line(gameDateText(info->gameDay, info->gameMonth, info->gameYear, info->gameTime), tall ? 14.0f : 10.5f, pal.textMuted);

            std::u32string createdText = formatCreatedTimestamp(info->created);
            if (!createdText.empty()) {
                line(createdText, tall ? 14.0f : 10.5f, pal.textMuted);
            }
        } else if (isNew && saving) {
            line(text(kTextCurrentGame, "Current game"), tall ? 18.0f : 12.0f, pal.phosphorPrimary);
        } else if (info != nullptr) {
            line(titleOf(*info), tall ? 18.0f : 12.0f, pal.dangerFg);
        }

        // Above the buttons: editable description (for new or existing saves) and/or quick-save promotion.
        float smallSize = std::max(ui.dp(tall ? 15.0f : 12.0f), minTextPx);
        if (canEditDescription) {
            muiFillRoundRect(editorRect, ui.dp(5.0f), pal.crtBg);
            muiStrokeRoundRect(editorRect, ui.dp(5.0f), ui.dp(1.0f), theme.buttonBorder);

            bool empty = description.empty();
            std::u32string value = empty ? muiPlaceText(mapGetCurrentMap(), gElevation) : description;
            MuiRect textBox = editorRect.inset(ui.dp(8.0f), 0.0f);
            muiDrawTextAligned(value, textBox, muiFitTextSize(value, textBox.w, smallSize, minTextPx),
                empty ? pal.textMuted : pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);

            if (ui.touchable("loadsave.description", editorRect)) {
                descriptionBeforeEdit = description;
                editing = true;
                beginTextInput();
            }
        }
        if (showPermanentBtn) {
            if (ui.button("loadsave.permanent", permRect, text(kTextPermanent, "Make permanent"), MuiButtonStyle::Normal)) {
                pendingPermanent = selected;
            }
        } else if (showQuickFullNotice) {
            std::u32string notice = text(kTextManualFullHint, "Manual slots full - overwrite a manual save or delete one");
            muiDrawTextAligned(notice, fullNoticeRect, muiFitTextSize(notice, fullNoticeRect.w, smallSize, minTextPx),
                pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
        }

        // Delete at the left of the main action (alone when no save/load action applies).
        if (info != nullptr) {
            float deleteWidth = canAct ? std::min(ui.dp(tall ? 170.0f : 155.0f), action.w * 0.36f) : action.w;
            MuiRect deleteButton = { action.x, action.y, deleteWidth, action.h };
            if (ui.button("loadsave.delete", deleteButton, text(kTextDelete, "Delete"), MuiButtonStyle::Danger)) {
                pendingDelete = selected;
            }

            action.x = deleteButton.right() + ui.dp(tall ? 10.0f : 6.0f);
            action.w = inner.right() - action.x;
        }

        if (canAct) {
            std::u32string label;
            MuiButtonStyle actionStyle = MuiButtonStyle::Primary;
            if (!saving) {
                label = text(kTextLoadGame, "Load game");
            } else if (isNew) {
                label = text(kTextSaveGame, "Save game");
            } else if (isQuick) {
                label = text(kTextMoveAndSave, "Move & Save");
                actionStyle = MuiButtonStyle::Danger;
            } else {
                label = text(kTextOverwriteSave, "Overwrite save");
                actionStyle = MuiButtonStyle::Danger;
            }

            if (ui.button("loadsave.action", action, label, actionStyle)) {
                pendingAction = selected;
            }
        }
    }

    void LoadSaveScreen::buildDescriptionEditor(MuiContext& ui)
    {
        std::u32string typed = ui.takeTextInput();
#ifdef __EMSCRIPTEN__
        if (webTakeTextInput(typed)) description.clear();
#endif
        size_t encodedSize = muiEncodeGameText(description).size();
        for (char32_t ch : typed) {
            // Only what the game's text can hold, fitting complete encoded
            // characters inside SAVE.DAT's byte limit.
            if (ch < 0x20) {
                continue;
            }
            std::string encodedChar = muiEncodeGameText(std::u32string(1, ch));
            if (!encodedChar.empty() && encodedSize + encodedChar.size() <= kDescriptionLength) {
                description.push_back(ch);
                encodedSize += encodedChar.size();
            }
        }

        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        ui.dim();

        // At the top, over the keyboard.
        MuiRect safe = ui.safeRect().inset(ui.dp(9.0f));
        float width = std::min(safe.w, ui.dp(540.0f));
        MuiRect card = { safe.centerX() - width / 2.0f, safe.y, width, ui.dp(104.0f) };
        ui.panel(card);

        MuiRect inner = card.inset(ui.dp(10.0f));
        muiDrawTextAligned(text(kTextDescription, "Description"), { inner.x, inner.y, inner.w, ui.dp(22.0f) }, ui.dp(13.0f), pal.textMuted, MuiAlign::Start, MuiAlign::Center);

        float doneWidth = ui.dp(102.0f);
        MuiRect field = { inner.x, inner.y + ui.dp(29.0f), inner.w - doneWidth - ui.dp(6.0f), ui.dp(44.0f) };
        muiFillRoundRect(field, ui.dp(6.0f), pal.crtBg);
        muiStrokeRoundRect(field, ui.dp(6.0f), ui.dp(1.0f), theme.accent);
        muiDrawTextAligned(description, field.inset(ui.dp(8.0f), 0.0f), ui.dp(17.0f), pal.phosphorBright, MuiAlign::Start, MuiAlign::Center);
#ifdef __EMSCRIPTEN__
        webTextInputField(description, field.x, field.y, field.w, field.h, ui.dp(17.0f), kDescriptionLength);
        if (webTextInputDone()) {
            closeEditor(true);
            return;
        }
#endif

        // Tapping the field shows the keyboard again.
        if (ui.touchable("loadsave.description.field", field)) {
            beginTextInput();
        }

        if (ui.button("loadsave.description.done", { field.right() + ui.dp(6.0f), field.y, doneWidth, field.h }, text(kTextDone, "Done"), MuiButtonStyle::Primary)) {
            closeEditor(true);
        } else if (ui.tappedOutside(card)) {
            closeEditor(false);
        }
    }

    void LoadSaveScreen::buildLoadingPlate(MuiContext& ui)
    {
        // The game presents frames while it loads: a plate over the screen
        // instead of the game menu under it.
        const MuiThemePalette& pal = muiSkinPalette();
        ui.dim();

        MuiRect safe = ui.safeRect().inset(ui.dp(12.0f));
        float width = std::min(safe.w, ui.dp(340.0f));
        MuiRect card = { safe.centerX() - width / 2.0f, safe.centerY() - ui.dp(35.0f), width, ui.dp(70.0f) };
        muiSkinDrawSurfacePanel(card, ui.pixelsPerDp, MuiSurfaceVariant::Window);

        MuiRect bar = { card.x + ui.dp(14.0f), card.y + ui.dp(17.0f), ui.dp(3.0f), card.h - ui.dp(34.0f) };
        muiFillRoundRect(bar, ui.dp(1.5f), pal.phosphorPrimary);
        muiDrawTextAligned(text(kTextLoading, "Loading save..."), { bar.right() + ui.dp(12.0f), card.y, card.right() - bar.right() - ui.dp(24.0f), card.h }, ui.dp(15.0f), pal.textPrimary, MuiAlign::Start, MuiAlign::Center);
    }

    void LoadSaveScreen::runPending()
    {
        int permanentSlot = pendingPermanent;
        int deleteSlot = pendingDelete;
        int actionSlot = pendingAction;
        bool runLan = pendingLanTransfer;
        pendingPermanent = -1;
        pendingDelete = -1;
        pendingAction = -1;
        pendingLanTransfer = false;

        if (editing) {
            return;
        }

        if (runLan) {
            muiLanSaveTransferRun();
            refresh();
            return;
        }

        if (permanentSlot != -1) {
            makePermanent(permanentSlot);
        } else if (deleteSlot != -1) {
            deleteSave(deleteSlot);
        } else if (actionSlot != -1) {
            if (saving) {
                saveGame(actionSlot);
            } else {
                loadGame(actionSlot);
            }
        }
    }

    void LoadSaveScreen::saveGame(int slot)
    {
        if (slot == newSlot && newSlot != -1) {
            std::string encoded = encodeDescriptionWithinLimit(description, kDescriptionLength);
            // The game's error shows on failure.
            if (lsgMobileSaveGame(slot, encoded.c_str()) == 0) {
                result = 1;
                finished = true;
            } else {
                refresh();
            }
            return;
        }

        const MobileSaveSlotInfo* info = infoFor(slot);
        if (info == nullptr) {
            return;
        }

        bool isQuick = lsgMobileIsQuickSlot(slot);
        if (isQuick && newSlot == -1) {
            return;
        }

        const SlotRow* row = rowFor(slot);
        OverwriteConfirmData confirmData;
        confirmData.oldSlot = slot;
        confirmData.targetSlot = isQuick ? newSlot : slot;
        confirmData.oldIsQuick = isQuick;
        confirmData.oldOccupied = (info->state == MobileSaveSlotState::Occupied);
        confirmData.oldTitle = titleOf(*info);
        if (confirmData.oldOccupied) {
            confirmData.oldCharacter = muiDecodeGameText(info->characterName);
            confirmData.oldLevel = selectedPlayerLevel;
            confirmData.oldPlace = placeOf(*info);
            confirmData.oldGameDate = gameDateText(info->gameDay, info->gameMonth, info->gameYear, info->gameTime);
            confirmData.oldCreated = formatCreatedTimestamp(info->created);
            if (row != nullptr && row->compatibility == SaveCompatibility::kUnlikely && !row->changes.empty()) {
                confirmData.oldWarning = U"\u00D7 " + muiDecodeGameText(changeText(row->changes.front()).c_str());
            } else if (row != nullptr && row->compatibility == SaveCompatibility::kLikely && !row->changes.empty()) {
                confirmData.oldWarning = U"? " + muiDecodeGameText(changeText(row->changes.front()).c_str());
            } else if (row != nullptr && row->compatibility == SaveCompatibility::kUnknown) {
                confirmData.oldWarning = text(kTextCompatibilityUnknown, "Compatibility unknown");
            }
        } else {
            confirmData.oldWarning = text(kTextCorruptCleared, "Corrupt or unsupported save (will be cleared)");
        }

        std::u32string currentPlace = muiPlaceText(mapGetCurrentMap(), gElevation);
        confirmData.newTitle = description.empty() ? currentPlace : description;
        if (gDude != nullptr) {
            const char* dudeName = critterGetName(gDude);
            confirmData.newCharacter = dudeName != nullptr ? muiDecodeGameText(dudeName) : std::u32string();
            confirmData.newLevel = pcGetStat(PC_STAT_LEVEL);
        }
        confirmData.newPlace = currentPlace;
        int month = 0;
        int day = 0;
        int year = 0;
        gameTimeGetDate(&month, &day, &year);
        confirmData.newGameDate = gameDateText(day, month, year, gameTimeGetTime());

        OverwriteConfirmScreen confirm(confirmData);
        muiRunModal(&confirm);
        if (!confirm.confirmed) {
            return;
        }

        std::string encoded = encodeDescriptionWithinLimit(description, kDescriptionLength);
        if (isQuick) {
            int movedSlot = lsgMobileOverwriteQuickAsManual(slot, newSlot, encoded.c_str());
            if (movedSlot != -1) {
                result = 1;
                finished = true;
            } else {
                refresh();
            }
        } else {
            // The game's error shows on failure; SaveCatalog::write preserves old slot on error.
            if (lsgMobileSaveGame(slot, encoded.c_str()) == 0) {
                result = 1;
                finished = true;
            } else {
                refresh();
            }
        }
    }

    void LoadSaveScreen::loadGame(int slot)
    {
        const MobileSaveSlotInfo* info = infoFor(slot);
        if (info == nullptr || info->state != MobileSaveSlotState::Occupied) {
            return;
        }

        // Likely not to load right: asked first.
        if (rowFor(slot)->compatibility == SaveCompatibility::kUnlikely) {
            std::string title = muiText(kTextLoadAnywayTitle, "Load this save?");
            const char* body[] = { muiText(kTextLoadAnyway, "It was made with other game files and will likely not load right.") };
            if (showDialogBox(title.c_str(), body, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) == 0) {
                return;
            }
        }

        loading = true;
        devAutotestCaptureNextFrame("loadsave_loading");
        renderPresent();

        // On failure the game's error shows and the game goes back to the
        // main menu.
        result = lsgMobileLoadGame(slot) == 0 ? 1 : -1;
        loading = false;
        finished = true;
    }

    void LoadSaveScreen::deleteSave(int slot)
    {
        const MobileSaveSlotInfo* info = infoFor(slot);
        if (info == nullptr) {
            return;
        }

        // The warning, then the description (the game's text) if it has one.
        std::string title = muiText(kTextDeleteTitle, "Delete save?");
        const char* body[] = {
            muiText(kTextDeleteWarning, "This save will be deleted permanently."),
            info->description,
        };
        int bodyLength = info->description[0] != '\0' ? 2 : 1;
        if (showDialogBox(title.c_str(), body, bodyLength, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, DIALOG_BOX_YES_NO) == 0) {
            return;
        }

        if (!lsgMobileDeleteSlot(slot)) {
            soundPlayFile("iisxxxx1");
            const char* failure[] = { muiText(kTextDeleteFailed, "Could not delete this save.") };
            showDialogBox(muiText(kTextDeleteFailedTitle, "Deletion failed"), failure, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, 0);
        }

        selected = -1;
        refresh();
    }

    // The quick save stays where it is in the list, no longer quick (never
    // replaced by a new one).
    void LoadSaveScreen::makePermanent(int slot)
    {
        int permanent = lsgMakeQuickSavePermanent(slot);
        if (permanent != -1) {
            selected = permanent;
        } else {
            soundPlayFile("iisxxxx1");
            std::string title = lsgGetMessage(kMessageSaveError);
            const char* body[] = { muiText(kTextPermanentFailed, "Could not make the save permanent.") };
            showDialogBox(title.c_str(), body, 1, 0, 0, COLOR_AMBER, nullptr, COLOR_AMBER, 0);
        }

        refresh();
    }

} // namespace

int muiLoadSaveScreenRun(bool saving, bool fromMainMenu)
{
    LoadSaveScreen screen(saving, fromMainMenu);
    if (!fromMainMenu) {
        screen.captureCurrentGame();
    }
    screen.refresh();
    muiPush(&screen);

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE) {
            screen.back();
        } else if (keyCode != -1) {
            screen.key(keyCode);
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
    endTextInput();

    // Saving leaves the game's busy cursor, which keeps map input (touch
    // commands too) off; the game's window resets it when it closes (loading
    // does it itself, `lsgMobileLoadGame`).
    gameMouseSetCursor(MOUSE_CURSOR_ARROW);

    return screen.result;
}

} // namespace fallout
