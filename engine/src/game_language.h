#ifndef FALLOUT_GAME_LANGUAGE_H_
#define FALLOUT_GAME_LANGUAGE_H_

namespace fallout {

// Chinese translation packs use several names for the same script. These
// helpers keep the engine and the app's native screens on "chs"/"cht".
bool gameLanguageIsChinese(const char* language);
bool gameLanguageIsTraditionalChinese(const char* language);

// The canonical language to use with TEXT, choosing a Chinese script from
// the TEXT folders when the config's name has no matching alias.
const char* gameLanguage(const char* configured,
    bool hasConfiguredText,
    const char* simplifiedText,
    const char* traditionalText);

} // namespace fallout

#endif /* FALLOUT_GAME_LANGUAGE_H_ */
