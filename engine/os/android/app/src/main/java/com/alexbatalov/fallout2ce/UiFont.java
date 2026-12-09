package com.alexbatalov.fallout2ce;

import android.content.Context;
import android.graphics.Typeface;
import android.os.LocaleList;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.util.Locale;

// The app's own screens in the game's font (TouchSettings: Classic by default,
// PT Mono when the player chose it).
final class UiFont {
    private UiFont() {
    }

    // [gameFolder]: an earlier build's choice in that game's config, where
    // the port's settings (Games.PORT_SETTINGS) don't have it yet.
    static Typeface typeface(Context context, File gameFolder) {
        LocaleList locales = context.getResources().getConfiguration().getLocales();
        Locale first = locales != null && !locales.isEmpty() ? locales.get(0) : null;
        String locale = first != null ? first.toLanguageTag() : "";
        if (locale.startsWith("zh")) {
            try {
                return Typeface.createFromAsset(context.getAssets(), AppLanguage.uiFontAsset(context));
            } catch (RuntimeException e) {
                return Typeface.SANS_SERIF;
            }
        }

        boolean mono = false;
        try {
            File config = Games.portSettings(context);
            String value = config.isFile() ? GameSaves.configValue(GameFiles.readText(config), "touch", "font") : null;
            if (value == null && gameFolder != null) {
                config = GameFiles.configFile(gameFolder);
                value = config.isFile() ? GameSaves.configValue(GameFiles.readText(config), "touch", "font") : null;
            }
            mono = "1".equals(value);
        } catch (IOException ignored) {
            // An absent/unreadable first-run config uses the game's default.
        }
        try {
            return Typeface.createFromAsset(context.getAssets(), mono ? "ce.dat/fonts/cjk/MiSansLatin-Medium.ttf" : "ce.dat/fonts/FalloutClassicDialog.ttf");
        } catch (RuntimeException e) {
            return Typeface.MONOSPACE;
        }
    }

    static void apply(View view, Typeface font) {
        if (view instanceof TextView) {
            ((TextView) view).setTypeface(font);
        } else if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int index = 0; index < group.getChildCount(); index++) {
                apply(group.getChildAt(index), font);
            }
        }
    }
}
