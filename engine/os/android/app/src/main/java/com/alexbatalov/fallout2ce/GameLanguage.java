package com.alexbatalov.fallout2ce;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

// The language named by fallout2.cfg, with the aliases Chinese translation
// packs use for their TEXT folders. Android and the engine both consume the
// canonical "chs" or "cht" value.
final class GameLanguage {
    private static final String[] SIMPLIFIED = {
        "chs", "chinese", "simplified", "simplified-chinese", "zh", "zh-cn", "zh-hans"
    };
    private static final String[] TRADITIONAL = {
        "cht", "traditional", "traditional-chinese", "zh-tw", "zh-hk", "zh-mo", "zh-hant"
    };

    private static final int MAX_CONFIG_BYTES = 1024 * 1024;

    private GameLanguage() {
    }

    static String detect(File game) {
        String configured = configLanguage(game);
        String language = canonical(configured);
        if (!language.isEmpty()) {
            if ("chs".equals(language)) {
                String found = textDirectory(game, SIMPLIFIED);
                if (!found.isEmpty()) {
                    return found;
                }
                found = textDirectory(game, TRADITIONAL);
                return found.isEmpty() ? "chs" : found;
            }
            if ("cht".equals(language)) {
                String found = textDirectory(game, TRADITIONAL);
                if (!found.isEmpty()) {
                    return found;
                }
                found = textDirectory(game, SIMPLIFIED);
                return found.isEmpty() ? "cht" : found;
            }
            return language;
        }

        String found = textDirectory(game, TRADITIONAL);
        if (!found.isEmpty()) {
            return found;
        }
        found = textDirectory(game, SIMPLIFIED);
        return found.isEmpty() ? null : found;
    }

    static String tagForGameLanguage(String language) {
        switch (canonical(language)) {
        case "english":
            return "en";
        case "chs":
            return "zh-CN";
        case "cht":
            return "zh-TW";
        case "russian":
            return "ru";
        default:
            return "";
        }
    }

    static String canonical(String language) {
        if (language == null) {
            return "";
        }
        switch (language.trim().toLowerCase(Locale.ROOT)) {
        case "english":
        case "en":
            return "english";
        case "chs":
        case "chinese":
        case "simplified":
        case "simplified-chinese":
        case "zh":
        case "zh-cn":
        case "zh-hans":
            return "chs";
        case "cht":
        case "traditional":
        case "traditional-chinese":
        case "zh-tw":
        case "zh-hk":
        case "zh-mo":
        case "zh-hant":
            return "cht";
        case "russian":
        case "ru":
            return "russian";
        default:
            return language.trim().toLowerCase(Locale.ROOT);
        }
    }

    private static String configLanguage(File game) {
        if (game == null) {
            return null;
        }
        File config = configFile(game);
        if (!config.isFile()) {
            return null;
        }
        try {
            return configValue(read(config), "system", "language");
        } catch (IOException e) {
            return null;
        }
    }

    static String safeConfigPath(String rawName) {
        if (rawName == null) {
            return "fallout2.cfg";
        }
        String normalized = rawName.trim().replace('\\', '/');
        if (normalized.isEmpty() || normalized.contains(":") || normalized.startsWith("/")
            || normalized.endsWith("/") || normalized.indexOf('\0') != -1) {
            return "fallout2.cfg";
        }
        for (String segment : normalized.split("/", -1)) {
            if ("..".equals(segment)) {
                return "fallout2.cfg";
            }
        }
        return normalized;
    }

    private static File configFile(File game) {
        File ddraw = file(game, "ddraw.ini");
        String name = safeConfigPath(ddraw != null ? configValue(readQuietly(ddraw), "Misc", "ConfigFile") : null);
        File config = game != null ? file(game, name) : null;
        return config != null ? config : new File(game, name);
    }

    private static String configValue(String text, String wantedSection, String wantedKey) {
        String section = "";
        String found = null;
        for (String line : text.split("\r?\n")) {
            String trimmed = line.trim();
            if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                section = trimmed.substring(1, trimmed.length() - 1).trim();
                continue;
            }
            if (trimmed.startsWith(";") || trimmed.startsWith("#")) {
                continue;
            }
            int equals = trimmed.indexOf('=');
            if (equals == -1 || !section.equalsIgnoreCase(wantedSection)
                || !trimmed.substring(0, equals).trim().equalsIgnoreCase(wantedKey)) {
                continue;
            }
            String value = trimmed.substring(equals + 1).trim();
            int comment = value.indexOf(';');
            found = (comment == -1 ? value : value.substring(0, comment)).trim();
        }
        return found;
    }

    private static String read(File file) throws IOException {
        try (FileInputStream in = new FileInputStream(file)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[16384];
            int total = 0;
            int read;
            while (total < MAX_CONFIG_BYTES
                && (read = in.read(buffer, 0, Math.min(buffer.length, MAX_CONFIG_BYTES - total))) != -1) {
                if (read > 0) {
                    out.write(buffer, 0, read);
                    total += read;
                }
            }
            return new String(out.toByteArray(), StandardCharsets.ISO_8859_1);
        }
    }

    private static String readQuietly(File file) {
        try {
            return read(file);
        } catch (IOException e) {
            return "";
        }
    }

    private static String textDirectory(File game, String... names) {
        for (String name : names) {
            if (game != null && hasText(game, name)) {
                return canonical(name);
            }
        }
        return "";
    }

    private static boolean hasText(File game, String language) {
        for (File root : textRoots(game)) {
            File languageFolder = child(root, language);
            if (languageFolder == null) {
                continue;
            }
            File messageFolder = child(languageFolder, "game");
            if (messageFolder != null && file(messageFolder, "MISC.MSG") != null) {
                return true;
            }
            File cutFolder = child(languageFolder, "dialog");
            if (cutFolder != null && cutFolder.isDirectory()) {
                return true;
            }
        }
        return false;
    }

    private static File[] textRoots(File game) {
        return new File[] {
            findChild(game, "text"),
            findChild(findChild(game, "data"), "text"),
        };
    }

    private static File child(File folder, String name) {
        return folder == null ? null : findChild(folder, name);
    }

    private static File file(File folder, String name) {
        if (folder == null || !folder.isDirectory()) {
            return null;
        }
        File current = folder;
        String[] parts = name.split("/");
        for (int index = 0; index < parts.length; index++) {
            File exact = new File(current, parts[index]);
            if (index == parts.length - 1 && exact.isFile()) {
                return exact;
            }
            if (index < parts.length - 1 && exact.isDirectory()) {
                current = exact;
                continue;
            }
            File[] children = current.listFiles();
            File match = null;
            if (children != null) {
                for (File child : children) {
                    if (child.getName().equalsIgnoreCase(parts[index])
                        && (index == parts.length - 1 ? child.isFile() : child.isDirectory())) {
                        match = child;
                        break;
                    }
                }
            }
            if (match == null) {
                return null;
            }
            if (index == parts.length - 1) {
                return match;
            }
            current = match;
        }
        return null;
    }

    private static File findChild(File folder, String name) {
        if (folder == null || !folder.isDirectory()) {
            return null;
        }
        File current = folder;
        for (String part : name.split("/")) {
            File exact = new File(current, part);
            if (exact.isDirectory()) {
                current = exact;
                continue;
            }
            File[] children = current.listFiles();
            File match = null;
            if (children != null) {
                for (File child : children) {
                    if (child.getName().equalsIgnoreCase(part) && child.isDirectory()) {
                        match = child;
                        break;
                    }
                }
            }
            if (match == null) {
                return null;
            }
            current = match;
        }
        return current;
    }
}
