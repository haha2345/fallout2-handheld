package com.alexbatalov.fallout2ce;

import android.content.Context;
import android.content.res.Configuration;
import android.os.LocaleList;
import android.util.Log;

import java.util.Locale;

// The app's native screens follow the installed game's [system] language.
// In-game text already follows the same setting through game_charset.cc.
final class AppLanguage {
    private AppLanguage() {
    }

    static String tagForGameLanguage(String language) {
        return GameLanguage.tagForGameLanguage(language);
    }

    static Context wrap(Context base) {
        String language;
        try {
            language = GameLanguage.detect(Games.current(base).folder);
        } catch (RuntimeException | java.io.IOException e) {
            // The launcher uses the device locale before a game is available.
            Log.w("AppLanguage", "Can't read the game's language", e);
            return base;
        }

        String tag = tagForGameLanguage(language);
        if (tag.isEmpty()) {
            Log.w("AppLanguage", "Unsupported game language: " + language);
            return base;
        }
        Log.i("AppLanguage", "Game language " + language + " -> " + tag);
        Locale locale = Locale.forLanguageTag(tag);
        Configuration configuration = new Configuration(base.getResources().getConfiguration());
        configuration.setLocale(locale);
        return base.createConfigurationContext(configuration);
    }

    static String uiFontAsset(Context context) {
        LocaleList locales = context.getResources().getConfiguration().getLocales();
        Locale first = locales != null && !locales.isEmpty() ? locales.get(0) : null;
        String tag = first != null ? first.toLanguageTag() : "";
        return uiFontAssetForLanguageTag(tag);
    }

    static String uiFontAssetForLanguageTag(String tag) {
        if (tag != null && tag.startsWith("zh")) {
            return "ce.dat/fonts/cjk/MiSans-Medium.ttf";
        }
        return "ce.dat/fonts/cjk/MiSansLatin-Medium.ttf";
    }
}
