#include "mui.h"
#include "mui_icons.h"
#include "mui_map_view.h"
#include "mui_notify.h"
#include "mui_screens.h"
#include "mui_skin.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "automap.h"
#include "critter.h"
#include "db.h"
#include "dev_autotest.h"
#include "exploration_ux.h"
#include "exploration_ux_policy.h"
#include "fps_limiter.h"
#include "game.h"
#include "game_charset.h"
#include "game_config.h"
#include "game_movie.h"
#include "game_sound.h"
#include "gamepad_input.h"
#include "input.h"
#include "kb.h"
#include "map.h"
#include "movie.h"
#include "mui_focus.h"
#include "object.h"
#include "pipboy.h"
#include "platform_compat.h"
#include "quest_tracker.h"
#include "scripts.h"
#include "settings.h"
#include "stat.h"
#include "svga.h"

namespace fallout {

bool pipboyIsProcessingQueue();

namespace {

    const MuiColor kBackground = muiRgb(0x060A07);
    const MuiColor kListBackground = muiRgb(0x0B120D);
    const MuiColor kSelected = muiRgb(0x16301D);
    const MuiColor kWarning = muiRgb(0xFF6E5E);

    // Texts in `game\ce.msg`.
    constexpr int kTextQuests = 199;
    constexpr int kTextData = 200;
    constexpr int kTextMaps = 201;
    constexpr int kTextVideos = 202;
    constexpr int kTextRest = 203;
    constexpr int kTextEmpty = 204;
    constexpr int kTextRestFor = 205;
    constexpr int kTextWakeUpAt = 206;
    constexpr int kTextUntilHealed = 207;
    constexpr int kTextMinutes = 208;
    constexpr int kTextHours = 209;
    constexpr int kTextStop = 210;
    constexpr int kTextPlay = 211;

    // Texts in `game\pipboy.msg`.
    constexpr int kPipboyNoQuests = 203;
    constexpr int kPipboyHitPoints = 301;
    constexpr int kPipboyCannotRest = 215;

    // Minutes of the "rest for" options (`PipboyRestDuration`).
    const int kRestMinutes[] = { 10, 30, 60, 120, 180, 240, 300, 360 };

    std::u32string gameText(const char* text)
    {
        return muiDecodeGameText(text);
    }

    std::u32string ceText(int id, const char* fallback)
    {
        return muiDecodeGameText(muiText(id, fallback));
    }

    std::u32string ceFormatInt(int id, const char* fallback, int value)
    {
        const char* pattern = muiText(id, fallback);
        std::string out;
        if (pattern != nullptr) {
            bool used = false;
            for (const char* p = pattern; *p != '\0'; ++p) {
                if (*p == '%' && p[1] == 'd' && !used) {
                    out += std::to_string(value);
                    used = true;
                    ++p;
                } else if (*p == '%' && p[1] == '%') {
                    out.push_back('%');
                    ++p;
                } else {
                    out.push_back(*p);
                }
            }
        }
        return muiDecodeGameText(out.c_str());
    }

    void drawStarIcon(float cx, float cy, float outerR, bool filled, MuiColor color, float strokeThickness)
    {
        constexpr int kPoints = 5;
        float innerR = outerR * 0.42f;
        std::vector<SDL_FPoint> ring;
        ring.reserve(kPoints * 2);
        for (int i = 0; i < kPoints * 2; i++) {
            float angle = -static_cast<float>(M_PI) * 0.5f + static_cast<float>(i) * static_cast<float>(M_PI) / static_cast<float>(kPoints);
            float r = (i % 2 == 0) ? outerR : innerR;
            ring.push_back({ cx + std::cos(angle) * r, cy + std::sin(angle) * r });
        }
        if (filled) {
            for (int i = 0; i < kPoints; i++) {
                int tip = i * 2;
                int prevInner = (tip + kPoints * 2 - 1) % (kPoints * 2);
                int nextInner = (tip + 1) % (kPoints * 2);
                muiFillConvex({ { cx, cy }, ring[prevInner], ring[tip] }, color);
                muiFillConvex({ { cx, cy }, ring[tip], ring[nextInner] }, color);
            }
        } else {
            muiDrawPolyline(ring, strokeThickness, color, true);
        }
    }

    std::u32string number(int value, int digits = 1)
    {
        std::string text = std::to_string(value);
        while (static_cast<int>(text.size()) < digits) {
            text.insert(text.begin(), '0');
        }
        return std::u32string(text.begin(), text.end());
    }

    // "HH:MM" of game time as the game keeps it (HHMM).
    std::u32string clockText(int hourMinutes)
    {
        return number(hourMinutes / 100, 2) + U":" + number(hourMinutes % 100, 2);
    }

    std::u32string dateText()
    {
        int month;
        int day;
        int year;
        gameTimeGetDate(&month, &day, &year);
        return number(day, 2) + U"." + number(month, 2) + U"." + number(year);
    }

    std::vector<std::u32string> splitGuideParagraphs(const std::u32string& rawBody, bool unescapeLiteralNewlines)
    {
        std::vector<std::u32string> paragraphs;
        size_t start = 0;
        while (start <= rawBody.size()) {
            size_t nlEnd = rawBody.find(U'\n', start);
            size_t escEnd = unescapeLiteralNewlines ? rawBody.find(U"\\n", start) : std::u32string::npos;
            size_t end = std::min(nlEnd, escEnd);
            size_t step = (end == escEnd && escEnd != std::u32string::npos) ? 2 : 1;
            std::u32string line = end == std::u32string::npos ? rawBody.substr(start) : rawBody.substr(start, end - start);
            if (!line.empty()) {
                paragraphs.push_back(std::move(line));
            }
            if (end == std::u32string::npos) {
                break;
            }
            start = end + step;
        }
        return paragraphs;
    }

    enum class Section {
        Quests,
        Data,
        Maps,
        Videos,
        Rest,
        Guide,
        Count,
    };

    // What the loop around the screen runs (not while it's drawn).
    enum class Pending {
        None,
        Rest,
        Video,
    };

    // Pip-Boy: quests, holodisks (data), saved automaps, seen movies, rest.
    // Sections at the top, a list at the left, its content at the right, the
    // game screens' tabs at the edge. Works over the Pip-Boy's state and
    // rules (pipboy.h), the game's window isn't created.
    class PipboyScreen : public MuiScreen {
    public:
        Pending pending = Pending::None;
        int pendingValue = 0;
        bool resting = false;
        // Tablet windows: the roomy sizes (`muiIsTallContent`).
        bool tall = false;

        PipboyScreen()
        {
            modal = true;
        }

        bool coversScreen() override { return !muiUsesWindows(); }
        bool isGameScreen() override { return true; }

        // Yield to full-screen movies, queued rest events, or screens that
        // take over game mode while Pip-Boy rests underneath.
        bool isActive() override
        {
            if (gameMovieIsPlaying() || pipboyIsProcessingQueue()) {
                return false;
            }
            constexpr unsigned int kOverridingModes = GameMode::kDialog | GameMode::kBarter | GameMode::kLoot | GameMode::kInventory;
            return (static_cast<unsigned int>(GameMode::getCurrentGameMode()) & kOverridingModes) == 0;
        }

        void reset(bool rest);
        void build(MuiContext& ui) override;
        void back() override;

        void runPending();

        // Stops the movie when it ended by itself.
        void updateMovie();
        void finishMovie();

    private:
        Section section = Section::Quests;
        QuestFilterTab questFilter = QuestFilterTab::Active;
        int quest = 0;
        int holodisk = 0;
        // Holodisk whose narration was started (-1 none).
        int narratedHolodisk = -1;
        int mapLocation = 0;
        int mapEntry = 0;
        int video = 0;
        int guideTopic = 0;
        struct ResolvedGuideTopic {
            std::u32string title;
            std::vector<std::u32string> paragraphs;
        };
        struct GuideWrapCache {
            int topic = -1;
            float width = -1.0f;
            float titleSize = -1.0f;
            float bodySize = -1.0f;
            int font = -1;
            std::vector<std::u32string> titleLines;
            std::vector<std::vector<std::u32string>> wrappedParagraphs;
            float contentHeight = 0.0f;
        };
        std::vector<ResolvedGuideTopic> cachedGuideTopics;
        std::vector<std::u32string> cachedGuideTitles;
        bool guideTopicsLoaded = false;
        GuideWrapCache guideWrapCache;
        // Movie playing in the player (-1 none), shown over the whole screen.
        int playingMovie = -1;
        bool fullscreen = false;
        unsigned int controlsTime = 0;
        std::string detailKey;
        MuiMapView mapView;
        std::string mapKey;
        unsigned int now = 0;

        void buildHeader(MuiContext& ui, const MuiRect& rect);
        void buildSections(MuiContext& ui, const MuiRect& rect);
        void buildSectionsColumn(MuiContext& ui, const MuiRect& rect);
        void buildQuests(MuiContext& ui, const MuiRect& list, const MuiRect& detail);
        void drawQuestCardsList(MuiContext& ui, const std::string& scrollId, const MuiRect& rect, const std::vector<QuestItemView>& items, const std::u32string& emptyText, bool showLocationTag);
        void buildData(MuiContext& ui, const MuiRect& list, const MuiRect& detail);
        void buildMaps(MuiContext& ui, const MuiRect& list, const MuiRect& detail);
        void buildVideos(MuiContext& ui, const MuiRect& list, const MuiRect& detail);
        void buildRest(MuiContext& ui, const MuiRect& left, const MuiRect& right);
        void buildGuide(MuiContext& ui, const MuiRect& list, const MuiRect& detail);
        void buildFullscreenMovie(MuiContext& ui);
        bool playerButton(MuiContext& ui, const std::string& id, const MuiRect& rect, MuiIcon icon);

        bool row(MuiContext& ui, const std::string& id, const MuiRect& rect, bool selected);
        void crtBox(MuiContext& ui, const MuiRect& rect);
        void listRows(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::vector<std::u32string>& names, const std::vector<std::u32string>& details, int* selected);
        void drawEmpty(MuiContext& ui, const MuiRect& rect, const std::u32string& text);
        void drawWrappedText(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::vector<std::u32string>& titleLines, const std::vector<std::vector<std::u32string>>& wrapped, float height);
        void drawText(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::u32string& title, const std::vector<std::u32string>& paragraphs);
        bool restButton(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::u32string& label, const std::u32string& detail, bool enabled);
        void resetDetail(MuiContext& ui, const std::string& key);
    };

    PipboyScreen gPipboyScreen;

    void PipboyScreen::reset(bool rest)
    {
        finished = false;
        pending = Pending::None;
        resting = false;
        section = rest ? Section::Rest : Section::Quests;
        questFilter = QuestFilterTab::Active;
        quest = 0;
        if (!rest && gGameLoaded) {
            questTrackerPollTransitions(true);
        }
        holodisk = 0;
        narratedHolodisk = -1;
        mapLocation = 0;
        mapEntry = 0;
        video = 0;
        guideTopic = 0;
        playingMovie = -1;
        fullscreen = false;
        detailKey.clear();
        mapKey.clear();
        cachedGuideTopics.clear();
        cachedGuideTitles.clear();
        guideTopicsLoaded = false;
        guideWrapCache = GuideWrapCache {};

        // Opened to rest where it isn't allowed: the game's message.
        if (rest && !pipboyCanRest()) {
            soundPlayFile("iisxxxx1");
            muiNotify(pipboyGetText(kPipboyCannotRest), MuiNoticeKind::Warning);
        }
    }

    void PipboyScreen::back()
    {
        // Resting: stops the game's rest (as Esc does).
        if (resting) {
            pipboyStopRest();
            return;
        }

        if (fullscreen) {
            fullscreen = false;
            return;
        }

        finished = true;
    }

    void PipboyScreen::updateMovie()
    {
        if (playingMovie != -1 && !movieIsMobile()) {
            finishMovie();
        }
    }

    void PipboyScreen::finishMovie()
    {
        if (playingMovie == -1) {
            return;
        }

        gameMovieFinishMobile();
        playingMovie = -1;
        fullscreen = false;
    }

    void PipboyScreen::runPending()
    {
        Pending what = pending;
        pending = Pending::None;

        switch (what) {
        case Pending::Rest:
            soundPlayFile("ib1p1xx1");
            resting = true;
            // The game's rest loop runs the clock; this screen shows it.
            if (pipboyRestFor(pendingValue)) {
                finished = true;
            }
            resting = false;
            soundPlayFile("ib2lu1x1");
            break;
        case Pending::Video:
            finishMovie();
            if (gameMovieStartMobile(pendingValue)) {
                playingMovie = pendingValue;
            }
            break;
        case Pending::None:
            break;
        }
    }

    void PipboyScreen::build(MuiContext& ui)
    {
        now = ui.now;

        if (fullscreen && playingMovie != -1) {
            buildFullscreenMovie(ui);
            return;
        }

        // Opaque over the map, or a window over it.
        const MuiThemePalette& pal = muiSkinPalette();
        const bool retro = muiSkinIsRetroTheme();
        MuiScreenFrame frame = muiScreenFrame(ui, retro ? pal.screenBg : kBackground);

        // Leaving the holodisks stops the narration.
        if (section != Section::Data && narratedHolodisk != -1) {
            pipboySoundStop();
            narratedHolodisk = -1;
        }

        MuiRect content = frame.content;
        MuiRect tabs = frame.tabs;
        tall = muiIsTallContent(ui);

        // While resting only the stop button takes touches.
        bool interactive = ui.isInteractive;
        ui.isInteractive = interactive && !resting;

        MuiGameScreenTab tab = muiGameScreenTabs(ui, tabs, "pipboy", MuiGameScreenTab::Pipboy, true);
        if (tab == MuiGameScreenTab::Back || (frame.tappedOutside && !resting)) {
            back();
        } else if (tab != MuiGameScreenTab::None && muiSwitchGameScreen(ui, tab)) {
            finished = true;
        }

        float gap = ui.dp(tall ? 10.0f : 6.0f);
        float headerHeight = ui.dp(tall ? 42.0f : 34.0f);

        if (retro) {
            // Pip-Boy 2000 style: riveted metal frame, top vacuum-tube date/clock,
            // left red dome-button rail, and wide green phosphor CRT display.
            ui.region(content);
            muiSkinDrawMetalPanel(content, ui.pixelsPerDp, true, false);
            MuiRect inner = content.inset(ui.dp(8.0f));
            buildHeader(ui, { inner.x, inner.y, inner.w, headerHeight });

            float bodyY = inner.y + headerHeight + gap;
            float bodyH = std::max(ui.dp(40.0f), inner.bottom() - bodyY);
            float railWidth = std::clamp(inner.w * (tall ? 0.19f : 0.21f), ui.dp(106.0f), ui.dp(156.0f));
            MuiRect railRect = { inner.x, bodyY, railWidth, bodyH };
            MuiRect crtRect = { railRect.right() + gap, bodyY, inner.right() - railRect.right() - gap, bodyH };

            buildSectionsColumn(ui, railRect);

            muiSkinDrawCrtPanel(crtRect, ui.pixelsPerDp, true);
            MuiRect crtInner = crtRect.inset(ui.dp(6.0f));
            float listWidth = std::round(crtInner.w * (tall ? 0.34f : 0.36f));
            float listGap = ui.dp(tall ? 10.0f : 8.0f);
            MuiRect list = { crtInner.x, crtInner.y, listWidth, crtInner.h };
            MuiRect detail = { list.right() + listGap, crtInner.y, crtInner.right() - list.right() - listGap, crtInner.h };

            switch (section) {
            case Section::Quests:
                buildQuests(ui, list, detail);
                break;
            case Section::Data:
                buildData(ui, list, detail);
                break;
            case Section::Maps:
                buildMaps(ui, list, detail);
                break;
            case Section::Videos:
                buildVideos(ui, list, detail);
                break;
            case Section::Rest:
                ui.isInteractive = interactive;
                buildRest(ui, list, detail);
                break;
            case Section::Guide:
                buildGuide(ui, list, detail);
                break;
            case Section::Count:
                break;
            }
            ui.isInteractive = interactive;
            return;
        }

        float sectionsHeight = ui.dp(tall ? 44.0f : 34.0f);
        buildHeader(ui, { content.x, content.y, content.w, headerHeight });
        buildSections(ui, { content.x, content.y + headerHeight + gap, content.w, sectionsHeight });

        float bodyY = content.y + headerHeight + sectionsHeight + gap * 2.0f;
        MuiRect body = { content.x, bodyY, content.w, content.bottom() - bodyY };
        float listWidth = std::round(body.w * (tall ? 0.34f : 0.37f));
        float listGap = ui.dp(tall ? 10.0f : 8.0f);
        MuiRect list = { body.x, body.y, listWidth, body.h };
        MuiRect detail = { list.right() + listGap, body.y, body.right() - list.right() - listGap, body.h };

        switch (section) {
        case Section::Quests:
            buildQuests(ui, list, detail);
            break;
        case Section::Data:
            buildData(ui, list, detail);
            break;
        case Section::Maps:
            buildMaps(ui, list, detail);
            break;
        case Section::Videos:
            buildVideos(ui, list, detail);
            break;
        case Section::Rest:
            ui.isInteractive = interactive;
            buildRest(ui, list, detail);
            break;
        case Section::Guide:
            buildGuide(ui, list, detail);
            break;
        case Section::Count:
            break;
        }

        ui.isInteractive = interactive;
    }

    // Date, time (runs while resting), holiday greeting.
    void PipboyScreen::buildHeader(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();
        const MuiThemePalette& pal = muiSkinPalette();
        if (muiSkinIsRetroTheme()) {
            // Top vacuum-tube 7-segment LED date & clock housing.
            int month = 0, day = 0, year = 0;
            gameTimeGetDate(&month, &day, &year);
            int hm = gameTimeGetHour();
            char dateBuf[16];
            snprintf(dateBuf, sizeof(dateBuf), "%02d.%02d.%04d", day, month, year);
            char timeBuf[16];
            snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", hm / 100, hm % 100);

            float dateW = ui.dp(tall ? 168.0f : 140.0f);
            float timeW = ui.dp(tall ? 96.0f : 82.0f);
            MuiRect dateRect = { rect.x, rect.y + ui.dp(2.0f), dateW, rect.h - ui.dp(4.0f) };
            MuiRect timeRect = { dateRect.right() + ui.dp(8.0f), dateRect.y, timeW, dateRect.h };
            muiSkinDrawLedNumber(dateRect, ui.pixelsPerDp, dateBuf, true);
            muiSkinDrawLedNumber(timeRect, ui.pixelsPerDp, timeBuf, false);

            float infoX = timeRect.right() + ui.dp(10.0f);
            MuiRect infoRect = { infoX, rect.y, std::max(10.0f, rect.right() - infoX), rect.h };
            const char* holiday = pipboyGetHoliday();
            std::u32string badgeText = holiday != nullptr ? gameText(holiday) : U"PIP-BOY 2000 // HF 1.6.2D";
            muiSkinDrawCrtPanel(infoRect, ui.pixelsPerDp, false);
            float sz = muiFitTextSize(badgeText, infoRect.w - ui.dp(14.0f), ui.dp(tall ? 14.0f : 12.0f), ui.dp(9.5f));
            muiDrawTextAligned(badgeText, infoRect.inset(ui.dp(6.0f), 0.0f), sz, holiday != nullptr ? pal.warningAccent : pal.phosphorPrimary, MuiAlign::Center, MuiAlign::Center);
            return;
        }
        float size = ui.dp(tall ? 16.0f : 14.0f);
        float padding = ui.dp(tall ? 14.0f : 9.0f);
        float x = rect.x;

        std::vector<std::pair<std::u32string, MuiColor>> chips = {
            { dateText(), theme.accent },
            { clockText(gameTimeGetHour()), theme.accent },
        };

        const char* holiday = pipboyGetHoliday();
        if (holiday != nullptr) {
            chips.push_back({ gameText(holiday), theme.textDim });
        }

        for (const auto& chip : chips) {
            float width = muiTextWidth(chip.first, size) + padding * 2.0f;
            MuiRect chipRect = { x, rect.y, width, rect.h };
            muiFillRoundRect(chipRect, ui.dp(6.0f), kListBackground);
            muiStrokeRoundRect(chipRect, ui.dp(6.0f), ui.dp(1.0f), theme.panelBorder);
            muiDrawTextAligned(chip.first, chipRect, size, chip.second, MuiAlign::Center, MuiAlign::Center);
            x += width + ui.dp(tall ? 8.0f : 6.0f);
        }
    }

    void PipboyScreen::buildSectionsColumn(MuiContext& ui, const MuiRect& rect)
    {
        const struct {
            const char* id;
            int text;
            const char* fallback;
        } sections[] = {
            { "pipboy.section.quests", kTextQuests, "Quests" },
            { "pipboy.section.data", kTextData, "Data" },
            { "pipboy.section.maps", kTextMaps, "Maps" },
            { "pipboy.section.videos", kTextVideos, "Videos" },
            { "pipboy.section.rest", kTextRest, "Rest" },
            { "pipboy.section.guide", 1407, "Guide" },
        };

        int count = static_cast<int>(Section::Count);
        float gap = ui.dp(tall ? 8.0f : 5.0f);
        float btnH = std::min(ui.dp(tall ? 52.0f : 42.0f), (rect.h - gap * (count - 1)) / count);
        for (int index = 0; index < count; index++) {
            MuiRect btnRect = { rect.x, rect.y + index * (btnH + gap), rect.w, btnH };
            bool active = static_cast<int>(section) == index;
            bool pressed = false;
            bool tapped = ui.touchable(sections[index].id, btnRect, &pressed);
            std::u32string label = ceText(sections[index].text, sections[index].fallback);
            float textSize = ui.dp(tall ? 15.0f : 13.0f);
            muiSkinDrawRedButton(btnRect, ui.pixelsPerDp, label, textSize, pressed || active, false, ui.isFocused(sections[index].id));
            if (active) {
                muiStrokeRoundRect(btnRect.inset(ui.dp(1.0f)), ui.dp(2.5f), ui.dp(1.2f), muiSkinPalette().warningAccent);
            }
            if (tapped && !active) {
                _gsound_red_butt_press(-1, 0);
                section = static_cast<Section>(index);
                detailKey.clear();
                finishMovie();
                muiFocusInvalidateScopeFocus(true);
            }
        }
    }

    void PipboyScreen::buildSections(MuiContext& ui, const MuiRect& rect)
    {
        const MuiTheme& theme = muiTheme();

        const struct {
            const char* id;
            int text;
            const char* fallback;
        } sections[] = {
            { "pipboy.section.quests", kTextQuests, "Quests" },
            { "pipboy.section.data", kTextData, "Data" },
            { "pipboy.section.maps", kTextMaps, "Maps" },
            { "pipboy.section.videos", kTextVideos, "Videos" },
            { "pipboy.section.rest", kTextRest, "Rest" },
            { "pipboy.section.guide", 1407, "Guide" },
        };

        int count = static_cast<int>(Section::Count);
        float gap = ui.dp(tall ? 8.0f : 4.0f);
        std::vector<std::u32string> labels;
        for (int index = 0; index < count; index++) {
            labels.push_back(ceText(sections[index].text, sections[index].fallback));
        }
        MuiTabRow tabRow = muiLayoutTabRow(rect, labels, gap, ui.dp(10.0f), ui.dp(tall ? 16.0f : 14.0f), ui.dp(10.0f));

        for (int index = 0; index < count; index++) {
            const MuiRect& tabRect = tabRow.cells[index];
            bool active = static_cast<int>(section) == index;
            bool pressed;
            bool tapped = ui.touchable(sections[index].id, tabRect, &pressed);
            muiFillRoundRect(tabRect, ui.dp(6.0f), pressed ? theme.buttonPressed : (active ? theme.buttonPrimary : theme.button));
            muiStrokeRoundRect(tabRect, ui.dp(6.0f), ui.dp(1.0f), active || pressed ? theme.accent : theme.buttonBorder);
            const std::u32string& label = labels[index];
            float size = muiFitTextSize(label, tabRect.w - ui.dp(10.0f), tabRow.textSize, ui.dp(10.0f));
            muiDrawTextAligned(label, tabRect, size, active && !pressed ? theme.buttonPrimaryText : theme.buttonText, MuiAlign::Center, MuiAlign::Center);

            if (tapped && !active) {
                _gsound_red_butt_press(-1, 0);
                section = static_cast<Section>(index);
                detailKey.clear();
                // The movie belongs to the videos section.
                finishMovie();
                muiFocusInvalidateScopeFocus(true);
            }
        }
    }

    // MARK: Parts

    bool PipboyScreen::row(MuiContext& ui, const std::string& id, const MuiRect& rect, bool selected)
    {
        const MuiThemePalette& pal = muiSkinPalette();
        bool pressed;
        bool tapped = ui.touchable(id, rect, &pressed);
        if (pressed || selected) {
            MuiColor selCol = muiCurrentTheme() == HandheldTheme::PipBoyRetroGreen ? pal.phosphorDim.withAlpha(110) : kSelected;
            muiFillRoundRect(rect, ui.dp(5.0f), pressed ? muiTheme().buttonPressed : selCol);
        }
        return tapped;
    }

    void PipboyScreen::crtBox(MuiContext& ui, const MuiRect& rect)
    {
        if (muiSkinIsRetroTheme()) {
            ui.region(rect);
            muiSkinDrawCrtPanel(rect, ui.pixelsPerDp, false);
            muiStrokeRoundRect(rect, ui.dp(2.5f), ui.dp(1.0f), muiSkinPalette().phosphorDim.withAlpha(180));
        } else {
            ui.panel(rect);
        }
    }

    // Scrolling list of rows with an optional detail at the right (counts).
    void PipboyScreen::listRows(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::vector<std::u32string>& names, const std::vector<std::u32string>& details, int* selected)
    {
        const MuiTheme& theme = muiTheme();
        crtBox(ui, rect);

        MuiRect inner = rect.inset(ui.dp(tall ? 8.0f : 6.0f));
        float rowHeight = ui.dp(tall ? 48.0f : 38.0f);
        float size = ui.dp(tall ? 16.0f : 14.5f);
        float padding = ui.dp(tall ? 14.0f : 8.0f);

        float offset = ui.scroll(id, inner, names.size() * rowHeight);
        bool scrolling = ui.isScrolling(id);

        muiPushClip(inner);
        for (int index = 0; index < static_cast<int>(names.size()); index++) {
            MuiRect rowRect = { inner.x, inner.y - offset + index * rowHeight, inner.w, rowHeight };
            if (rowRect.bottom() < inner.y || rowRect.y > inner.bottom()) {
                continue;
            }

            if (row(ui, id + "." + std::to_string(index), rowRect, index == *selected) && !scrolling && index != *selected) {
                soundPlayFile("ib1p1xx1");
                *selected = index;
                detailKey.clear();
            }

            const std::u32string& detail = index < static_cast<int>(details.size()) ? details[index] : std::u32string();
            float detailWidth = detail.empty() ? 0.0f : muiTextWidth(detail, size) + padding;
            float textSize = muiFitTextSize(names[index], rowRect.w - padding * 2.0f - detailWidth, size, ui.dp(10.0f));
            muiDrawTextAligned(names[index], { rowRect.x + padding, rowRect.y, rowRect.w, rowRect.h }, textSize, index == *selected ? theme.accent : theme.text, MuiAlign::Start, MuiAlign::Center);
            if (!detail.empty()) {
                muiDrawTextAligned(detail, { rowRect.x, rowRect.y, rowRect.w - padding, rowRect.h }, size, theme.textDim, MuiAlign::End, MuiAlign::Center);
            }
        }
        muiPopClip();
    }

    void PipboyScreen::drawEmpty(MuiContext& ui, const MuiRect& rect, const std::u32string& text)
    {
        crtBox(ui, rect);
        MuiRect inner = rect.inset(ui.dp(tall ? 20.0f : 14.0f));
        float size = ui.dp(tall ? 16.0f : 14.0f);
        float y = inner.y;
        for (const std::u32string& line : muiWrapText(text, inner.w, size)) {
            muiDrawText(line, inner.x, y, size, muiTheme().textDim);
            y += muiLineHeight(size);
        }
    }

    // Detail changed: its scroll starts at the top.
    void PipboyScreen::resetDetail(MuiContext& ui, const std::string& key)
    {
        if (key != detailKey) {
            detailKey = key;
            ui.setScroll("pipboy.detail", 0.0f);
        }
    }

    void PipboyScreen::drawWrappedText(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::vector<std::u32string>& titleLines, const std::vector<std::vector<std::u32string>>& wrapped, float height)
    {
        const MuiTheme& theme = muiTheme();
        crtBox(ui, rect);

        MuiRect inner = tall ? rect.inset(ui.dp(20.0f), ui.dp(16.0f)) : rect.inset(ui.dp(12.0f), ui.dp(10.0f));
        float titleSize = ui.dp(tall ? 20.0f : 16.0f);
        float titleLineHeight = muiLineHeight(titleSize);
        float size = ui.dp(tall ? 16.0f : 14.0f);
        float lineHeight = muiLineHeight(size);
        float paragraphGap = ui.dp(tall ? 10.0f : 8.0f);
        float titleGap = ui.dp(tall ? 10.0f : 8.0f);

        float offset = ui.scroll(id, inner, height);

        muiPushClip(inner);
        float y = inner.y - offset;
        for (const std::u32string& line : titleLines) {
            if (y + titleLineHeight >= inner.y && y <= inner.bottom()) {
                muiDrawText(line, inner.x, y, titleSize, theme.accent);
            }
            y += titleLineHeight;
        }
        y += titleGap;

        for (const std::vector<std::u32string>& lines : wrapped) {
            for (const std::u32string& line : lines) {
                if (y + lineHeight >= inner.y && y <= inner.bottom()) {
                    muiDrawText(line, inner.x, y, size, theme.text);
                }
                y += lineHeight;
            }
            y += paragraphGap;
        }
        muiPopClip();
    }

    // Title and paragraphs, scrolling.
    void PipboyScreen::drawText(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::u32string& title, const std::vector<std::u32string>& paragraphs)
    {
        MuiRect inner = tall ? rect.inset(ui.dp(20.0f), ui.dp(16.0f)) : rect.inset(ui.dp(12.0f), ui.dp(10.0f));
        float titleSize = ui.dp(tall ? 20.0f : 16.0f);
        float size = ui.dp(tall ? 16.0f : 14.0f);
        float lineHeight = muiLineHeight(size);
        float paragraphGap = ui.dp(tall ? 10.0f : 8.0f);
        float titleGap = ui.dp(tall ? 10.0f : 8.0f);

        std::vector<std::u32string> titleLines = muiWrapText(title, inner.w, titleSize);
        std::vector<std::vector<std::u32string>> wrapped;
        wrapped.reserve(paragraphs.size());
        float height = titleLines.size() * muiLineHeight(titleSize) + titleGap;
        for (const std::u32string& paragraph : paragraphs) {
            wrapped.push_back(muiWrapText(paragraph, inner.w, size));
            height += wrapped.back().size() * lineHeight + paragraphGap;
        }

        drawWrappedText(ui, id, rect, titleLines, wrapped, height);
    }

    // MARK: Sections

    // Quests with 4-tab filter bar (Active / Done / All / By Area), 14 dp
    // two-line cards, star-pinning (max 3), and dark-green completed marks.
    void PipboyScreen::drawQuestCardsList(MuiContext& ui, const std::string& scrollId, const MuiRect& rect, const std::vector<QuestItemView>& items, const std::u32string& emptyText, bool showLocationTag)
    {
        const MuiTheme& theme = muiTheme();
        if (items.empty()) {
            drawEmpty(ui, rect, emptyText);
            return;
        }

        crtBox(ui, rect);
        MuiRect inner = rect.inset(ui.dp(tall ? 12.0f : 8.0f));
        float descSize = ui.dp(tall ? 15.0f : 14.0f);
        float descLineH = muiLineHeight(descSize);
        float metaSize = ui.dp(tall ? 12.5f : 11.5f);
        float headerH = ui.dp(tall ? 28.0f : 26.0f);
        float padX = ui.dp(10.0f);
        float padY = ui.dp(8.0f);
        float gap = ui.dp(6.0f);
        float iconColW = ui.dp(20.0f);
        float trackBtnW = ui.dp(tall ? 104.0f : 92.0f);
        float trackBtnH = ui.dp(tall ? 28.0f : 26.0f);
        float textWrapW = std::max(ui.dp(80.0f), inner.w - padX * 2.0f - iconColW);

        struct CardLayout {
            std::vector<std::u32string> lines;
            float height = 0.0f;
        };
        std::vector<CardLayout> layouts(items.size());
        float totalHeight = 0.0f;
        for (size_t i = 0; i < items.size(); i++) {
            layouts[i].lines = muiWrapText(gameText(items[i].description.c_str()), textWrapW, descSize);
            int lineCount = std::max(2, static_cast<int>(layouts[i].lines.size()));
            layouts[i].height = padY * 2.0f + headerH + ui.dp(4.0f) + static_cast<float>(lineCount) * descLineH;
            totalHeight += layouts[i].height + (i + 1 < items.size() ? gap : 0.0f);
        }

        float offset = ui.scroll(scrollId, inner, totalHeight);
        bool scrolling = ui.isScrolling(scrollId);

        auto handleTogglePin = [&](int questKey) {
            QuestPinToggleResult res = questTrackerTogglePin(questKey);
            if (res == QuestPinToggleResult::Pinned) {
                _gsound_med_butt_press(-1, 0);
                muiNotify(muiText(1650, "Quest pinned to tracker"), MuiNoticeKind::Log);
            } else if (res == QuestPinToggleResult::Unpinned) {
                _gsound_med_butt_press(-1, 0);
                muiNotify(muiText(1651, "Quest removed from tracker"), MuiNoticeKind::Log);
            } else if (res == QuestPinToggleResult::LimitReached) {
                soundPlayFile("iisxxxx1");
                muiNotify(muiText(1643, "Up to 3 quests can be tracked"), MuiNoticeKind::Warning);
            }
        };

        const MuiThemePalette& pal = muiSkinPalette();
        const MuiColor kCompletedCheck = pal.phosphorDim;
        muiPushClip(inner);
        float y = inner.y - offset;
        for (size_t i = 0; i < items.size(); i++) {
            const QuestItemView& item = items[i];
            float cardH = layouts[i].height;
            MuiRect cardRect = { inner.x, y, inner.w, cardH };
            y += cardH + gap;
            if (cardRect.bottom() < inner.y || cardRect.y > inner.bottom()) {
                continue;
            }

            float headerY = cardRect.y + padY;
            bool canTrack = !item.completed;
            MuiRect pinBtnRect = {};
            std::string pinId;
            bool pinPressed = false;
            bool pinTapped = false;
            bool pinFocused = false;
            if (canTrack) {
                pinBtnRect = { cardRect.right() - padX - trackBtnW, headerY + (headerH - trackBtnH) * 0.5f, trackBtnW, trackBtnH };
                pinId = scrollId + ".pin." + std::to_string(i);
                pinTapped = ui.touchable(pinId, pinBtnRect, &pinPressed);
                pinFocused = ui.isFocused(pinId);
            }

            std::string cardId = scrollId + ".card." + std::to_string(i);
            bool cardPressed = false;
            ui.touchable(cardId, cardRect, &cardPressed);
            bool cardFocused = ui.isFocused(cardId);
            bool showCardPressed = cardPressed && !pinPressed;

            MuiColor bgCol = item.completed
                ? muiRgb(0x09120B, 225)
                : (item.pinned ? muiRgb(0x1E1A07, 230) : (showCardPressed ? kSelected : kListBackground));
            MuiColor borderCol = item.completed
                ? kCompletedCheck.withAlpha(170)
                : (item.pinned ? pal.warningAccent : (item.isCurrentCity ? pal.phosphorPrimary.withAlpha(165) : theme.panelBorder));
            muiFillRoundRect(cardRect, ui.dp(5.0f), bgCol);
            muiStrokeRoundRect(cardRect, ui.dp(5.0f), ui.dp(item.pinned ? 1.4f : 1.0f), borderCol);
            if (cardFocused) {
                ui.drawFocusBrackets(cardRect);
            }

            float iconCx = cardRect.x + padX + ui.dp(7.0f);
            float iconCy = headerY + headerH * 0.5f;
            if (item.completed) {
                muiDrawPolyline(
                    {
                        { iconCx - ui.dp(4.5f), iconCy },
                        { iconCx - ui.dp(1.0f), iconCy + ui.dp(3.5f) },
                        { iconCx + ui.dp(5.5f), iconCy - ui.dp(4.5f) },
                    },
                    ui.dp(2.0f),
                    kCompletedCheck);
            } else if (item.pinned) {
                drawStarIcon(iconCx, iconCy, ui.dp(6.0f), true, pal.warningAccent, ui.dp(1.2f));
            } else {
                muiFillCircle(iconCx, iconCy, ui.dp(3.2f), theme.accent);
            }

            float headerTextX = cardRect.x + padX + iconColW;
            float headerRightLimit = canTrack ? (cardRect.right() - padX - trackBtnW - ui.dp(8.0f)) : (cardRect.right() - padX);

            if (canTrack) {
                MuiColor btnBg = pinPressed ? theme.buttonPressed : (item.pinned ? pal.selectedFill : theme.button);
                MuiColor btnBorder = item.pinned ? pal.warningAccent : theme.buttonBorder;
                MuiColor btnText = item.pinned ? pal.warningAccent : theme.buttonText;
                muiFillRoundRect(pinBtnRect, ui.dp(4.0f), btnBg);
                muiStrokeRoundRect(pinBtnRect, ui.dp(4.0f), ui.dp(1.1f), btnBorder);
                if (pinFocused) {
                    ui.drawFocusBrackets(pinBtnRect);
                }

                float starR = ui.dp(5.0f);
                float starX = pinBtnRect.x + ui.dp(12.0f);
                float starY = pinBtnRect.centerY();
                drawStarIcon(starX, starY, starR, item.pinned, item.pinned ? pal.warningAccent : theme.textDim, ui.dp(1.2f));

                std::u32string trackLabel = ceText(item.pinned ? 1641 : 1640, item.pinned ? "Tracked" : "Track");
                MuiRect labelRect = { starX + starR + ui.dp(4.0f), pinBtnRect.y, pinBtnRect.right() - (starX + starR + ui.dp(8.0f)), pinBtnRect.h };
                muiDrawTextAligned(trackLabel, labelRect, muiFitTextSize(trackLabel, labelRect.w, ui.dp(12.0f), ui.dp(9.5f)), btnText, MuiAlign::Center, MuiAlign::Center);

                if ((pinTapped && !scrolling)
                    || (ui.interactive() && (cardFocused || pinFocused) && muiFocusPollUiButton(MuiFocusAction::X))) {
                    handleTogglePin(item.questKey);
                }
            }

            float curX = headerTextX;
            if (showLocationTag && !item.locationName.empty()) {
                std::u32string locU32 = gameText(item.locationName.c_str());
                float availLocW = std::max(ui.dp(40.0f), headerRightLimit - curX);
                float locSize = muiFitTextSize(locU32, availLocW, metaSize, ui.dp(9.5f));
                MuiColor locCol = item.completed ? kCompletedCheck : (item.pinned ? pal.warningAccent : (item.isCurrentCity ? pal.phosphorBright : theme.accent));
                float drawnW = std::min(availLocW, muiTextWidth(locU32, locSize));
                muiDrawTextAligned(locU32, { curX, headerY, availLocW, headerH }, locSize, locCol, MuiAlign::Start, MuiAlign::Center);
                curX += drawnW + ui.dp(6.0f);
            }

            if (item.isCurrentCity && curX + ui.dp(36.0f) < headerRightLimit) {
                std::u32string curTag = ceText(1649, "Current");
                float tagSz = ui.dp(10.5f);
                float tagW = std::min(headerRightLimit - curX, muiTextWidth(curTag, tagSz) + ui.dp(10.0f));
                MuiRect tagRect = { curX, headerY + (headerH - ui.dp(18.0f)) * 0.5f, tagW, ui.dp(18.0f) };
                muiFillRoundRect(tagRect, ui.dp(3.0f), pal.panelBg.withAlpha(220));
                muiStrokeRoundRect(tagRect, ui.dp(3.0f), ui.dp(1.0f), pal.phosphorPrimary.withAlpha(180));
                muiDrawTextAligned(curTag, tagRect, muiFitTextSize(curTag, tagW - ui.dp(4.0f), tagSz, ui.dp(8.5f)), pal.phosphorBright, MuiAlign::Center, MuiAlign::Center);
            }

            float textY = headerY + headerH + ui.dp(4.0f);
            MuiColor descCol = item.completed ? theme.textDim : theme.text;
            for (const std::u32string& line : layouts[i].lines) {
                muiDrawText(line, headerTextX, textY, descSize, descCol);
                textY += descLineH;
            }
        }
        muiPopClip();
    }

    void PipboyScreen::buildQuests(MuiContext& ui, const MuiRect& list, const MuiRect& detail)
    {
        const MuiTheme& theme = muiTheme();
        MuiRect fullArea = { list.x, list.y, detail.right() - list.x, list.h };

        if (ui.interactive()) {
            if (muiFocusPollUiButton(MuiFocusAction::LT)) {
                _gsound_red_butt_press(-1, 0);
                questFilter = static_cast<QuestFilterTab>((static_cast<int>(questFilter) + 3) % 4);
                ui.setScroll("pipboy.quests.cards", 0.0f);
                detailKey.clear();
            } else if (muiFocusPollUiButton(MuiFocusAction::RT)) {
                _gsound_red_butt_press(-1, 0);
                questFilter = static_cast<QuestFilterTab>((static_cast<int>(questFilter) + 1) % 4);
                ui.setScroll("pipboy.quests.cards", 0.0f);
                detailKey.clear();
            }
        }

        int activeCount = 0;
        int completedCount = 0;
        int totalCount = 0;
        questTrackerGetCounts(&activeCount, &completedCount, &totalCount);

        float filterH = ui.dp(tall ? 38.0f : 32.0f);
        float filterGap = ui.dp(6.0f);
        MuiRect filterRect = { fullArea.x, fullArea.y, fullArea.w, filterH };

        std::vector<std::u32string> tabLabels = {
            ceFormatInt(1636, "Active (%d)", activeCount),
            ceFormatInt(1637, "Done (%d)", completedCount),
            ceFormatInt(1638, "All (%d)", totalCount),
            ceText(1639, "By Area"),
        };
        const MuiThemePalette& pal = muiSkinPalette();
        MuiTabRow tabRow = muiLayoutTabRow(filterRect, tabLabels, ui.dp(4.0f), ui.dp(8.0f), ui.dp(tall ? 14.0f : 12.5f), ui.dp(9.5f));
        for (int idx = 0; idx < 4; idx++) {
            const MuiRect& cell = tabRow.cells[idx];
            bool activeTab = static_cast<int>(questFilter) == idx;
            bool pressed = false;
            std::string tabId = "pipboy.quests.filter." + std::to_string(idx);
            bool tapped = ui.touchable(tabId, cell, &pressed);
            MuiColor fill = pressed ? theme.buttonPressed : (activeTab ? pal.selectedFill : theme.button);
            MuiColor border = activeTab ? pal.warningAccent : theme.buttonBorder;
            MuiColor fg = activeTab ? pal.warningAccent : theme.buttonText;
            muiFillRoundRect(cell, ui.dp(5.0f), fill);
            muiStrokeRoundRect(cell, ui.dp(5.0f), ui.dp(activeTab ? 1.4f : 1.0f), border);
            if (ui.isFocused(tabId)) {
                ui.drawFocusBrackets(cell);
            }
            float sz = muiFitTextSize(tabLabels[idx], cell.w - ui.dp(8.0f), tabRow.textSize, ui.dp(9.5f));
            muiDrawTextAligned(tabLabels[idx], cell, sz, fg, MuiAlign::Center, MuiAlign::Center);
            if (tapped && !activeTab) {
                _gsound_red_butt_press(-1, 0);
                questFilter = static_cast<QuestFilterTab>(idx);
                ui.setScroll("pipboy.quests.cards", 0.0f);
                detailKey.clear();
            }
        }

        bool showGamepadHints = gamepadIsActive();
        float hintH = showGamepadHints ? ui.dp(24.0f) : 0.0f;
        float hintGap = showGamepadHints ? ui.dp(4.0f) : 0.0f;
        MuiRect bodyRect = {
            fullArea.x,
            filterRect.bottom() + filterGap,
            fullArea.w,
            std::max(ui.dp(40.0f), fullArea.bottom() - filterRect.bottom() - filterGap - hintH - hintGap),
        };

        if (showGamepadHints) {
            MuiRect hintRect = { fullArea.x, bodyRect.bottom() + hintGap, fullArea.w, hintH };
            std::u32string hintText = ceText(1653, "[X] Track") + U"   •   " + ceText(1654, "LT/RT Filter");
            muiDrawTextAligned(hintText, hintRect, ui.dp(11.5f), theme.textDim, MuiAlign::End, MuiAlign::Center);
        }

        if (totalCount == 0) {
            drawEmpty(ui, bodyRect, gameText(pipboyGetText(kPipboyNoQuests)));
            return;
        }

        if (questFilter != QuestFilterTab::ByArea) {
            std::u32string emptyMsg = (questFilter == QuestFilterTab::Active)
                ? ceText(1644, "No active quests yet")
                : (questFilter == QuestFilterTab::Completed ? ceText(1645, "No completed quests yet") : gameText(pipboyGetText(kPipboyNoQuests)));
            std::vector<QuestItemView> items = questTrackerGetItems(questFilter);
            drawQuestCardsList(ui, "pipboy.quests.cards", bodyRect, items, emptyMsg, true);
            return;
        }

        // By Area: classic two-pane area list + quest cards with star-pinning.
        std::vector<QuestItemView> allByArea = questTrackerGetItems(QuestFilterTab::ByArea);
        struct AreaBucket {
            int locationMsgId = 0;
            std::string name;
            int activeCount = 0;
            std::vector<QuestItemView> items;
        };
        std::vector<AreaBucket> buckets;
        for (const QuestItemView& item : allByArea) {
            auto it = std::find_if(buckets.begin(), buckets.end(), [&](const AreaBucket& b) {
                return b.locationMsgId == item.locationMsgId;
            });
            if (it == buckets.end()) {
                AreaBucket b;
                b.locationMsgId = item.locationMsgId;
                b.name = item.locationName;
                buckets.push_back(std::move(b));
                it = buckets.end() - 1;
            }
            if (!item.completed) {
                it->activeCount++;
            }
            it->items.push_back(item);
        }

        if (buckets.empty()) {
            drawEmpty(ui, bodyRect, gameText(pipboyGetText(kPipboyNoQuests)));
            return;
        }

        quest = std::clamp(quest, 0, static_cast<int>(buckets.size()) - 1);
        std::vector<std::u32string> names;
        std::vector<std::u32string> counts;
        names.reserve(buckets.size());
        counts.reserve(buckets.size());
        for (const AreaBucket& b : buckets) {
            names.push_back(gameText(b.name.c_str()));
            counts.push_back(b.activeCount > 0 ? number(b.activeCount) : U"");
        }

        MuiRect areaListRect = { list.x, bodyRect.y, list.w, bodyRect.h };
        MuiRect areaDetailRect = { detail.x, bodyRect.y, detail.w, bodyRect.h };
        listRows(ui, "pipboy.quests", areaListRect, names, counts, &quest);

        const AreaBucket& selectedBucket = buckets[quest];
        resetDetail(ui, std::string("quests.area.") + std::to_string(selectedBucket.locationMsgId));
        drawQuestCardsList(ui, "pipboy.detail", areaDetailRect, selectedBucket.items, gameText(pipboyGetText(kPipboyNoQuests)), false);
    }

    // Holodisks and their text (lines of the game joined into paragraphs).
    void PipboyScreen::buildData(MuiContext& ui, const MuiRect& list, const MuiRect& detail)
    {
        std::vector<PipboyHolodisk> holodisks = pipboyGetHolodisks();
        if (holodisks.empty()) {
            drawEmpty(ui, { list.x, list.y, detail.right() - list.x, list.h }, ceText(kTextEmpty, "Nothing here yet."));
            return;
        }

        holodisk = std::min(holodisk, static_cast<int>(holodisks.size()) - 1);

        std::vector<std::u32string> names;
        for (const PipboyHolodisk& entry : holodisks) {
            names.push_back(gameText(entry.name));
        }
        listRows(ui, "pipboy.data", list, names, {}, &holodisk);

        const PipboyHolodisk& entry = holodisks[holodisk];
        resetDetail(ui, "data." + std::to_string(entry.index));

        // As the game: a holodisk shown plays its narration.
        if (entry.index != narratedHolodisk) {
            pipboyPlayHolodiskNarration(entry.index);
            narratedHolodisk = entry.index;
        }

        std::vector<std::u32string> paragraphs;
        for (const std::string& paragraph : pipboyGetHolodiskText(entry.index)) {
            paragraphs.push_back(gameText(paragraph.c_str()));
        }
        drawText(ui, "pipboy.detail", detail, gameText(entry.name), paragraphs);
    }

    // Locations, a location's maps under it; the map of the chosen one.
    void PipboyScreen::buildMaps(MuiContext& ui, const MuiRect& list, const MuiRect& detail)
    {
        const MuiTheme& theme = muiTheme();
        std::vector<PipboyAutomapLocation> locations = pipboyGetAutomaps();
        if (locations.empty()) {
            drawEmpty(ui, { list.x, list.y, detail.right() - list.x, list.h }, ceText(kTextEmpty, "Nothing here yet."));
            return;
        }

        mapLocation = std::min(mapLocation, static_cast<int>(locations.size()) - 1);
        mapEntry = std::min(mapEntry, static_cast<int>(locations[mapLocation].maps.size()) - 1);

        // Accordion: the chosen location open.
        crtBox(ui, list);
        MuiRect inner = list.inset(ui.dp(tall ? 8.0f : 6.0f));
        float rowHeight = ui.dp(tall ? 48.0f : 38.0f);
        float subHeight = ui.dp(tall ? 42.0f : 34.0f);
        float size = ui.dp(tall ? 16.0f : 14.5f);
        float padding = ui.dp(tall ? 14.0f : 8.0f);

        float height = locations.size() * rowHeight + locations[mapLocation].maps.size() * subHeight;
        float offset = ui.scroll("pipboy.maps", inner, height);
        bool scrolling = ui.isScrolling("pipboy.maps");

        muiPushClip(inner);
        float y = inner.y - offset;
        for (int index = 0; index < static_cast<int>(locations.size()); index++) {
            bool open = index == mapLocation;
            MuiRect rowRect = { inner.x, y, inner.w, rowHeight };
            y += rowHeight;

            if (row(ui, "pipboy.maps." + std::to_string(index), rowRect, false) && !scrolling && !open) {
                soundPlayFile("ib1p1xx1");
                mapLocation = index;
                mapEntry = 0;
            }

            // Open / closed arrow.
            float ax = rowRect.x + padding + ui.dp(4.0f);
            float ay = rowRect.centerY();
            float a = ui.dp(4.0f);
            if (open) {
                muiDrawPolyline({ { ax - a, ay - a / 2.0f }, { ax, ay + a / 2.0f }, { ax + a, ay - a / 2.0f } }, ui.dp(1.6f), theme.accent);
            } else {
                muiDrawPolyline({ { ax - a / 2.0f, ay - a }, { ax + a / 2.0f, ay }, { ax - a / 2.0f, ay + a } }, ui.dp(1.6f), theme.textDim);
            }

            std::u32string name = gameText(locations[index].name);
            float textX = ax + a + ui.dp(8.0f);
            muiDrawTextAligned(name, { textX, rowRect.y, rowRect.right() - textX - padding, rowRect.h }, muiFitTextSize(name, rowRect.right() - textX - padding, size, ui.dp(10.0f)), open ? theme.accent : theme.text, MuiAlign::Start, MuiAlign::Center);

            if (!open) {
                continue;
            }

            for (int entry = 0; entry < static_cast<int>(locations[index].maps.size()); entry++) {
                MuiRect subRect = { inner.x + ui.dp(14.0f), y, inner.w - ui.dp(14.0f), subHeight };
                y += subHeight;
                if (row(ui, "pipboy.maps." + std::to_string(index) + "." + std::to_string(entry), subRect, entry == mapEntry) && !scrolling && entry != mapEntry) {
                    soundPlayFile("ib1p1xx1");
                    mapEntry = entry;
                }

                std::u32string mapName = gameText(locations[index].maps[entry].name);
                float mapSize = muiFitTextSize(mapName, subRect.w - padding * 2.0f, ui.dp(tall ? 15.0f : 13.5f), ui.dp(10.0f));
                muiDrawTextAligned(mapName, { subRect.x + padding, subRect.y, subRect.w, subRect.h }, mapSize, entry == mapEntry ? theme.accent : theme.text, MuiAlign::Start, MuiAlign::Center);
            }
        }
        muiPopClip();

        // The map (saved tiles + custom handheld_pins.ini markers).
        const PipboyAutomap& automap = locations[mapLocation].maps[mapEntry];
        std::string key = std::to_string(automap.map) + "." + std::to_string(automap.elevation);
        if (key != mapKey) {
            mapKey = key;
            std::vector<unsigned char> tiles;
            if (!automapGetPipboyTiles(automap.map, automap.elevation, tiles)) {
                tiles.clear();
            }
            mapView.setTiles(key, tiles, HEX_GRID_WIDTH, tiles.empty() ? 0 : HEX_GRID_HEIGHT);
        }

        const MuiThemePalette& pal = muiSkinPalette();
        std::vector<MuiMapMarker> markers;
        std::vector<HandheldMapPin> mapPins;
        for (const HandheldMapPin& pin : handheldPinsGetAll()) {
            if (pin.mapId == static_cast<int>(automap.map) && pin.elevation == static_cast<int>(automap.elevation)) {
                MuiColor col = pin.type == HandheldPinType::Lock ? muiRgb(0xFF7043)
                    : (pin.type == HandheldPinType::Stash ? muiRgb(0x4FC3F7) : pal.warningAccent);
                markers.push_back({ pin.x, pin.y, col, 4.0f });
                mapPins.push_back(pin);
            }
        }

        crtBox(ui, detail);
        MuiRect mapArea = detail.inset(ui.dp(4.0f));
        if (!mapPins.empty()) {
            float barH = ui.dp(34.0f);
            MuiRect pinBar = { mapArea.x, mapArea.bottom() - barH, mapArea.w, barH };
            mapArea.h = std::max(ui.dp(40.0f), mapArea.h - barH - ui.dp(4.0f));

            float x = pinBar.x;
            for (size_t i = 0; i < mapPins.size(); i++) {
                const HandheldMapPin& pin = mapPins[i];
                std::u32string label = pin.type == HandheldPinType::Lock ? ceText(1403, "Lock")
                    : (pin.type == HandheldPinType::Stash ? ceText(1404, "Stash") : ceText(1405, "Quest"));
                float w = std::min(ui.dp(120.0f), muiTextWidth(label, ui.dp(11.5f)) + ui.dp(18.0f));
                if (x + w > pinBar.right()) {
                    break;
                }
                MuiRect chip = { x, pinBar.y, w, barH };
                bool longPress = false;
                if (ui.touchable("pipboy.pin." + std::to_string(i), chip, nullptr, &longPress)) {
                    _gsound_med_butt_press(-1, 0);
                    mapView.centerOn(pin.x, pin.y);
                }
                if (longPress) {
                    handheldPinsRemoveNearest(pin.mapId, pin.elevation, pin.x, pin.y, 1.0f);
                    _gsound_red_butt_press(-1, 0);
                }
                muiFillRoundRect(chip, ui.dp(4.0f), kListBackground);
                muiStrokeRoundRect(chip, ui.dp(4.0f), ui.dp(1.0f), pal.warningAccent);
                muiDrawTextAligned(label, chip, ui.dp(11.5f), pal.warningAccent, MuiAlign::Center, MuiAlign::Center);
                x += w + ui.dp(4.0f);
            }
        }
        mapView.build(ui, "pipboy.map", mapArea, markers);
    }

    // Offline HF 1.6.2D Guide (localized via ce.msg IDs 1471..1478).
    void PipboyScreen::buildGuide(MuiContext& ui, const MuiRect& list, const MuiRect& detail)
    {
        struct GuideTopicDef {
            int titleId;
            const char* titleFallback;
            int bodyId;
            const char* bodyFallback;
        };

        static const GuideTopicDef kTopics[] = {
            {
                1471,
                "HF 1.6.2D & RPU Overview",
                1472,
                "HF 1.6.2D is built on Restoration Project Updated (RPU) and sfall.\n\nRestored areas include Primitive Tribe, EPA, Abbey, San Francisco submarine quests, and New Reno expansions.\n\nHandheld improvements: sfall mods enabled, updated portrait/voice packs, armor appearance switching, Party Orders shortcuts, localized map markers, and 1000 save slots."
            },
            {
                1473,
                "Expanded Companion Recruitment",
                1474,
                "Ria (NCR): Talk to her in NCR. Requires not having Slaver or Childkiller reputation.\n\nDr. Jones (Vault 15 / NCR): Rescue him from the Khan abductors in Vault 15 underground, then talk again twice.\n\nAngela Bishop (New Reno): Requires joining/destroying Bishop family paths plus Charisma/Speech or reputation checks.\n\nMiria (Modoc): Can join after marriage in Modoc (armors and dialogue patched in HF).\n\nCassidy (Vault City Courtyard): Recruitable inside the Courtyard bar; avoid carrying chems past the inner gate."
            },
            {
                1475,
                "Handheld Controls Quick Reference",
                1476,
                "[Explore] Left Stick: Move (L3 toggle Direct/Cursor); Right Stick: Pan (tap R3 recenter, hold R3 2.5x magnifier); LT/RT: Zoom.\n\n[Interact] D-Pad L/R: Switch target; A: Act; B: Cancel/Stop/Back; Y: Highlight + Nearby (hold: Search Pulse); X: Action Menu / Quick-Loot / Dual Reload.\n\n[Wheels] LB: System Wheel; RB: Tactics Wheel; Start: Menu; Select: Area Info.\n\n[Combat] A: Attack/Move; B: Cancel / Stop Auto-Combat; X: Mode/Reload; Y: Aim; LB/RB: Cycle enemy (hold: Wheels, hold LB+RB: End turn); Select: Tactical View."
            },
            {
                1477,
                "Map Pins & Auto-Save Ring",
                1478,
                "Map Pins (handheld_pins.ini): Place or remove Lock, Stash, or Quest pins via the Map Pins menu on Automap/Worldmap (on Worldmap, gamepad [Y] also toggles a pin at the cursor).\n\nAuto-Save Ring (Slots 996-1000): Safely queues saves at map enter, post-combat, and background without overwriting manual or quick saves."
            },
            {
                1569,
                "Modern Handheld Features & Custom Guide",
                1570,
                "New CRPG Handheld Features (all optional in Handheld Control Center):\n- Active Search Pulse: Hold Y or Highlight button to scan nearby loot & objects.\n- Quick-Loot Hover Card: Stand next to a corpse/box to grab items without opening full inventory.\n- Overlapping Tap Disambiguator: Tap stacked corpses/doors/NPCs to pick the exact target.\n- Custom Tactics Wheel Slots: Pin up to 4 items in Inventory onto the RB Tactics Wheel.\n- Party Strip, Lockpick Assist, HUD Minimap & Rich Automap Markers.\n- Custom Guide: Put a UTF-8 file named handheld_guide.txt (# Chapter Title) in the game folder to append custom walkthroughs here."
            },
        };

        if (!guideTopicsLoaded) {
            guideTopicsLoaded = true;
            guideWrapCache = GuideWrapCache {};
            cachedGuideTopics.clear();
            cachedGuideTitles.clear();
            constexpr int kBuiltInCount = static_cast<int>(sizeof(kTopics) / sizeof(kTopics[0]));
            cachedGuideTopics.reserve(kBuiltInCount + 24);
            for (int i = 0; i < kBuiltInCount; i++) {
                cachedGuideTopics.push_back({
                    ceText(kTopics[i].titleId, kTopics[i].titleFallback),
                    splitGuideParagraphs(ceText(kTopics[i].bodyId, kTopics[i].bodyFallback), true),
                });
            }

            auto upsertUtf8GuideText = [&](const std::string& utf8Content) {
                auto commitSection = [&](const std::string& rawTitle, const std::string& rawBody) {
                    if (rawTitle.empty() || rawBody.empty()) {
                        return;
                    }
                    std::u32string t = muiDecodeUtf8(rawTitle.c_str());
                    std::vector<std::u32string> paragraphs = splitGuideParagraphs(muiDecodeUtf8(rawBody.c_str()), false);
                    for (ResolvedGuideTopic& existing : cachedGuideTopics) {
                        if (existing.title == t) {
                            existing.paragraphs = std::move(paragraphs);
                            return;
                        }
                    }
                    cachedGuideTopics.push_back({ std::move(t), std::move(paragraphs) });
                };

                std::string curTitle;
                std::string curBody;
                size_t pos = 0;
                while (pos < utf8Content.size()) {
                    size_t nl = utf8Content.find('\n', pos);
                    std::string ln = nl == std::string::npos ? utf8Content.substr(pos) : utf8Content.substr(pos, nl - pos);
                    pos = nl == std::string::npos ? utf8Content.size() : nl + 1;

                    if (ln.size() >= 3
                        && static_cast<unsigned char>(ln[0]) == 0xEF
                        && static_cast<unsigned char>(ln[1]) == 0xBB
                        && static_cast<unsigned char>(ln[2]) == 0xBF) {
                        ln.erase(0, 3);
                    }
                    while (!ln.empty() && (ln.back() == '\r' || ln.back() == '\n')) {
                        ln.pop_back();
                    }
                    if (!ln.empty() && ln[0] == '#') {
                        commitSection(curTitle, curBody);
                        size_t hPos = 1;
                        while (hPos < ln.size() && (ln[hPos] == '#' || ln[hPos] == ' ')) {
                            ++hPos;
                        }
                        curTitle = ln.substr(hPos);
                        curBody.clear();
                    } else {
                        if (curTitle.empty() && !ln.empty()) {
                            curTitle = "handheld_guide.txt";
                        }
                        if (!curTitle.empty()) {
                            curBody += ln + "\n";
                        }
                    }
                }
                commitSection(curTitle, curBody);
            };

            // 1. Load built-in multi-chapter walkthrough bundled inside ce.dat,
            //    trying the active game/UI language folder first before falling
            //    back to `text\chinese\game\handheld_guide.txt`.
            File* vf = nullptr;
            auto tryOpenGuide = [&](const char* lang) {
                if (vf != nullptr || lang == nullptr || lang[0] == '\0') {
                    return;
                }
                char localizedPath[COMPAT_MAX_PATH];
                snprintf(localizedPath, sizeof(localizedPath), "text\\%s\\game\\handheld_guide.txt", lang);
                vf = fileOpen(localizedPath, "rb");
            };
            tryOpenGuide(settings.system.language.c_str());
            tryOpenGuide(gameCharsetUiLanguage());
            tryOpenGuide("chinese");
            if (vf != nullptr) {
                std::string vfsBuf;
                char chunk[4096];
                for (;;) {
                    size_t n = fileRead(chunk, 1, sizeof(chunk), vf);
                    if (n == 0) {
                        break;
                    }
                    vfsBuf.append(chunk, n);
                    if (vfsBuf.size() > 2u * 1024u * 1024u) {
                        break;
                    }
                }
                fileClose(vf);
                if (!vfsBuf.empty()) {
                    upsertUtf8GuideText(vfsBuf);
                }
            }

            // 2. Optional external UTF-8 walkthrough override/append (`handheld_guide.txt` next to fallout2.cfg / game directory).
            const char* internalDir = nullptr;
#ifdef __ANDROID__
            internalDir = SDL_AndroidGetInternalStoragePath();
#endif
            std::string pinsPath = explorationUxResolvePinsPath(gGameConfigFilePath, internalDir);
            std::string guidePath = "handheld_guide.txt";
            size_t slash = pinsPath.find_last_of("/\\");
            if (slash != std::string::npos) {
                guidePath = pinsPath.substr(0, slash + 1) + "handheld_guide.txt";
            }
            FILE* gf = compat_fopen(guidePath.c_str(), "rb");
            if (gf == nullptr) {
                gf = compat_fopen("handheld_guide.txt", "rb");
            }
            if (gf != nullptr) {
                std::string diskBuf;
                char chunk[4096];
                for (;;) {
                    size_t n = fread(chunk, 1, sizeof(chunk), gf);
                    if (n == 0) {
                        break;
                    }
                    diskBuf.append(chunk, n);
                    if (diskBuf.size() > 2u * 1024u * 1024u) {
                        break;
                    }
                }
                fclose(gf);
                if (!diskBuf.empty()) {
                    upsertUtf8GuideText(diskBuf);
                }
            }
            cachedGuideTitles.reserve(cachedGuideTopics.size());
            for (const ResolvedGuideTopic& topic : cachedGuideTopics) {
                cachedGuideTitles.push_back(topic.title);
            }
        }

        const std::vector<ResolvedGuideTopic>& allTopics = cachedGuideTopics;

        int topicCount = static_cast<int>(allTopics.size());
        guideTopic = std::clamp(guideTopic, 0, std::max(0, topicCount - 1));

        listRows(ui, "pipboy.guide", list, cachedGuideTitles, {}, &guideTopic);

        if (allTopics.empty()) {
            return;
        }

        const std::u32string& title = allTopics[guideTopic].title;
        const std::vector<std::u32string>& paragraphs = allTopics[guideTopic].paragraphs;

        MuiRect inner = tall ? detail.inset(ui.dp(20.0f), ui.dp(16.0f)) : detail.inset(ui.dp(12.0f), ui.dp(10.0f));
        float titleSize = ui.dp(tall ? 20.0f : 16.0f);
        float bodySize = ui.dp(tall ? 16.0f : 14.0f);
        float lineHeight = muiLineHeight(bodySize);
        float paragraphGap = ui.dp(tall ? 10.0f : 8.0f);
        float titleGap = ui.dp(tall ? 10.0f : 8.0f);

        bool cacheHit = guideWrapCache.topic == guideTopic
            && std::fabs(guideWrapCache.width - inner.w) < 0.5f
            && std::fabs(guideWrapCache.titleSize - titleSize) < 0.1f
            && std::fabs(guideWrapCache.bodySize - bodySize) < 0.1f
            && guideWrapCache.font == settings.touch.font;

        if (!cacheHit) {
            std::u32string fullTitle = ceText(1408, "HF 1.6.2D Companion & Handheld Guide") + U" - " + title;
            guideWrapCache.topic = guideTopic;
            guideWrapCache.width = inner.w;
            guideWrapCache.titleSize = titleSize;
            guideWrapCache.bodySize = bodySize;
            guideWrapCache.font = settings.touch.font;
            guideWrapCache.titleLines = muiWrapText(fullTitle, inner.w, titleSize);
            guideWrapCache.wrappedParagraphs.clear();
            guideWrapCache.wrappedParagraphs.reserve(paragraphs.size());
            float height = guideWrapCache.titleLines.size() * muiLineHeight(titleSize) + titleGap;
            for (const std::u32string& paragraph : paragraphs) {
                guideWrapCache.wrappedParagraphs.push_back(muiWrapText(paragraph, inner.w, bodySize));
                height += guideWrapCache.wrappedParagraphs.back().size() * lineHeight + paragraphGap;
            }
            guideWrapCache.contentHeight = height;
        }

        resetDetail(ui, "guide." + std::to_string(guideTopic));
        drawWrappedText(ui, "pipboy.detail", detail, guideWrapCache.titleLines, guideWrapCache.wrappedParagraphs, guideWrapCache.contentHeight);
    }

    // Seen movies; the game plays the chosen one.
    void PipboyScreen::buildVideos(MuiContext& ui, const MuiRect& list, const MuiRect& detail)
    {
        const MuiTheme& theme = muiTheme();
        std::vector<PipboyVideo> videos = pipboyGetVideos();
        if (videos.empty()) {
            drawEmpty(ui, { list.x, list.y, detail.right() - list.x, list.h }, ceText(kTextEmpty, "Nothing here yet."));
            return;
        }

        video = std::min(video, static_cast<int>(videos.size()) - 1);

        std::vector<std::u32string> names;
        for (const PipboyVideo& entry : videos) {
            names.push_back(gameText(entry.name));
        }
        listRows(ui, "pipboy.videos", list, names, {}, &video);

        // Another one chosen: the playing one stops.
        if (playingMovie != -1 && playingMovie != videos[video].movie) {
            finishMovie();
        }

        crtBox(ui, detail);
        MuiRect inner = detail.inset(ui.dp(tall ? 16.0f : 12.0f));
        float titleSize = ui.dp(tall ? 20.0f : 16.0f);
        std::u32string title = gameText(videos[video].name);
        float titleHeight = muiLineHeight(titleSize) + ui.dp(6.0f);
        muiDrawTextAligned(title, { inner.x, inner.y, inner.w, muiLineHeight(titleSize) }, muiFitTextSize(title, inner.w, titleSize, ui.dp(11.0f)), theme.accent, MuiAlign::Start, MuiAlign::Start);

        float controlsHeight = ui.dp(40.0f);
        MuiRect screen = { inner.x, inner.y + titleHeight, inner.w, inner.h - titleHeight - controlsHeight - ui.dp(8.0f) };

        if (playingMovie == -1) {
            // Not playing: black screen with the play button.
            muiFillRoundRect(screen, ui.dp(6.0f), muiRgb(0x000000));
            float buttonSize = ui.dp(64.0f);
            MuiRect play = { screen.centerX() - buttonSize / 2.0f, screen.centerY() - buttonSize / 2.0f, buttonSize, buttonSize };
            bool pressed;
            if (ui.touchable("pipboy.videos.play", play, &pressed)) {
                _gsound_red_butt_press(-1, 0);
                pending = Pending::Video;
                pendingValue = videos[video].movie;
            }
            muiFillCircle(play.centerX(), play.centerY(), buttonSize / 2.0f, pressed ? theme.buttonPressed : theme.buttonPrimary);
            muiDrawIcon(MuiIcon::Play, play.centerX() + ui.dp(2.0f), play.centerY(), buttonSize * 0.42f, theme.buttonPrimaryText);

            std::u32string label = ceText(kTextPlay, "Play");
            muiDrawTextAligned(label, { inner.x, screen.bottom() + ui.dp(8.0f), inner.w, controlsHeight }, ui.dp(13.0f), theme.textDim, MuiAlign::Center, MuiAlign::Center);
            return;
        }

        muiDrawMovie(ui, screen);

        // Pause / go on, stop; full screen at the right.
        float button = controlsHeight;
        float y = screen.bottom() + ui.dp(8.0f);
        bool paused = movieIsPaused();
        if (playerButton(ui, "pipboy.videos.pause", { inner.x, y, button * 1.4f, button }, paused ? MuiIcon::Play : MuiIcon::Pause)) {
            moviePause(!paused);
        }
        if (playerButton(ui, "pipboy.videos.stop", { inner.x + button * 1.4f + ui.dp(6.0f), y, button * 1.4f, button }, MuiIcon::Stop)) {
            finishMovie();
        }
        if (playerButton(ui, "pipboy.videos.fullscreen", { inner.right() - button * 1.4f, y, button * 1.4f, button }, MuiIcon::Expand)) {
            fullscreen = true;
            controlsTime = now;
        }
    }

    bool PipboyScreen::playerButton(MuiContext& ui, const std::string& id, const MuiRect& rect, MuiIcon icon)
    {
        const MuiTheme& theme = muiTheme();
        bool pressed;
        bool tapped = ui.touchable(id, rect, &pressed);
        muiFillRoundRect(rect, ui.dp(6.0f), pressed ? theme.buttonPressed : theme.button);
        muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(1.0f), pressed ? theme.accent : theme.buttonBorder);
        muiDrawIcon(icon, rect.centerX(), rect.centerY(), rect.h * 0.46f, theme.accent);
        if (tapped) {
            _gsound_red_butt_press(-1, 0);
        }
        return tapped;
    }

    // The movie over the whole screen; a tap shows the controls for a while.
    void PipboyScreen::buildFullscreenMovie(MuiContext& ui)
    {
        constexpr unsigned int kControlsMs = 3000;

        muiDrawMovie(ui, ui.screenRect());

        bool paused = movieIsPaused();
        bool controls = paused || now - controlsTime < kControlsMs;
        if (controls) {
            MuiRect safe = ui.safeRect().inset(ui.dp(12.0f));
            float button = ui.dp(48.0f);
            float width = button * 1.4f;
            float gap = ui.dp(10.0f);
            float total = width * 3.0f + gap * 2.0f;
            float x = safe.centerX() - total / 2.0f;
            float y = safe.bottom() - button;
            muiFillRoundRect({ x - gap, y - gap, total + gap * 2.0f, button + gap * 2.0f }, ui.dp(10.0f), muiRgb(0x000000, 160));

            if (playerButton(ui, "pipboy.videos.pause", { x, y, width, button }, paused ? MuiIcon::Play : MuiIcon::Pause)) {
                moviePause(!paused);
                controlsTime = now;
            }
            if (playerButton(ui, "pipboy.videos.stop", { x + width + gap, y, width, button }, MuiIcon::Stop)) {
                finishMovie();
                return;
            }
            if (playerButton(ui, "pipboy.videos.fullscreen", { x + (width + gap) * 2.0f, y, width, button }, MuiIcon::Collapse)) {
                fullscreen = false;
                return;
            }
        }

        // Anywhere else: controls on / off.
        if (ui.touchable("pipboy.videos.screen", ui.screenRect())) {
            controlsTime = controls && !paused ? 0 : now;
        }
    }

    bool PipboyScreen::restButton(MuiContext& ui, const std::string& id, const MuiRect& rect, const std::u32string& label, const std::u32string& detail, bool enabled)
    {
        const MuiTheme& theme = muiTheme();
        bool pressed;
        bool tapped = ui.touchable(id, rect, &pressed);
        muiFillRoundRect(rect, ui.dp(6.0f), pressed ? theme.buttonPressed : theme.button);
        muiStrokeRoundRect(rect, ui.dp(6.0f), ui.dp(1.0f), pressed ? theme.accent : theme.buttonBorder);

        MuiColor color = enabled ? theme.buttonText : theme.buttonText.withAlpha(90);
        float size = muiFitTextSize(label, rect.w - ui.dp(8.0f), ui.dp(tall ? 16.0f : 14.0f), ui.dp(10.0f));
        if (detail.empty()) {
            muiDrawTextAligned(label, rect, size, color, MuiAlign::Center, MuiAlign::Center);
        } else {
            float detailSize = ui.dp(tall ? 12.5f : 11.0f);
            float total = muiLineHeight(size) + muiLineHeight(detailSize);
            float y = rect.centerY() - total / 2.0f;
            muiDrawTextAligned(label, { rect.x, y, rect.w, muiLineHeight(size) }, size, color, MuiAlign::Center, MuiAlign::Start);
            muiDrawTextAligned(detail, { rect.x, y + muiLineHeight(size), rect.w, muiLineHeight(detailSize) }, detailSize, enabled ? theme.textDim : theme.textDim.withAlpha(90), MuiAlign::Center, MuiAlign::Start);
        }
        return tapped && enabled;
    }

    // Clock, date, hit points; rest options by kind: how long, until an
    // hour, until healed (the game's options, its wake hours).
    void PipboyScreen::buildRest(MuiContext& ui, const MuiRect& left, const MuiRect& right)
    {
        const MuiTheme& theme = muiTheme();
        bool interactive = ui.isInteractive;
        bool canRest = pipboyCanRest();
        int time = gameTimeGetHour();

        crtBox(ui, left);
        MuiRect inner = left.inset(ui.dp(12.0f));
        float clockSize = std::min(ui.dp(48.0f), inner.w / 4.0f);
        float y = inner.y + ui.dp(12.0f);
        muiDrawTextAligned(clockText(time), { inner.x, y, inner.w, muiLineHeight(clockSize) }, clockSize, theme.accent, MuiAlign::Center, MuiAlign::Start);
        y += muiLineHeight(clockSize);
        muiDrawTextAligned(dateText(), { inner.x, y, inner.w, ui.dp(tall ? 22.0f : 20.0f) }, ui.dp(tall ? 16.0f : 14.0f), theme.textDim, MuiAlign::Center, MuiAlign::Start);
        y += ui.dp(tall ? 34.0f : 30.0f);

        std::u32string hp = gameText(pipboyGetText(kPipboyHitPoints)) + U" " + number(critterGetHitPoints(gDude)) + U"/" + number(critterGetStat(gDude, STAT_MAXIMUM_HIT_POINTS));
        muiDrawTextAligned(hp, { inner.x, y, inner.w, ui.dp(tall ? 24.0f : 22.0f) }, ui.dp(tall ? 17.0f : 15.0f), theme.text, MuiAlign::Center, MuiAlign::Start);

        if (resting) {
            // The only touchable thing while resting: stops it like Esc.
            ui.isInteractive = interactive;
            MuiRect stop = { inner.x + ui.dp(10.0f), inner.bottom() - ui.dp(44.0f), inner.w - ui.dp(20.0f), ui.dp(44.0f) };
            bool pressed;
            if (ui.touchable("pipboy.rest.stop", stop, &pressed)) {
                _gsound_red_butt_press(-1, 0);
                pipboyStopRest();
            }
            muiFillRoundRect(stop, ui.dp(6.0f), pressed ? theme.buttonPressed : theme.button);
            muiStrokeRoundRect(stop, ui.dp(6.0f), ui.dp(1.2f), kWarning);
            muiDrawTextAligned(ceText(kTextStop, "Stop"), stop, ui.dp(15.0f), kWarning, MuiAlign::Center, MuiAlign::Center);
            ui.isInteractive = false;
        } else if (!canRest) {
            std::u32string text = gameText(pipboyGetText(kPipboyCannotRest));
            float size = ui.dp(13.0f);
            float ty = inner.bottom() - ui.dp(40.0f);
            for (const std::u32string& line : muiWrapText(text, inner.w, size)) {
                muiDrawTextAligned(line, { inner.x, ty, inner.w, muiLineHeight(size) }, size, kWarning, MuiAlign::Center, MuiAlign::Start);
                ty += muiLineHeight(size);
            }
        }

        crtBox(ui, right);
        MuiRect options = right.inset(ui.dp(10.0f));
        float headingSize = ui.dp(tall ? 13.0f : 11.5f);
        float headingHeight = ui.dp(tall ? 26.0f : 20.0f);
        float gap = ui.dp(tall ? 8.0f : 6.0f);
        float buttonHeight = std::min(ui.dp(tall ? 56.0f : 46.0f), (options.h - headingHeight * 3.0f - gap * 6.0f) / 4.0f);
        float columnWidth = (options.w - gap * 3.0f) / 4.0f;
        bool enabled = canRest && !resting;
        std::u32string minutes = ceText(kTextMinutes, "min");
        std::u32string hours = ceText(kTextHours, "h");

        auto heading = [&](const std::u32string& text) {
            muiDrawTextAligned(text, { options.x + ui.dp(2.0f), y, options.w, headingHeight }, headingSize, theme.textDim, MuiAlign::Start, MuiAlign::Center);
            y += headingHeight;
        };

        auto choose = [&](int option) {
            pending = Pending::Rest;
            pendingValue = option;
        };

        // How long: when it ends.
        y = options.y;
        heading(ceText(kTextRestFor, "Rest for"));
        for (int option = PIPBOY_REST_DURATION_TEN_MINUTES; option <= PIPBOY_REST_DURATION_SIX_HOURS; option++) {
            int column = option % 4;
            int line = option / 4;
            MuiRect rect = { options.x + column * (columnWidth + gap), y + line * (buttonHeight + gap), columnWidth, buttonHeight };
            int restMinutes = kRestMinutes[option];
            std::u32string label = restMinutes < 60 ? number(restMinutes) + U" " + minutes : number(restMinutes / 60) + U" " + hours;
            int end = (time / 100 * 60 + time % 100 + restMinutes) % (24 * 60);
            if (restButton(ui, "pipboy.rest." + std::to_string(option), rect, label, clockText(end / 60 * 100 + end % 60), enabled)) {
                choose(option);
            }
        }
        y += (buttonHeight + gap) * 2.0f;

        // Until an hour (the game's wake hours, mods can change them).
        heading(ceText(kTextWakeUpAt, "Wake up at"));
        for (int option = PIPBOY_REST_DURATION_UNTIL_MORNING; option <= PIPBOY_REST_DURATION_UNTIL_MIDNIGHT; option++) {
            int column = option - PIPBOY_REST_DURATION_UNTIL_MORNING;
            MuiRect rect = { options.x + column * (columnWidth + gap), y, columnWidth, buttonHeight };
            int wakeHour = pipboyGetRestOptionWakeHour(option);
            if (restButton(ui, "pipboy.rest." + std::to_string(option), rect, clockText(wakeHour * 100), U"", enabled)) {
                choose(option);
            }
        }
        y += buttonHeight + gap;

        // Until healed (the party only with someone to heal).
        heading(ceText(kTextUntilHealed, "Until healed"));
        int healOptions = pipboyGetRestOptionCount() - PIPBOY_REST_DURATION_UNTIL_HEALED;
        float healWidth = (options.w - gap * (healOptions - 1)) / healOptions;
        for (int index = 0; index < healOptions; index++) {
            int option = PIPBOY_REST_DURATION_UNTIL_HEALED + index;
            MuiRect rect = { options.x + index * (healWidth + gap), y, healWidth, buttonHeight };
            if (restButton(ui, "pipboy.rest." + std::to_string(option), rect, gameText(pipboyGetRestOptionText(option)), U"", enabled)) {
                choose(option);
            }
        }
    }

} // namespace

void muiPipboyScreenRun(bool rest)
{
    PipboyScreen& screen = gPipboyScreen;
    screen.reset(rest);
    muiPush(&screen);

    while (!screen.finished) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_ESCAPE) {
            screen.back();
        } else if (keyCode == KEY_LOWERCASE_P || keyCode == KEY_UPPERCASE_P) {
            // The Pip-Boy's key closes it (as in the game).
            screen.finished = true;
        }

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE || pipboyShouldClose()) {
            screen.finished = true;
        }

        screen.runPending();
        screen.updateMovie();

        devAutotestTick();

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    screen.finishMovie();
    muiRemove(&screen);
}

} // namespace fallout
